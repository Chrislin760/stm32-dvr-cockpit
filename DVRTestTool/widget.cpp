#include "widget.h"
#include "ui_widget.h"
#include "vehiclestatusdialog.h"
#include "themehelper.h"
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QMessageBox>
#include <QScreen>
#include <QSignalBlocker>
#include <QPixmap>

/* ---------------------------------------------------------------
 *  UI 素材 / 主题相关的小工具
 * --------------------------------------------------------------- */

// applyTheme() 已经搬到 common/themehelper.h 了 —— 车身状态子窗口也要用同一份，
// 原来写成 static 只有本文件能用。

// 按百分比裁图 —— pedal.jpg 是一张 3 个踏板并排的图，
// 靠这个函数把左/中/右各切一块出来当三个踏板的"照片"。
static QPixmap cropFrac(const QPixmap &src, qreal x0, qreal x1, qreal y0, qreal y1)
{
    if (src.isNull())
        return QPixmap();
    const qreal w = src.width();
    const qreal h = src.height();
    const QRect r(int(x0 * w), int(y0 * h),
                  int((x1 - x0) * w), int((y1 - y0) * h));
    return src.copy(r);
}

// 把图片边缘做成径向淡出，融进面板背景。
// 车身俯视图四周本来就是深灰底，直接贴上去会在面板上露出一块方底，
// 用 DestinationIn + 径向渐变把外圈 alpha 打掉就看不出来了。
// 注：车顶图那套现在已经搬进 CarTopWidget，这里只剩踏板在用 cropFrac。

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
{
    ui->setupUi(this);
    setWindowTitle("DVRTestTool 车辆模拟器");
    applyTheme(this);
    setFocus();                       // 别让焦点落在串口下拉框上（会出现一圈红框，像报错）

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

    /* ---------- 4-A 皮肤：素材装配 ---------- */

    // 图标（资源里是 jpg，能当运行时窗口图标用；.exe 文件图标另说）
    setWindowIcon(QIcon(QStringLiteral(":/images/app_icon.jpg")));

    // 三个踏板的照片：从 pedal.jpg 里切
    const QPixmap pedalSrc(QStringLiteral(":/images/pedal.jpg"));
    const int pedalH = 100;
    if (!pedalSrc.isNull())
    {
        ui->pedalClutch->setPixmap(cropFrac(pedalSrc, 0.030, 0.310, 0.190, 0.740)
                                   .scaledToHeight(pedalH, Qt::SmoothTransformation));
        ui->pedalBrake->setPixmap(cropFrac(pedalSrc, 0.330, 0.660, 0.330, 0.630)
                                  .scaledToHeight(pedalH, Qt::SmoothTransformation));
        ui->pedalAcc->setPixmap(cropFrac(pedalSrc, 0.680, 0.920, 0.190, 0.740)
                                .scaledToHeight(pedalH, Qt::SmoothTransformation));
    }

    // 车身俯视监控图现在是 CarTopWidget，素材在它自己的构造函数里装配
    // （裁紧 + 边缘淡出 + 灯位标定都在那边，widget.cpp 不用管）

    // 7 个挡位 radio 是隐藏的（只用来让 readState() 读 isChecked()），
    // 把它们绑到挡位底板上，用户点底板 = 点 radio
    ui->gearRadiosHost->hide();
    ui->gearPlate->bindRadio(ui->gearN, 0);
    ui->gearPlate->bindRadio(ui->gear1, 1);
    ui->gearPlate->bindRadio(ui->gear2, 2);
    ui->gearPlate->bindRadio(ui->gear3, 3);
    ui->gearPlate->bindRadio(ui->gear4, 4);
    ui->gearPlate->bindRadio(ui->gear5, 5);
    ui->gearPlate->bindRadio(ui->gearR, 6);
    ui->gearPlate->setActive(0);

    /* ---------- 方向盘：可拖 + 旋钮驱动 ----------
     * 第 7 课那个"旋转的死亡圣器"demo 的链路是
     *      QDial::valueChanged(int) → item->setRotation(value)
     * 这里原样搬过来，只是 setRotation 换成 setAngle：
     *      QDial::valueChanged(int) → steerWheel->setAngle(deg)
     * 同时方向盘自己也认鼠标拖动（它内部就干着 Dial 的活），两边同步。
     *
     * 注：旋钮用的是 CockpitDial（QDial 子类，见 common/cockpit/cockpitdial.h）。
     * 没用原生 QDial 的外观，因为它在 Qt6 Fusion 下是个浅蓝灰圆盘、
     * 而且不吃 QPalette，压在暗色面板上非常突兀。
     */
    ui->wheelDial->setRange(-180, 180);
    ui->wheelDial->setValue(0);
    ui->wheelDial->setToolTip(QStringLiteral("转角旋钮：拖动精调，滚轮微调"));

    connect(ui->steerWheel, &SteerWheelWidget::angleChanged,
            this, &Widget::onWheelDragged);
    connect(ui->wheelDial,  &QDial::valueChanged,
            this, &Widget::onWheelDialMoved);

    /* ---------- 串口 ---------- */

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

    /* ---------- 4-B：车身状态面板（独立非模态子窗口） ---------- */

    // 对象现在就建好，但【不 show】。原因见 widget.h 里那几行注释：
    // 四个灯的复选框真身在这个对象里，主窗口 readState() 每帧都要读它。
    // 如果改成"点按钮才 new"，窗口没打开时 readState() 就没地方取值了。
    m_vehicleDlg = new VehicleStatusDialog(this);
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
    f.leftTurn=m_vehicleDlg->leftTurn();
    f.rightTurn=m_vehicleDlg->rightTurn();
    f.lowBeam=m_vehicleDlg->lowBeam();
    f.highBeam=m_vehicleDlg->highBeam();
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

    /* ---------- 4-A 皮肤：把这一帧的数据喂给三个可视化控件 ---------- */
    ui->speedLabel->setText(QString("%1 km/h").arg(f.speed, 0, 'f', 1));
    ui->speedDial->setSpeed(f.speed);
    ui->gearPlate->setActive(f.gear);

    // 车身灯在独立面板里画。这里喂的是 f（已经被 boardState 覆盖过的"生效值"），
    // 不是复选框的原值 —— 板子在线时灯是板子说了算的，车身图必须跟板子走。
    m_vehicleDlg->applyLightState(f.leftTurn, f.rightTurn,
                                   f.lowBeam, f.highBeam,
                                   f.brakeLight, boardOnline);

    // 方向盘三件套一起跟着走。注意这里【不能】用 syncWheelUi()：
    // 板子在线时 f.wheel 来自 boardState，只该"显示"，不该反写回 wheel 变量，
    // 否则用户拖方向盘的结果会被板子数据顶掉、而 wheel 又反过来污染 Dial。
    ui->steerWheel->setAngle(f.wheel);
    ui->wheelAngleLabel->setText(QString("方向盘转角: %1°").arg(f.wheel));
    {
        QSignalBlocker block(ui->wheelDial);   // 只显示，不触发 valueChanged
        ui->wheelDial->setValue(f.wheel);
    }

    ui->timeLabel->setText(QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss"));
}

// 把成员变量 wheel 同步到"方向盘 / 旋钮 / 文字"三处。
// 三处都是纯显示，所以统一在这里刷，避免各调各的刷漏一个。
void Widget::syncWheelUi()
{
    ui->steerWheel->setAngle(wheel);
    ui->wheelAngleLabel->setText(QString("方向盘转角: %1°").arg(wheel));

    QSignalBlocker block(ui->wheelDial);       // 防止 setValue 再回踢一次
    ui->wheelDial->setValue(wheel);
}

// 鼠标直接拖方向盘
void Widget::onWheelDragged(int deg)
{
    wheel = qBound(-180, deg, 180);
    syncWheelUi();
}

// 拖右下角的小旋钮 —— 第 7 课 Dial 那条链路
void Widget::onWheelDialMoved(int v)
{
    wheel = qBound(-180, v, 180);
    syncWheelUi();
}
void Widget::on_leftBtn_clicked()
{
    wheel-=30;
    if(wheel<-180)
    {
        wheel=-180;
    }
    syncWheelUi();          // 立刻转，不等 100ms 定时器
}


void Widget::on_rightBtn_clicked()
{
    wheel+=30;
    if(wheel>180)
    {
        wheel=180;
    }
    syncWheelUi();
}


void Widget::on_resetBtn_clicked()
{
    wheel=0;
    syncWheelUi();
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

// ------------------------------------------------------------------
//  4-B：车身状态面板
// ------------------------------------------------------------------

void Widget::on_btn_openVehicleStatus_clicked()
{
    // show() 而不是 exec()：
    //   exec() 会起一个【局部事件循环】，把父窗口的输入锁死 —— 方向盘拖不动、
    //   油门拖不动，正好和需求相反。show() 只是让窗口可见，两个窗口各自跑各自的
    //   事件循环，真正实现"一边开车一边看灯"。
    if (!m_vehicleDlg->isVisible())
    {
        // 第一次打开时贴着主窗口右边放，别挡住方向盘和油门
        QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
        int x = geometry().right() + 12;
        int y = geometry().top();

        // 右边放不下就退回主窗口上面居中
        if (x + m_vehicleDlg->width() > avail.right())
        {
            x = geometry().center().x() - m_vehicleDlg->width() / 2;
            y = geometry().center().y() - m_vehicleDlg->height() / 2;
        }
        // 兜底：别跑到屏幕外面（多屏/小屏都可能踩到）
        x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - m_vehicleDlg->width()));
        y = qBound(avail.top(),  y, qMax(avail.top(),  avail.bottom() - m_vehicleDlg->height()));

        m_vehicleDlg->move(x, y);
    }

    m_vehicleDlg->show();
    m_vehicleDlg->raise();            // 盖在主窗口上面，别一打开就被遮住
    m_vehicleDlg->activateWindow();
}
