#include "widget.h"
#include "ui_widget.h"
#include <QDateTime>
#include <QMessageBox>

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
{
    ui->setupUi(this);
    setWindowTitle("DVRTestTool 车辆模拟器");
    socket=new QTcpSocket(this);
    sendTimer=new QTimer(this);
    sendTimer->setInterval(100);
    connect(sendTimer,&QTimer::timeout,this,&Widget::sendFrame);

    ui->ipEdit->setText("127.0.0.1");
    ui->portEdit->setText(QString::number(GAME_PORT));
    ui->gearN->setChecked(true);
    ui->accSlider->setRange(0,100);
    ui->brakeSlider->setRange(0,100);
    ui->clutchSlider->setRange(0,100);

    board = new BoardLink(this);
    connect(board, &BoardLink::boardStateReady,
            this, &Widget::onBoardStateReady);
    connect(board, &BoardLink::disconnected,
            this, &Widget::onBoardDisconnected);

    offlineTimer = new QTimer(this);
    offlineTimer->setInterval(800); // 板子 100ms 一帧，800ms = 连丢 8 帧才判离线（500ms 太紧会误判）
    connect(offlineTimer, &QTimer::timeout, this, &Widget::onOfflineTimeout);

    refreshPortCombo();
    ui->boardStateLabel->setText("板子未连接");

    // 串口热插拔扫描：1s 一次，负责刷新下拉框 + 尝试自动重连
    scanTimer = new QTimer(this);
    scanTimer->setInterval(1000);
    connect(scanTimer, &QTimer::timeout, this, &Widget::onScanTimeout);
    scanTimer->start();
}

Widget::~Widget()
{
    delete ui;
}

void Widget::on_connectBtn_clicked()
{
    if(sendTimer->isActive())
    {
        sendTimer->stop();
        socket->disconnectFromHost();
        ui->connectBtn->setText("连接服务器");
        return;
    }

    socket->connectToHost(ui->ipEdit->text(),ui->portEdit->text().toUShort());
    if(!socket->waitForConnected(3000))
    {
        QMessageBox::warning(this,"连接失败",socket->errorString());
        return;
    }
    sendTimer->start();
    ui->connectBtn->setText("断开");
}

void Widget::readState(CarFrame& f)
{
    f.acc=ui->accSlider->value();
    f.brake=ui->brakeSlider->value();
    f.clutch=ui->clutchSlider->value();
    f.leftTurn=ui->leftTurnCheck->isChecked();
    f.rightTurn=ui->rightTurnCheck->isChecked();
    f.lowBeam=ui->lowBeamCheck->isChecked();
    f.highBeam=ui->highBeamCheck->isChecked();
    f.brakeLight=(f.brake>0);
    f.wheel=wheel;

    //挡位
    if(ui->gear1->isChecked()) f.gear=1;
    else if(ui->gear2->isChecked()) f.gear=2;
    else if(ui->gear3->isChecked()) f.gear=3;
    else if(ui->gear4->isChecked()) f.gear=4;
    else if(ui->gear5->isChecked()) f.gear=5;
    else if(ui->gearR->isChecked()) f.gear=6;
    else f.gear=0;

    if (boardOnline)
    {
        f.wheel      = boardState.wheel;
        f.acc        = boardState.acc;
        f.leftTurn   = boardState.leftTurn;
        f.rightTurn  = boardState.rightTurn;
    }

    speed+=f.acc*0.02f-f.brake*0.03f;
    if(f.gear==6) speed-=0.02f;
    if(speed<0) speed=0;
    if(speed>180) speed=180;
    f.speed=speed;
}

void Widget::sendFrame()
{
    CarFrame f;
    readState(f);
    if (board && board->isOpen())
        board->sendDownlink(f);
    socket->write(serializeFrame(f));
    ui->speedLabel->setText(QString::number(f.speed,'f',1));
   ui->timeLabel->setText(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
}
void Widget::on_leftBtn_clicked()
{
    wheel-=30;
    if(wheel<-180)
    {
        wheel=-180;
    }
}


void Widget::on_rightBtn_clicked()
{
    wheel+=30;
    if(wheel>180)
    {
        wheel=180;
    }
}


void Widget::on_resetBtn_clicked()
{
    wheel=0;
}
void Widget::refreshPortCombo()
{
    const QStringList ports = board->availablePortNames();

    if (ports == m_lastPorts)          // 列表没变就别动 UI，否则会把用户当前的选择刷掉
        return;

    m_lastPorts = ports;

    const QString cur = ui->portCombo->currentText();
    ui->portCombo->clear();
    ui->portCombo->addItems(ports);

    const int idx = ui->portCombo->findText(cur);
    if (idx >= 0)
        ui->portCombo->setCurrentIndex(idx);
}

// 1s 一次：刷新端口列表 + 如果用户没主动断开、端口又回来了，就自动重连
void Widget::onScanTimeout()
{
    refreshPortCombo();

    if (!m_autoReconnect)     return;   // 用户主动断开的，不抢
    if (board->isOpen())      return;   // 已经开着，不用管
    if (m_lastPort.isEmpty()) return;   // 从来没连过，不猜

    if (m_lastPorts.contains(m_lastPort))   // 端口回来了 → 自动重连
    {
        if (board->openPort(m_lastPort))
        {
            ui->portOpenBtn->setText("断开板子");
            ui->boardStateLabel->setText("已重连 " + m_lastPort + "，等待数据...");
        }
    }
}

void Widget::on_portOpenBtn_clicked()
{
    // 已经连着 → 断开
    if (board->isOpen())
    {
        board->closePort();
        offlineTimer->stop();
        boardOnline = false;
        m_autoReconnect = false;        // ★ 用户主动断开：明确表示"我不要它自己回来"
        ui->portOpenBtn->setText("连接板子");
        ui->boardStateLabel->setText("板子未连接");
        return;
    }

    // 未连接 → 打开下拉框选中的串口
    const QString name = ui->portCombo->currentText();
    if (name.isEmpty())
    {
        QMessageBox::warning(this, "串口", "没有可用串口");
        return;
    }

    if (!board->openPort(name))
    {
        QMessageBox::warning(this, "串口", "串口打开失败：" + board->portName());
        return;
    }

    m_lastPort      = name;            // ★ 记住这个端口，拔了再插时用它重连
    m_autoReconnect = true;            // ★ 用户主动连的，允许自动重连

    ui->portOpenBtn->setText("断开板子");
    ui->boardStateLabel->setText("等待板子数据...");
}
void Widget::onBoardStateReady(const BoardState &state)
{
    boardState = state;
    offlineTimer->start();                 // 每收到一帧就重启看门狗

    if (!boardOnline)                      // 只在"离线 → 在线"这一刻刷 UI，避免 10Hz 无谓重绘
    {
        boardOnline = true;
        ui->boardStateLabel->setText("板子已连接 " + board->portName());
    }
}

void Widget::onBoardDisconnected()
{
    offlineTimer->stop();
    boardOnline = false;
    ui->portOpenBtn->setText("连接板子");
    ui->boardStateLabel->setText("板子未连接");
}

void Widget::onOfflineTimeout()
{
    // 800ms 内没有新的板子数据，判定离线，回退到模拟器 UI 输入
    boardOnline = false;
    offlineTimer->stop();
    ui->boardStateLabel->setText("板子未连接");
    // 注意：这里【不要】动 m_autoReconnect —— 这是意外掉线，用户没要求断开，
    // 所以保持 true，等板子回来时自动重连。只有用户点"断开板子"才置 false。
}
