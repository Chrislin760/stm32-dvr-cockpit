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

    // 4-A4：故障注入
    connect(m_vehicleDlg, &VehicleStatusDialog::faultRequested,
            this, &Widget::onVehicleFaultRequested);
    m_faultTimer = new QTimer(this);
    m_faultTimer->setSingleShot(true);
    m_faultTimer->setInterval(3000);      // 3 秒后自动恢复
    connect(m_faultTimer, &QTimer::timeout, this, &Widget::clearVehicleFault);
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
    f.wheel=wheel;

    // ---- 车身面板上的开关（灯 / 车门 / 安全带）全部问子窗口要 ----
    const CarLights L = m_vehicleDlg->readUi();
    f.leftTurn  = L.leftTurn;
    f.rightTurn = L.rightTurn;
    f.hazard    = L.hazard;
    f.lowBeam   = L.lowBeam;
    f.highBeam  = L.highBeam;
    f.drl       = L.drl;
    f.frontPos  = L.frontPos;
    f.rearPos   = L.rearPos;
    f.fogLight  = L.fog;
    f.handbrake = L.handbrake;
    f.doorFL = L.doorFL;  f.doorFR = L.doorFR;
    f.doorRL = L.doorRL;  f.doorRR = L.doorRR;
    f.beltFL = L.beltFL;  f.beltFR = L.beltFR;
    f.beltRL = L.beltRL;  f.beltRR = L.beltRR;

    // 刹车灯由踏板决定，面板上没这个开关
    f.brakeLight=(f.brake>0);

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

    // ---- 故障注入：3 秒内强制双闪 + 刹车到底 + fault 标志 ----
    // 注意放在板子覆盖【之后】：故障是"车辆出事了"，优先级高于一切输入。
    if (m_faultActive)
    {
        f.fault      = true;
        f.hazard     = true;
        f.brake      = 100;
        f.brakeLight = true;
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
    // 发送必须用 packFrame（带 4 字节长度前缀），不能再用 serializeFrame 裸帧。
    // 原因见 common/protocol.h 里"帧封装"那段：TCP 没有消息边界，
    // 裸帧发出去对面没法判断一帧到哪里结束，一旦粘包就丢数据。
    socket->write(packFrame(f));

    /* ---------- 4-A 皮肤：把这一帧的数据喂给三个可视化控件 ---------- */
    ui->speedLabel->setText(QString("%1 km/h").arg(f.speed, 0, 'f', 1));
    ui->speedDial->setSpeed(f.speed);
    ui->gearPlate->setActive(f.gear);

    // 车身状态在独立面板里画。这里喂的是 f（已经被 boardState 覆盖过的"生效值"），
    // 不是复选框的原值 —— 板子在线时灯是板子说了算的，车身图必须跟板子走。
    CarLights disp;
    disp.leftTurn  = f.leftTurn;
    disp.rightTurn = f.rightTurn;
    disp.hazard    = f.hazard;
    disp.lowBeam   = f.lowBeam;
    disp.highBeam  = f.highBeam;
    disp.drl       = f.drl;
    disp.frontPos  = f.frontPos;
    disp.rearPos   = f.rearPos;
    disp.fog       = f.fogLight;
    disp.handbrake = f.handbrake;
    disp.brake     = f.brakeLight;
    disp.doorFL = f.doorFL;  disp.doorFR = f.doorFR;
    disp.doorRL = f.doorRL;  disp.doorRR = f.doorRR;
    disp.beltFL = f.beltFL;  disp.beltFR = f.beltFR;
    disp.beltRL = f.beltRL;  disp.beltRR = f.beltRR;

    m_vehicleDlg->applyState(disp, f.fault, boardOnline);

    // 方向盘三件套一起跟着走。注意这里【不能】用 syncWheelUi()：
    // 板子在线时 f.wheel 来自 boardState，只该"显示"，不该反写回 wheel 变量，
    // 否则用户拖方向盘的结果会被板子数据顶掉、而 wheel 又反过来污染 Dial。
    ui->steerWheel->setAngle(f.wheel);
    ui->wheelAngleLabel->setText(QString("方向盘转角: %1°").arg(f.wheel));
    {
        QSignalBlocker block(ui->wheelDial);   // 只显示，不触发 valueChanged
        ui->wheelDial->setValue(f.wheel);
    }

    // 老师那版顶上显示的是一个裸 Unix 时间戳（1793270428），
    // 可读性太差。这里两个都给：人能读的时间 + 机器用的时间戳。
    {
        const QDateTime now = QDateTime::currentDateTime();
        ui->timeLabel->setText(QString("%1    时间戳 %2")
                                   .arg(now.toString("yyyy-MM-dd hh:mm:ss"))
                                   .arg(now.toSecsSinceEpoch()));
    }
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

// 方向盘一类输入的可用性开关。板子接管时整体禁用，交接时恢复。
// 注意：这里禁用只影响"用户输入"，不影响 syncWheelUi() 往控件上画值
//       —— setEnabled(false) 的控件照样能被 setAngle()/setValue() 刷新。
void Widget::setSteerInputEnabled(bool on)
{
    const QList<QWidget *> ws = {
        ui->steerWheel,  ui->wheelDial,
        ui->leftBtn,     ui->rightBtn,    ui->resetBtn,
        ui->leftHardBtn, ui->rightHardBtn,
        ui->accSlider,          // 油门也归板子（编码器），同样要挡
    };
    for (QWidget *w : ws)
    {
        if (w)
            w->setEnabled(on);
    }

    if (!on)
    {
        ui->steerWheel->setToolTip(
            QStringLiteral("方向盘正由板子接管，断开板子后才能手动操作"));
        ui->wheelDial->setToolTip(
            QStringLiteral("方向盘正由板子接管，断开板子后才能手动操作"));
        ui->accSlider->setToolTip(
            QStringLiteral("油门正由板子上的编码器接管，断开板子后才能手动操作"));
    }
    else
    {
        ui->steerWheel->setToolTip(
            QStringLiteral("拖动方向盘，滚轮微调，双击回正"));
        ui->wheelDial->setToolTip(
            QStringLiteral("转角旋钮：拖动精调，滚轮微调"));
        ui->accSlider->setToolTip(QString());
    }
}

// 鼠标直接拖方向盘
void Widget::onWheelDragged(int deg)
{
    if (boardOnline) return;      // 板子接管中，手动操作无效（控件本身也已 setEnabled(false)）
    wheel = qBound(-180, deg, 180);
    syncWheelUi();
}

// 拖右下角的小旋钮 —— 第 7 课 Dial 那条链路
void Widget::onWheelDialMoved(int v)
{
    if (boardOnline) return;
    wheel = qBound(-180, v, 180);
    syncWheelUi();
}
void Widget::on_leftBtn_clicked()
{
    if (boardOnline) return;
    wheel-=30;
    if(wheel<-180)
    {
        wheel=-180;
    }
    syncWheelUi();          // 立刻转，不等 100ms 定时器
}


void Widget::on_rightBtn_clicked()
{
    if (boardOnline) return;
    wheel+=30;
    if(wheel>180)
    {
        wheel=180;
    }
    syncWheelUi();
}


void Widget::on_resetBtn_clicked()
{
    if (boardOnline) return;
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
        setSteerInputEnabled(true);     // 方向盘还给用户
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
        setSteerInputEnabled(false);       // 方向盘交给板子：按钮变暗、拖不动
    }
}

void Widget::onBoardDisconnected()
{
    offlineTimer->stop();
    boardOnline = false;
    ui->portOpenBtn->setText("连接板子");
    ui->boardStateLabel->setText("板子未连接");
    setSteerInputEnabled(true);            // 手动断开 → 方向盘还给用户
}

void Widget::onOfflineTimeout()
{
    // 800ms 内没有新的板子数据，判定离线，回退到模拟器 UI 输入
    boardOnline = false;
    offlineTimer->stop();
    ui->boardStateLabel->setText("板子未连接");
    setSteerInputEnabled(true);            // 超时回退 → 方向盘还给用户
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

// ------------------------------------------------------------------
//  4-A4：模拟发生故障
// ------------------------------------------------------------------

void Widget::onVehicleFaultRequested()
{
    // 故障不是"立刻死机"，而是一段有始有终的过程，方便演示：
    //   0~3 秒：双闪 + 刹车踩到底 + 帧里 fault=true → 速度会自己掉下来
    //   3 秒后：自动恢复，hazard 和 fault 都回 false
    //
    // 为什么是 3 秒：短了看不及，长了演示要干等。而且 3 秒正好够速度从
    // 60 km/h 掉到 0（刹车 100 时每帧 -3，10Hz 就是 -30/s）。
    m_faultActive = true;
    m_faultTimer->start();

    // 立刻刷新一次，别等下一个 100ms 才看到车亮起来
    sendFrame();
}

void Widget::clearVehicleFault()
{
    m_faultActive = false;
    sendFrame();
}

// ------------------------------------------------------------------
//  4-A4：猛打（一下 90°，正常"左打/右打"是 30°）
// ------------------------------------------------------------------
//  为什么单独做两个按钮而不是让用户连点三下：
//    "猛打方向"在真车上是应急操作（躲障碍），是一下子打到底，
//    连点三下语义就变成了"慢慢打"，演示时不好讲。
void Widget::on_leftHardBtn_clicked()
{
    if (boardOnline) return;
    wheel = qBound(-180, wheel - 90, 180);
    syncWheelUi();
}

void Widget::on_rightHardBtn_clicked()
{
    if (boardOnline) return;
    wheel = qBound(-180, wheel + 90, 180);
    syncWheelUi();
}
