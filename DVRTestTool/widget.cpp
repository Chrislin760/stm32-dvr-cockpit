#include "widget.h"
#include "ui_widget.h"
#include "vehiclestatusdialog.h"
#include "musicplayerdialog.h"
#include "eventlog.h"
#include "eventlogdialog.h"
#include "reverseradardialog.h"
#include "themehelper.h"
#include <QDateTime>
#include <QCloseEvent>
#include <QEvent>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QPixmap>
#include <QStyle>
#include <cmath>           // std::pow（刹车踏板非线性）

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

    // 仿真主循环【窗口一打开就转】，不等"连接服务器"。
    //
    // 原来是在 on_connectBtn_clicked() 里连上之后才 start()，结果是：
    // 没连服务器时踩油门，踏板在动、速度表永远 0，看着就像"键盘坏了"；
    // 行车日志也不会记任何东西。而仿真（算速度、判事件）和发送（TCP）
    // 本来就是两件事，没理由捆在一起。现在连接只负责"把帧发出去"。
    sendTimer->start();

    ui->ipEdit->setText("127.0.0.1");
    ui->portEdit->setText(QString::number(GAME_PORT));

    // 默认挂 1 档而不是空挡。
    // 真车停车确实挂空挡，但那是模拟器：进来一看空挡，踩油门车不走，
    // 第一反应会是"油门坏了"。挂 1 档 = 上车就能开，符合直觉。
    ui->gear1->setChecked(true);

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

    /* 挡位牌的点击走 requestGear()，不是直接放行。
     *
     * bindRadio 里的 lambda 已经先把 radio 点上了才发信号，所以这里被拒时
     * 要调 selectGear(m_gearCur) 把状态收回去 —— 用户看到的是"点了没反应，
     * 下面提示一行红字说明为什么"，而不是"点了跳过去又被弹回来"的闪烁。 */
    connect(ui->gearPlate, &GearPlateWidget::gearChanged,
            this, &Widget::requestGear);

    // 挡位提示的自动恢复定时器。单发，触发后把文字还原成常态说明。
    m_hintTimer = new QTimer(this);
    m_hintTimer->setSingleShot(true);
    connect(m_hintTimer, &QTimer::timeout, this, &Widget::refreshGearHint);

    /* 默认挂 1 挡。
     *
     * 这里必须用 selectGear(1) 而不是 gearPlate->setActive(1)：
     * 本函数开头那句 ui->gear1->setChecked(true) 已经被 bindRadio 记成
     * m_active = 1，再 setActive(0) 会把挡位反推回空挡 —— 于是"默认为 1 挡"
     * 只写在注释里，实际启动是 N 挡，踩油门车不走。
     * （这个坑是这次加自动挡才发现的：自动挡逻辑读到的初始挡位一直是 N。） */
    selectGear(1);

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

    // 转角旋钮不再显示。
    //
    // 方向盘本尊已经支持三路输入（鼠标拖拽 / A·D 键 / 下方五个按钮），
    // 这个小旋钮是同一件事的第四种入口，功能完全重叠；它挤在转角文字右边
    // 还破坏了中轴线对称 —— 一块座的视觉重心应该落在方向盘正下方。
    // 隐藏而不是删除：wheelDial 仍参与 setValue/setRange（不影响数值一致性），
    // 只是不再占布局空间（隐藏的控件尺寸按 0 计算，两侧弹簧自动把文字推到正中）。
    ui->wheelDial->hide();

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
    ui->boardStateLabel->setText("开发板未连接");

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

    // 4-G：车载音乐播放器。也是构造时建好但不 show。
    m_musicDlg = new MusicPlayerDialog(this);

    /* ---------- 倒车雷达影像 ----------
     * 纯 QPainter 自绘的子窗口，四个实时量（挡位/车速/转角/红外）每帧推给它。
     * 这里连 dialogHidden()：窗口被关掉（无论用户点 × 还是 R 挡联动收回）时，
     * 把"由 R 挡拉起"的标记清掉，否则下次切出 R 挡会对一个已关闭的窗口再 hide()。
     */
    m_reverseDlg = new ReverseRadarDialog(this);
    connect(m_reverseDlg, &ReverseRadarDialog::dialogHidden, this, [this] {
        m_reverseShownByR = false;
    });

    /* ---------- 行车日志（第6课 SQLite） ----------
     * 数据库文件放在 exe 同目录：drive_events.db。
     * 和 drv_music_playlist.dat 一个思路 —— 不往 AppData 里塞，
     * 拷走整个文件夹就能带着历史记录走，演示/答辩最省事。
     */
    m_eventLog = new EventLog(this);
    if (!m_eventLog->open(QStringLiteral("drive_events.db")))
    {
        // 打不开不影响开车，只是日志功能不可用。不弹窗打断启动流程，
        // 用户点了"行车日志"按钮自然会看到窗口里的报错。
        qWarning() << "[EventLog] 打开失败:" << m_eventLog->lastError();
    }
    m_logDlg = new EventLogDialog(m_eventLog, this);

    /* ---------- 键盘驾驶（第2课事件机制） ---------- */
    // 把三个踏板和方向盘旋钮的焦点能力关掉。
    //
    // 为什么：QSlider / QDial 默认吃方向键 —— 用户点一下滑块，
    // 之后按 ← → 就变成"微调滑块"，主窗口的 keyPressEvent 根本收不到，
    // 键盘驾驶直接失效。设成 NoFocus 之后方向键会冒泡到主窗口，
    // 而鼠标拖动照常工作（拖动不需要焦点）。
    for (auto *w : {static_cast<QWidget *>(ui->accSlider),
                    static_cast<QWidget *>(ui->brakeSlider),
                    static_cast<QWidget *>(ui->clutchSlider),
                    static_cast<QWidget *>(ui->wheelDial)})
    {
        w->setFocusPolicy(Qt::NoFocus);
    }

    m_keyTimer = new QTimer(this);
    m_keyTimer->setInterval(20);          // 50Hz
    connect(m_keyTimer, &QTimer::timeout, this, &Widget::onKeyDriveTick);

    // ★ 应用级事件过滤器：驾驶员按键在送到任何控件之前先经过这里。
    //   没有它，焦点一旦跑到输入框 / 按钮 / 下拉框上，键盘驾驶就"时好时坏"。
    qApp->installEventFilter(this);

    // IP / 端口是窗口里仅有的两个真需要打字的控件。
    // 输完按回车就把键盘还给方向盘 —— 否则用户在里面按 W 是在打字而不是踩油门，
    // 而且没有任何提示，很容易以为"键盘坏了"。
    for (QLineEdit *le : {ui->ipEdit, ui->portEdit})
    {
        le->setFocusPolicy(Qt::ClickFocus);   // 只能用鼠标点进去，别被 Tab 带进去
        connect(le, &QLineEdit::returnPressed, this, [this] { setFocus(Qt::OtherFocusReason); });
    }

    // 构造里的 setFocus() 是在窗口还没 show 的时候调的，Qt 不保证它生效 ——
    // 真正显示出来之后焦点通常落在第一个能接受焦点的子控件上（串口下拉框之类）。
    // 键盘驾驶要的是"窗口一打开方向键就归我管"，所以 show 之后再抢一次。
    // 用 singleShot(0) 而不是 showEvent()，是因为这里只需要抢一次初始焦点；
    // 用户后来主动点某个输入框，让他去用输入框才是对的。
    QTimer::singleShot(0, this, [this] { setFocus(Qt::OtherFocusReason); });

    // 4-A4：故障注入
    connect(m_vehicleDlg, &VehicleStatusDialog::faultRequested,
            this, &Widget::onVehicleFaultRequested);
    m_faultTimer = new QTimer(this);
    m_faultTimer->setSingleShot(true);
    m_faultTimer->setInterval(3000);      // 3 秒后自动恢复
    connect(m_faultTimer, &QTimer::timeout, this, &Widget::clearVehicleFault);

    // 4-F：路面条件切换。μ 决定最大减速度和 ABS 何时介入。
    // 顺序就是下拉框里的顺序，onRoadChanged 按下标取 μ。
    ui->roadCombo->addItem(QStringLiteral("干沥青"),   0.85);
    ui->roadCombo->addItem(QStringLiteral("湿滑"),     0.55);
    ui->roadCombo->addItem(QStringLiteral("积雪"),     0.25);
    ui->roadCombo->addItem(QStringLiteral("结冰"),     0.10);
    connect(ui->roadCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &Widget::onRoadChanged);
    // 默认干沥青（idx 0）—— m_mu 已经在头里初始化成 0.85，这里不用再设。

    /* ---------- 配置回读 ----------
     * 必须放在【所有控件都初始化完之后】：它要往 roadCombo 里按下标找文字，
     * 而 roadCombo 的四项是本函数最后几行才 addItem 进去的。
     * 放早了 findText 找不到，路面就会永远是默认值。
     */
    loadConfig();

    // IP / 端口改完就存 —— 下次启动直接带出来，不用再敲一遍。
    // 用 editingFinished（回车或失焦）而不是 textChanged，
    // 否则敲 "127.0.0.1" 的过程中会写十几次文件。
    for (QLineEdit *le : {ui->ipEdit, ui->portEdit})
        connect(le, &QLineEdit::editingFinished, this, [this] { saveConfig(); });
}

Widget::~Widget()
{
    // 事件过滤器挂在 qApp 上，谁装谁拆 —— 不拆的话 Widget 析构后
    // 全局对象里还留着这个指针，下一次键盘事件就是野指针。
    qApp->removeEventFilter(this);
    delete ui;
}

void Widget::on_connectBtn_clicked()
{
    // 这里只负责 TCP 连接，不再管仿真定时器 —— 仿真窗口一打开就在跑。
    // 所以判断"现在是连着还是断着"要看 socket 的状态，不能再看 sendTimer。
    if (socket->state() == QAbstractSocket::ConnectedState)
    {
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
    ui->connectBtn->setText("断开");
}

void Widget::readState(CarFrame& f)
{
    // 自动挡要先算：它决定这一帧挂几挡，后面所有动力计算都依赖 f.gear。
    // 放在最前面，读挡位那几行才能读到刚切过去的挡。
    updateAutoGear();

    f.acc=ui->accSlider->value();
    f.brake=ui->brakeSlider->value();
    f.clutch=ui->clutchSlider->value();
    f.wheel=wheel;

    // ---- 车身面板上的开关（灯 / 车门 / 安全带）全部问子窗口要 ----
    // 注意这里是【可写副本】：板子接管和故障注入会改它，
    // 最后还要过一遍 normalizeCarLights() 才写进协议帧。
    CarLights L = m_vehicleDlg->readUi();

    /* ---- 手刹连锁：车没停稳，手刹拉不住 ----
     *
     * 真车的手刹是机械/电子驻车，车轮还在高速转的时候硬拉，轻则拉不住
     * 弹回去，重则手刹线绷断或者后轮抱死甩尾。这里按车速分两档处理：
     *
     *   · 5 km/h 以下：正常驻车，交给后面的动力学算；
     *   · 5~40 km/h：拉不住，杠杆自己弹回去，只给提示；
     *   · 40 km/h 以上：弹回去之外还判一次甩尾事故（这一档原来是直接
     *     判事故、不弹杠杆，用户看到的是"手刹明明拉着车却失控了"，
     *     现在把手刹也收回去，行为和提示才对得上）。
     *
     * 判"刚拉起"要看上升沿：手刹已经拉着的时候不能每帧都弹一次。
     */
    if (L.handbrake && !m_handbrakePrev)
    {
        if (m_speed > 40.0)
        {
            m_vehicleDlg->setHandbrake(false);
            L.handbrake = false;
            beginFault(QStringLiteral("高速拉手刹 → 后轮抱死甩尾失控"));
        }
        else if (m_speed > 5.0)
        {
            m_vehicleDlg->setHandbrake(false);
            L.handbrake = false;
            showGearHint(QStringLiteral("车辆未停稳，手刹拉不住"), true);
        }
    }
    m_handbrakePrev = L.handbrake;

    //挡位
    if(ui->gear1->isChecked()) f.gear=1;
    else if(ui->gear2->isChecked()) f.gear=2;
    else if(ui->gear3->isChecked()) f.gear=3;
    else if(ui->gear4->isChecked()) f.gear=4;
    else if(ui->gear5->isChecked()) f.gear=5;
    else if(ui->gearR->isChecked()) f.gear=6;
    else f.gear=0;

    m_gearCur = f.gear;

    // ---- 板子接管：方向盘 / 油门 / 转向灯 ----
    if (boardOnline)
    {
        f.wheel      = boardState.wheel;
        f.acc        = boardState.acc;
        L.leftTurn   = boardState.leftTurn;
        L.rightTurn  = boardState.rightTurn;
    }

    // ---- 4-F：刹车踏板速率 → 判急刹 + 方向盘变化率 → 判猛打 ----
    // 必须在故障注入【之前】算：故障会把 f.brake 改成 100、f.wheel 不变，
    // 那一帧的速率就失真了。
    // 急刹不是看踏板在哪，是看踏板【变化得多快】—— 滑块"点击跳值"天然是急刹，
    // "拖动"天然是缓踩，10Hz 采样足够分辨。
    // 猛打同理：看帧间角度差，不看当前角度。一次"猛打"按钮 = 90°/帧。
    {
        const double dt = sendTimer->interval() / 1000.0;
        m_brakeRate  = (f.brake - m_brakePrev) / qMax(dt, 0.001);
        m_brakePrev  = f.brake;
        m_panicBrake = (m_brakeRate > 120.0 && f.brake > 70);

        const int wheelDelta = qAbs(f.wheel - m_wheelPrev);
        m_wheelPrev  = f.wheel;
        m_hardSteer  = (wheelDelta > 60);
    }

    // ---- 4-F：事故触发（三种，共用 m_faultActive + 3s 恢复）----
    // ① 手刹高速：> 40 km/h 拉手刹 → 后轮抱死甩尾
    // ② 低附着路面高速急刹：μ<0.6 + >60 km/h + 急刹 → 轮胎抱死失控
    // ③ 低附着路面高速猛打：μ<0.6 + >60 km/h + 猛打 → 甩尾失控
    //
    // 真车在湿滑/冰雪路面上，轮胎侧向抓地力和纵向抓地力一起下降，
    // 高速时急刹（纵向力突变）或猛打（侧向力突变）都会突破轮胎极限。
    // 我们没有横向动力学模型画不出甩尾轨迹，但可以复用故障态：
    // 双闪 + 刹车到底 + fault，3 秒后恢复 = "失控后救车"。
    //
    // 只在非故障态触发，避免递归。原因写进 m_faultReason 给界面提示用。
    if (!m_faultActive)
    {
        // 手刹那一路已经搬到上面"手刹连锁"里去了 —— 那里要先把杠杆弹回去
        // 再判事故，顺序不能倒。这里只剩低附着路面的两种。
        if (m_mu < 0.6 && m_speed > 60.0 && (m_panicBrake || m_hardSteer))
        {
            beginFault(m_panicBrake
                           ? QStringLiteral("湿滑路面高速急刹 → 轮胎抱死失控")
                           : QStringLiteral("湿滑路面高速猛打方向 → 甩尾失控"));
        }
    }

    // ---- 故障注入：3 秒内强制双闪 + 刹车到底 + fault 标志 ----
    // 注意放在板子覆盖【之后】：故障是"车辆出事了"，优先级高于一切输入。
    // 手刹高速事故的触发在上面，到这里 m_faultActive 已经置位，这一帧就会生效。
    if (m_faultActive)
    {
        f.fault      = true;
        f.hazard     = true;
        f.brake      = 100;
    }

    // 刹车灯先按踏板算（面板上没有这个开关）。
    // 手刹那一路不写在这里 —— 交给 normalizeCarLights()，规则只留一份。
    L.brake = (f.brake > 0);

    // ================================================================
    //  现实联动归一化 —— 规则本体在 common/cockpit/cartopwidget.h
    //  的 normalizeCarLights()，这里只是调用点。
    //
    //  为什么调用点必须在这一行（而不是只在界面里拦）：
    //    readState 末尾是"人的意图"变成"车辆真实状态"的分界线，和
    //    updateDynamics() 是同一条缝：一个算速度，一个算灯。
    //    过了这一行，下游全是只读 —— 协议序列化、落库、GameServer 表格、
    //    GameClient 显示、串口下发板子。它们看到的都是"真车会怎么亮"。
    //
    //    只在界面里做（勾远光时顺手勾近光）挡不住板子接管和故障注入，
    //    那两条路是直接改 L 的；只在画图时兜底（CarTopWidget::setState）
    //    则数据库里存的仍是原始值，以后拿 CSV 算"夜间开灯率"就是错的。
    // ================================================================
    normalizeCarLights(L);

    // ---- 归一化完之后才写进协议帧 ----
    // 注意拷贝方向：这里是 L → f，不是 f → L。
    // 早先的写法是把复选框的值直接逐个写进 f，然后再就地改 f；
    // 现在改成先在一个 CarLights 里算完，最后一次性搬过去 ——
    // 因为界面那层也要用同一份规则，只有 CarLights 是两边都能装的结构。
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
    f.brakeLight= L.brake;
    f.doorFL = L.doorFL;  f.doorFR = L.doorFR;
    f.doorRL = L.doorRL;  f.doorRR = L.doorRR;
    f.beltFL = L.beltFL;  f.beltFR = L.beltFR;
    f.beltRL = L.beltRL;  f.beltRR = L.beltRR;
    // 倒车灯不在协议里：它由 gear==6 推导，是纯显示量。
    // 见 CarLights::reverse 的注释 —— 能算出来的状态不要存第二份。

    // ---- 纵向动力学 ----
    // 注意 f.speed 是整个流程的【最终产物】：前面所有输入（踏板、档位、手刹）
    // 都只是"意图"，真正决定车跑多快的是下面这个函数。
    //
    // dt 从 sendTimer 的间隔算，而不是写死 0.1 —— 以后把发送频率从 100ms
    // 改成 50ms，物理演化会自动跟着变，不会出现"改频率车就跑得更快"。
    updateDynamics(f, sendTimer->interval() / 1000.0);
}

/* ==================================================================
 *  纵向动力学模型
 *
 *  为什么需要它：原来的写法是
 *      speed += acc*0.02 - brake*0.03;
 *  只让"油门/刹车"能改变速度，【没有阻力】。结果就是油门一松，
 *  速度永远停在那个值 —— 踩到 180 松手，就永远是 180。
 *  而且离合、手刹、档位全是摆设。
 *
 *  这里按真车的纵向受力重写：
 *
 *      a = 驱动力 − 行驶阻力 − 制动
 *
 *  ┌─ 驱动力 ────────────────────────────────────────────────┐
 *  │ 内燃机的真实特性是两段式：                                │
 *  │   低速段：扭矩受限 → 加速度恒定（踩到底也就那么快）        │
 *  │   高速段：功率受限 → 加速度 ∝ 1/v（越快越没劲）           │
 *  │ 所以取 min(a_扭矩, P/v)，用分段函数近似这两段。            │
 *  │                                                          │
 *  │ 每个档位有自己的"最大加速度"和"能跑到的极速"：             │
 *  │   1 档最猛但只能到 45，5 档肉但能到 180 —— 这就是齿比。    │
 *  └──────────────────────────────────────────────────────────┘
 *  ┌─ 行驶阻力（一直都在，不管你有没有踩油门）───────────────┐
 *  │ 滚动阻力：常数项（轮胎变形、轴承摩擦）                     │
 *  │ 空气阻力：∝ v²（180km/h 时能到 3.5 km/h/s，很可观）       │
 *  │ 发动机制动：松油门且档位结合时额外 +3（引擎被车轮拖着转）   │
 *  │             —— 挂空挡/踩离合滑行时【没有】这一项，          │
 *  │                所以空挡滑得远，这是真实的                     │
 *  └──────────────────────────────────────────────────────────┘
 *  ┌─ 制动 ───────────────────────────────────────────────────┐
 *  │ 脚刹：0~28 km/h/s（满刹约 0.78g，接近真实急刹）           │
 *  │ 手刹：额外 15，并且【切断动力】—— 拉着手刹踩油门车不走     │
 *  └──────────────────────────────────────────────────────────┘
 *
 *  ⚠ 参数是按"运动型紧凑车 + 演示节奏"调的，不是精确物理仿真。
 *    真要严谨得建发动机万有特性曲线 MAP，那是另一个量级的工作。
 *    加速度比真车放大了约 2 倍：真实 1.6L 自吸 0-100 要 12 秒，
 *    现场演示时没人愿意对着屏幕等 12 秒，所以按"想让人看清、
 *    又不至于假到一眼看出"的节奏定在 6~7 秒。极速仍然受档位限制，
 *    齿比关系（低档猛、高档肉）也保留了。
 * ================================================================== */

namespace {

// 每个档位三个参数：低速段加速度、功率项、该档极速
struct GearSpec {
    double aMax;    // 低速段最大加速度 km/h/s（扭矩限制）
    double power;   // 功率项：高速段 a = power / v
    double vmax;    // 该档能跑到的最高速 km/h（红线/齿比决定）
};

// 下标就是协议里的 gear 值：0=空挡，1~5=前进挡，6=倒挡
//
// 注意 1~3 档的 aMax 都写成 18，不是偷懒：18 正好是干沥青上
// "前驱车 60% 载荷 × μ0.85 × g"能传下去的上限（见下面 aDrive 的 μ 限制），
// 再大的扭矩也只会变成轮胎打滑。湿滑/雪地/冰面会更低 —— 这就是
// 为什么低附着路面起步肉，物理上是对的。
const GearSpec kGears[7] = {
    //  aMax   power   vmax
    {  0.0,    0.0,    0.0},   // 0 空挡：动力完全断开
    { 18.0,  700.0,   45.0},   // 1 档：最猛，极速最低
    { 18.0, 1100.0,   75.0},   // 2 档
    { 18.0, 1500.0,  105.0},   // 3 档
    { 17.0, 1900.0,  140.0},   // 4 档
    { 16.0, 2400.0,  180.0},   // 5 档：最肉，能到 180
    {  6.0,  150.0,   25.0},   // 6 倒挡：倒车必须慢，极速 25
};

const double kRollResist   = 0.35;    // 滚动阻力 km/h/s
const double kAeroK        = 1.0e-4;  // 空气阻力：a = k * v²
const double kEngineBrake  = 5.0;     // 松油门时的发动机制动 km/h/s（和动力一起放大）
// 4-F 起，脚刹改成"非线性踏板 + 抓地力上限 + ABS"，原来的 kBrakeMax(28) 不再适用：
//   满刹请求 = pow(1,1.5)*34 ≈ 34，干沥青抓地力上限 μ·g ≈ 30，ABS 压到 30*0.93 ≈ 28。
//   数值上跟原来的 28 接近，但语义完全不同 —— 现在是"被轮胎上限卡住"，不是"踏板最大就这么多"。
const double kHandbrakeMax = 15.0;    // 手刹减速度
const double kVmaxLimit    = 180.0;   // 车速表上限

} // namespace

void Widget::updateDynamics(CarFrame& f, double dt)
{
    const GearSpec &g = kGears[qBound(0, f.gear, 6)];

    const double throttle     = qBound(0, f.acc,    100) / 100.0;
    const double brakePedal   = qBound(0, f.brake,  100) / 100.0;
    const double clutchFactor = 1.0 - qBound(0, f.clutch, 100) / 100.0;
    //  ↑ 离合器是【连续量】而不是开关：0=完全结合（动力 100%），
    //    100=踩到底（动力 0%），中间是半联动（动力按比例衰减）。
    //    现实中半联动能给一点蠕行动力，这里线性近似就够了。

    double v = m_speed;

    // ---------- 1. 动力到底有没有传到车轮 ----------
    // 四个条件缺一不可：挂了档、离合没踩到底、手刹松开、油门没松。
    const bool powerPath = (f.gear != 0)          // 空挡 = 动力断开
                        && (clutchFactor > 0.01)  // 离合踩到底 = 动力断开
                        && !f.handbrake;          // 手刹拉着 = 起步不了

    // ---------- 2. 驱动力 ----------
    double aDrive = 0.0;
    if (powerPath && throttle > 0.0) {
        // 扭矩段和功率段取小：低速时 min 取到 aMax（恒定推力），
        // 高速时 min 取到 power/v（越跑越没劲）。
        aDrive = qMin(g.aMax, g.power / qMax(1.0, v)) * throttle * clutchFactor;

        // 超过本档极速就迅速收油。用"超得越多减得越狠"而不是"直接归零"，
        // 否则速度会在极速点反复跳（加一帧、减一帧，指针抖）。
        if (v > g.vmax)
            aDrive = qMax(0.0, aDrive - (v - g.vmax) * 8.0);

        // 4-F-fix：μ 也限制驱动力。低附着路面大油门 → 驱动轮空转 →
        // 实际传到地面的力也受 μ 限制。驱动轮载荷约为车重 60%（前驱），
        // 所以上限 = μ × 0.6 × g。冰面上 aDrive 被 2.1 卡住，车几乎不走。
        aDrive = qMin(aDrive, m_mu * 35.3 * 0.6);
    }

    // ---------- 3. 行驶阻力 ----------
    // 只要车在动就一定有阻力，跟踩不踩油门无关。这正是原来缺的那一项。
    double aResist = 0.0;
    if (v > 0.01) {
        aResist = kRollResist + kAeroK * v * v;

        // 发动机制动：松油门 + 档位还结合着，引擎被车轮反拖着转。
        // 挂空挡或踩离合时【没有】这一项 —— 所以空挡滑行能滑很远，
        // 这是真实现象，不是 bug。
        if (powerPath && throttle < 0.01)
            aResist += kEngineBrake;

        // 超转拖拽：挂着低档跑高速（比如 1 档溜到 150），真车这时候
        // 发动机早被车轮拖到红线断油了，减速感非常明显。
        // 没有这一项的话，从 5 档降到 1 档只会被风阻慢慢拖下来，
        // 看着像"档位没生效"。系数按"超得越多拖得越狠"给。
        if (powerPath && v > g.vmax)
            aResist += (v - g.vmax) * 0.8;
    }

    // ---------- 4. 制动（4-F：非线性踏板 + 抓地力 + ABS）----------
    // 真实刹车踏板不是线性的：前段空行程、中段软、末段咬死。用 pow(p,1.5) 近似。
    const double aBrakeReq = std::pow(brakePedal, 1.5) * 34.0;   // 满刹请求 ~0.94g
    // μ·g·3.6 → km/h/s，轮胎能承受的最大纵向力。
    const double aGripMax  = m_mu * 35.3;
    //
    // 4-F-fix：μ 直接缩放整个制动力，而不只做极限天花板。
    // 原来 aBrakeReq < aGripMax 时（轻踩刹车）完全不受 μ 影响，
    // 导致干沥青和湿滑路面踩 50% 刹车效果完全一样——只有踩到 92%+
    // 触发 ABS 才看得出区别。现在用 gripScale = μ/0.85 缩放请求，
    // 轻踩也有差异。物理依据：低附着路面轮胎滑动率-制力曲线斜率更小，
    // 同样制动力矩请求，实际传递的减速力更低。
    //
    //   踩 50%（req=12）各路面实际制动力：
    //     干沥青 12×1.00=12  / 湿 12×0.65=7.8 / 雪 12×0.29=3.5 / 冰 12×0.12=1.4
    const double gripScale = m_mu / 0.85;
    double aBrake = qMin(aBrakeReq * gripScale, aGripMax);
    m_absActive = (aBrakeReq * gripScale >= aGripMax);
    // 手刹：额外 +15（驻车制动力）。高速拉手刹在 readState 里已经被触发成事故了，
    // 走到这里说明要么是低速驻车、要么是事故态中（fault 已把 brake 设到 100）。
    aBrake += (f.handbrake ? kHandbrakeMax : 0.0);

    // 脚刹和油门同时踩时，刹车力（~30）远大于最大驱动力（10），
    // 天然"刹车优先"，不用额外判断。

    // ---------- 5. 积分 ----------
    v += (aDrive - aResist - aBrake) * dt;

    if (v < 0.0)
        v = 0.0;                    // 本模型不模拟倒车负速度（倒车用 R 档表示方向）
    if (v > kVmaxLimit)
        v = kVmaxLimit;

    // 没有驱动力、速度又已经很小 → 直接归零。
    // 不然会停在 0.03 这种值上，界面上一直显示 0.0 但内部还在慢慢衰减。
    if (v < 0.3 && aDrive <= 0.0)
        v = 0.0;

    m_speed = v;
    f.speed = float(v);
}

void Widget::sendFrame()
{
    CarFrame f;
    readState(f);

    // 事件落库（第6课 SQLite）。
    // 放在 readState 之后：这一帧的速度/方向盘/刹车/路面μ 都已经算完了，
    // 记进去的才是"车当时真正的状态"，而不是用户的意图。
    checkEvents(f);

    if (board && board->isOpen())
        board->sendDownlink(f);
    // 发送必须用 packFrame（带 4 字节长度前缀），不能再用 serializeFrame 裸帧。
    // 原因见 common/protocol.h 里"帧封装"那段：TCP 没有消息边界，
    // 裸帧发出去对面没法判断一帧到哪里结束，一旦粘包就丢数据。
    //
    // 没连服务器也要照常算物理、刷界面、写日志，只是不发包 ——
    // 未连接时 write() 会失败并把 socket 置成错误态，所以先看一眼状态。
    if (socket->state() == QAbstractSocket::ConnectedState)
        socket->write(packFrame(f));

    /* ---------- 4-A 皮肤：把这一帧的数据喂给三个可视化控件 ---------- */
    ui->speedLabel->setText(QString("%1 km/h").arg(f.speed, 0, 'f', 1));
    ui->speedDial->setSpeed(f.speed);
    ui->gearPlate->setActive(f.gear);

    // 4-F：ABS 指示灯。只在状态变化时 polish，避免每帧重算样式。
    // m_absActive 是 updateDynamics 里设的 —— 请求制动力超过轮胎抓地力时为 true。
    if (ui->absLabel->property("on").toBool() != m_absActive)
    {
        ui->absLabel->setProperty("on", m_absActive);
        style()->unpolish(ui->absLabel);
        style()->polish(ui->absLabel);
    }

    // 4-F：事故警示条。m_faultActive 时显示原因，恢复后隐藏。
    // 每帧都 setText/setVisible 没关系（QLabel 相同文字不会触发重绘），
    // 不像 QSS polish 那么重。
    if (m_faultActive)
    {
        ui->faultBar->setText(QStringLiteral("  ⚠ 失控 ") + m_faultReason);
        ui->faultBar->setVisible(true);
    }
    else
    {
        ui->faultBar->setVisible(false);
    }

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
    // 倒车灯是派生量：挂 R 档就亮，不用协议里存一份
    disp.reverse = (f.gear == 6);

    m_vehicleDlg->applyState(disp, f.fault, boardOnline, f.speed);

    // 方向盘三件套一起跟着走。注意这里【不能】用 syncWheelUi()：
    // 板子在线时 f.wheel 来自 boardState，只该"显示"，不该反写回 wheel 变量，
    // 否则用户拖方向盘的结果会被板子数据顶掉、而 wheel 又反过来污染 Dial。
    ui->steerWheel->setAngle(f.wheel);
    ui->wheelAngleLabel->setText(QString("方向盘转角: %1°").arg(f.wheel));
    {
        QSignalBlocker block(ui->wheelDial);   // 只显示，不触发 valueChanged
        ui->wheelDial->setValue(f.wheel);
    }

    // 倒车雷达影像：同步四路实时量 + 处理"挂 R 挡自动弹出"
    syncReverseRadar(f);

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
            QStringLiteral("方向盘正由开发板接管，断开连接后才能手动操作"));
        ui->wheelDial->setToolTip(
            QStringLiteral("方向盘正由开发板接管，断开连接后才能手动操作"));
        ui->accSlider->setToolTip(
            QStringLiteral("油门正由开发板上的编码器接管，断开连接后才能手动操作"));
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
            ui->portOpenBtn->setText("断开开发板");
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
        ui->portOpenBtn->setText("连接开发板");
        ui->boardStateLabel->setText("开发板未连接");
        setSteerInputEnabled(true);     // 方向盘还给用户
        resetSensorUi();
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

    ui->portOpenBtn->setText("断开开发板");
    ui->boardStateLabel->setText("等待开发板数据...");
}
void Widget::onBoardStateReady(const BoardState &state)
{
    boardState = state;
    offlineTimer->start();                 // 每收到一帧就重启看门狗

    if (!boardOnline)                      // 只在"离线 → 在线"这一刻刷 UI，避免 10Hz 无谓重绘
    {
        boardOnline = true;
        ui->boardStateLabel->setText("开发板已连接 " + board->portName());
        setSteerInputEnabled(false);       // 方向盘交给板子：按钮变暗、拖不动
    }

    updateSensorUi(state);
}

void Widget::updateSensorUi(const BoardState &s)
{
    /* 板载传感器显示。
     *
     * 两条原则：
     *   1) 只在【文本真的变了】才 setText —— 这函数是 10Hz 调用的，
     *      每次都 setText 会让 QLabel 反复 relayout，白耗 CPU。
     *   2) 雷达的颜色只在状态翻转时才 polish —— QSS 的 dynamic property
     *      改了不会自动重绘，必须 unpolish/polish 一次；但每帧都做就太重了。
     */
    if (!s.hasSensor)
    {
        // 老固件（5 段报文）没这两个字段，显示"--"比显示 0.0℃ 诚实
        if (ui->tempLabel->text() != QStringLiteral("车内 --.-℃"))
            ui->tempLabel->setText(QStringLiteral("车内 --.-℃"));
        setRadarAlert(false, QStringLiteral("雷达 --"));
        return;
    }

    // 温度：0.1℃ 的分辨率，x10 存的是整数，这里除回来
    const int t = s.tempX10;
    const QString tempText = QStringLiteral("车内 %1%2.%3℃")
                                 .arg(t < 0 ? QStringLiteral("-") : QString())
                                 .arg(qAbs(t) / 10)
                                 .arg(qAbs(t) % 10);
    if (ui->tempLabel->text() != tempText)
        ui->tempLabel->setText(tempText);

    setRadarAlert(s.irNear,
                  s.irNear ? QStringLiteral("雷达 近！") : QStringLiteral("雷达 安全"));
}

void Widget::setRadarAlert(bool on, const QString &text)
{
    const bool was = ui->radarLabel->property("alert").toBool();
    if (ui->radarLabel->text() != text)
        ui->radarLabel->setText(text);

    if (was == on)
        return;

    // 动态属性变了要手动重刷样式，否则 QSS 里 [alert="true"] 那条不生效
    ui->radarLabel->setProperty("alert", on);
    ui->radarLabel->style()->unpolish(ui->radarLabel);
    ui->radarLabel->style()->polish(ui->radarLabel);
}

void Widget::resetSensorUi()
{
    // 板子没了就别再显示上一次的读数，否则界面上会留一个
    // "永远 26.5℃"的假温度 —— 比不显示更误导。
    if (ui->tempLabel->text() != QStringLiteral("车内 --.-℃"))
        ui->tempLabel->setText(QStringLiteral("车内 --.-℃"));
    setRadarAlert(false, QStringLiteral("雷达 --"));

    // 喇叭也归板子管：板子断了就别让"鸣笛中"的提示一直挂着。
    // （固件那边有 1 秒收声保护，这里只是把界面状态对齐。）
    if (m_kHorn)
        setHorn(false);
}

void Widget::onBoardDisconnected()
{
    offlineTimer->stop();
    boardOnline = false;
    ui->portOpenBtn->setText("连接开发板");
    ui->boardStateLabel->setText("开发板未连接");
    setSteerInputEnabled(true);            // 手动断开 → 方向盘还给用户
    resetSensorUi();
}

void Widget::onOfflineTimeout()
{
    // 800ms 内没有新的板子数据，判定离线，回退到模拟器 UI 输入
    boardOnline = false;
    offlineTimer->stop();
    ui->boardStateLabel->setText("开发板未连接");
    setSteerInputEnabled(true);            // 超时回退 → 方向盘还给用户
    resetSensorUi();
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
//  4-G：车载音乐播放器（第4课 QMediaPlayer + 第5课多窗体）
// ------------------------------------------------------------------

void Widget::on_btn_openMusic_clicked()
{
    // 和车身面板完全一样的逻辑：show() 非模态，可以一边开车一边听歌。
    if (!m_musicDlg->isVisible())
    {
        // 贴着主窗口右边放（如果车身面板已经开着就往下叠）
        QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
        int x = geometry().right() + 12;
        int y = geometry().top();

        // 右边放不下就退回主窗口居中
        if (x + m_musicDlg->width() > avail.right())
        {
            x = geometry().center().x() - m_musicDlg->width() / 2;
            y = geometry().center().y() - m_musicDlg->height() / 2;
        }
        x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - m_musicDlg->width()));
        y = qBound(avail.top(),  y, qMax(avail.top(),  avail.bottom() - m_musicDlg->height()));

        m_musicDlg->move(x, y);
    }

    m_musicDlg->show();
    m_musicDlg->raise();
    m_musicDlg->activateWindow();
}

// ------------------------------------------------------------------
//  4-A4：模拟发生故障
// ------------------------------------------------------------------

void Widget::beginFault(const QString &reason)
{
    m_faultActive = true;
    m_faultReason = reason;
    m_faultTimer->start();     // 3 秒后 clearVehicleFault()
    showFaultDialog();
}

void Widget::showFaultDialog()
{
    // 上一次的框还开着（手动连点按钮）→ 先关掉，避免弹一堆叠在一起。
    if (m_faultBox)
        m_faultBox->close();

    auto *box = new QMessageBox(this);
    box->setIcon(QMessageBox::Warning);
    box->setWindowTitle(QStringLiteral("车辆失控"));
    box->setText(QStringLiteral("车辆已失控"));
    box->setInformativeText(m_faultReason
                            + QStringLiteral("\n\n双闪已点亮、刹车已到底，3 秒后自动恢复。"));
    box->setStandardButtons(QMessageBox::NoButton);
    box->addButton(QStringLiteral("知道了"), QMessageBox::AcceptRole);
    box->setAttribute(Qt::WA_DeleteOnClose);
    box->setWindowModality(Qt::WindowModal);
    applyTheme(box);           // 子窗口不继承主窗口样式，否则弹出个白底框

    /* ★ 用 open() 而不是 exec()。
     *
     * exec() 会开一个【局部事件循环】把调用者卡在这儿 —— 弹窗是 10Hz
     * 的 sendFrame() 里触发的，一卡就整条仿真管线停住：车速不再积分、
     * 仪表不再刷新、3 秒后自动恢复的定时器也进不来。
     *
     * open() 只是把对话框 show 出来并设成窗口模态（挡住主窗口输入，
     * 但事件循环照常转），本函数立刻返回。模态该有的"必须先处理弹窗"
     * 语义一点没丢，只是不阻塞程序。 */
    box->open();
    m_faultBox = box;
}

void Widget::onVehicleFaultRequested()
{
    // 故障不是"立刻死机"，而是一段有始有终的过程，方便演示：
    //   0~3 秒：双闪 + 刹车踩到底 + 帧里 fault=true → 速度会自己掉下来
    //   3 秒后：自动恢复，hazard 和 fault 都回 false
    //
    // 为什么是 3 秒：短了看不及，长了演示要干等。而且 3 秒正好够速度从
    // 60 km/h 掉到 0（刹车 100 时每帧 -3，10Hz 就是 -30/s）。
    beginFault(QStringLiteral("手动注入故障（车身面板触发）"));

    // 立刻刷新一次，别等下一个 100ms 才看到车亮起来
    sendFrame();
}

void Widget::clearVehicleFault()
{
    m_faultActive = false;
    m_faultReason.clear();

    // 故障恢复，警示框也一起收掉 —— 用户可能还没点"知道了"。
    // m_faultBox 是 QPointer：用户自己点过"知道了"的话它已经是空的了。
    if (m_faultBox)
        m_faultBox->close();

    sendFrame();   // 这一帧会把 faultBar 隐藏掉
}

// ------------------------------------------------------------------
//  4-F：路面条件切换
//
//  下拉框每一项挂了一个 μ 值（构造时 addItem 的第二个参数）。
//  切换后直接改 m_mu，updateDynamics 下一帧就用新值算抓地力上限。
//
//  为什么用 itemData 而不是 switch(idx)：
//    顺序就是下拉框顺序，硬编码下标也行；但 itemData 把"文字"和"数值"绑在一起，
//    以后改顺序、加项都不用动这里。这也是 Qt 下拉框挂用户数据的惯用法。
// ------------------------------------------------------------------
void Widget::onRoadChanged(int idx)
{
    const double mu = ui->roadCombo->itemData(idx).toDouble();
    if (mu > 0.0)
        m_mu = mu;

    // 路面切换也记一条。
    // 为什么这个不需要边沿检测：它是"用户点了下拉框"这种离散动作，
    // 一次点击只触发一次，本来就不会连发。
    // 之所以要记：以后翻日志看到"某次急刹发生在积雪路面"，
    // 才知道当时为什么刹不住 —— 没有这一条，事故记录就少了上下文。
    if (m_eventLog && m_eventLog->isOpen())
        m_eventLog->append(QStringLiteral("ROAD"), m_speed, wheel,
                           ui->brakeSlider->value(), m_mu,
                           QStringLiteral("路面切换为 %1（附着系数 %2）")
                               .arg(ui->roadCombo->currentText())
                               .arg(m_mu, 0, 'f', 2));

    saveConfig();      // 下次启动还是这条路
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

/* ==================================================================
 *  行车日志（第 6 课 SQLite）
 * ================================================================== */

void Widget::checkEvents(const CarFrame &f)
{
    if (!m_eventLog || !m_eventLog->isOpen())
        return;

    // ★ 全部用"上升沿"判断：只有【上一帧假 → 这一帧真】才写一条。
    //   否则 10Hz 的 sendFrame 会把一次 3 秒的事故刷成 30 条重复记录。
    //   这和 readState() 里判急刹/猛打是同一个思路：看变化，不看状态。

    // ① 失控事故 —— 最重的一条，detail 直接写事故原因
    const bool accident = m_faultActive;
    if (accident && !m_evAccident)
        m_eventLog->append(QStringLiteral("ACCIDENT"), f.speed, f.wheel, f.brake,
                           m_mu, m_faultReason);
    m_evAccident = accident;

    // ② 急刹 —— 踏板变化率 > 120%/s 且已踩过 70%
    if (m_panicBrake && !m_evPanic)
        m_eventLog->append(QStringLiteral("PANIC"), f.speed, f.wheel, f.brake, m_mu,
                           QStringLiteral("刹车踩到 %1%，速率 %2%/s")
                               .arg(f.brake).arg(qRound(m_brakeRate)));
    m_evPanic = m_panicBrake;

    // ③ 猛打方向 —— 帧间角度变化 > 60°
    if (m_hardSteer && !m_evHardSteer)
        m_eventLog->append(QStringLiteral("HARDSTEER"), f.speed, f.wheel, f.brake, m_mu,
                           QStringLiteral("方向盘打到 %1°（帧间变化超过 60°）")
                               .arg(f.wheel));
    m_evHardSteer = m_hardSteer;

    // ④ 超速 —— 上 120 km/h 记一次，掉下来再上去才记第二次
    const bool over = (f.speed > 120.0);
    if (over && !m_evOverSpeed)
        m_eventLog->append(QStringLiteral("OVERSPEED"), f.speed, f.wheel, f.brake, m_mu,
                           QStringLiteral("车速 %1 km/h，超过 120 限速")
                               .arg(f.speed, 0, 'f', 1));
    m_evOverSpeed = over;

    // ⑤ 行驶中开门 —— 停着开门是正常操作，>5 km/h 才叫危险
    const bool doorOpen = (f.doorFL || f.doorFR || f.doorRL || f.doorRR)
                          && f.speed > 5.0;
    if (doorOpen && !m_evDoorOpen) {
        QStringList which;
        if (f.doorFL) which << QStringLiteral("左前");
        if (f.doorFR) which << QStringLiteral("右前");
        if (f.doorRL) which << QStringLiteral("左后");
        if (f.doorRR) which << QStringLiteral("右后");
        m_eventLog->append(QStringLiteral("DOOR"), f.speed, f.wheel, f.brake, m_mu,
                           QStringLiteral("%1 车门在行驶中打开").arg(which.join("/")));
    }
    m_evDoorOpen = doorOpen;

    // ⑥ 行驶中未系安全带 —— 法规口径 20 km/h 起提醒
    const bool noBelt = !(f.beltFL && f.beltFR && f.beltRL && f.beltRR)
                        && f.speed > 20.0;
    if (noBelt && !m_evNoBelt)
        m_eventLog->append(QStringLiteral("BELT"), f.speed, f.wheel, f.brake, m_mu,
                           QStringLiteral("车速 %1 km/h 仍有乘员未系安全带")
                               .arg(f.speed, 0, 'f', 1));
    m_evNoBelt = noBelt;
}

void Widget::on_btn_openLog_clicked()
{
    // 和车身面板 / 音乐窗口同一套摆放逻辑：贴着主窗口右边，放不下就居中。
    if (!m_logDlg->isVisible())
    {
        QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
        int x = geometry().right() + 12;
        int y = geometry().top() + 40;

        if (x + m_logDlg->width() > avail.right())
        {
            x = geometry().center().x() - m_logDlg->width() / 2;
            y = geometry().center().y() - m_logDlg->height() / 2;
        }
        x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - m_logDlg->width()));
        y = qBound(avail.top(),  y, qMax(avail.top(),  avail.bottom() - m_logDlg->height()));

        m_logDlg->move(x, y);
    }

    // 打开前先刷一次 —— 用户可能刚跑完一次事故才想起来看
    m_logDlg->reload();
    m_logDlg->show();
    m_logDlg->raise();
    m_logDlg->activateWindow();
}

// ------------------------------------------------------------------
//  倒车雷达影像
// ------------------------------------------------------------------

void Widget::on_btn_openReverseRadar_clicked()
{
    // 同样是 show() 非模态：倒车影像要能一边看一边挂挡、打方向。
    if (!m_reverseDlg->isVisible())
    {
        QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);

        // 倒车影像比较宽，优先放主窗口正下方；下方放不下就居中。
        int x = geometry().center().x() - m_reverseDlg->width() / 2;
        int y = geometry().bottom() + 10;

        if (y + m_reverseDlg->height() > avail.bottom())
            y = geometry().center().y() - m_reverseDlg->height() / 2;

        x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - m_reverseDlg->width()));
        y = qBound(avail.top(),  y, qMax(avail.top(),  avail.bottom() - m_reverseDlg->height()));

        m_reverseDlg->move(x, y);
    }

    // 手动打开的不计入"R 挡拉起"，这样用户切出 R 挡时它不会被自动关掉。
    m_reverseShownByR = false;

    m_reverseDlg->show();
    m_reverseDlg->raise();
    m_reverseDlg->activateWindow();
}

void Widget::syncReverseRadar(const CarFrame &f)
{
    /* 红外读数只在板子在线时才可信。
     *
     * 板子没接的时候，BoardState 里那个 irNear 是上一次的残值（甚至是初始的
     * false）—— 直接拿来用就会出现"明明没装传感器却一直显示后方安全"，
     * 这比不显示更误导。所以离线时传 sensorOnline = false，让窗口显示 "--"。 */
    const bool radarNear    = boardOnline && boardState.irNear;
    const bool sensorOnline = boardOnline && boardState.hasSensor;

    /* ---------- 挂 R 挡自动弹出 / 自动关闭 ----------
     *
     * 只在【挡位发生变化】的那一帧动作，不是每帧都判断 —— 否则用户在 R 挡里
     * 手动关掉窗口，100ms 后又会被弹出来，变成关不掉的窗口。
     */
    const bool inR = (f.gear == 6);

    if (inR && !m_gearWasR)
    {
        if (m_reverseDlg->autoShowOnR())
        {
            /* 只有"这一下是我们自己拉起来的"才记归属。
             *
             * 如果窗口本来就开着（用户刚手动点过按钮），这里就不能改标记 ——
             * 否则切出 R 挡时会把他手动打开的窗口一起收走，等于抢操作权。 */
            if (!m_reverseDlg->isVisible())
            {
                QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
                int x = geometry().center().x() - m_reverseDlg->width() / 2;
                int y = geometry().bottom() + 10;
                if (y + m_reverseDlg->height() > avail.bottom())
                    y = geometry().center().y() - m_reverseDlg->height() / 2;
                x = qBound(avail.left(), x, qMax(avail.left(), avail.right() - m_reverseDlg->width()));
                y = qBound(avail.top(),  y, qMax(avail.top(),  avail.bottom() - m_reverseDlg->height()));
                m_reverseDlg->move(x, y);

                m_reverseDlg->show();
                m_reverseDlg->raise();
                m_reverseShownByR = true;
            }
        }
    }
    else if (!inR && m_gearWasR)
    {
        // 只在"是 R 挡拉起来的"前提下才收回，手动打开的窗口归用户自己管
        if (m_reverseShownByR && m_reverseDlg->autoShowOnR())
            m_reverseDlg->hide();
        m_reverseShownByR = false;
    }

    m_gearWasR = inR;

    /* 每帧都推一次，不管窗口开没开。
     *
     * 这样"点按钮打开"的头一帧就是最新数据，而不是 100ms 前的旧画面。
     * 隐藏状态下 update() 是空操作，代价只有四个成员赋值。 */
    m_reverseDlg->syncState(f.gear, f.speed, f.wheel, radarNear, sensorOnline);
}

/* ==================================================================
 *  键盘驾驶（第 2 课 事件机制）
 * ================================================================== */

/* 白名单：只有这些键会被 eventFilter 从控件手里抢走。
 * 不能无条件拦截，否则 Tab 导航、输入法、Ctrl+C 这些全都废了。 */
bool Widget::isDriveKey(int key)
{
    switch (key)
    {
    case Qt::Key_W: case Qt::Key_S: case Qt::Key_A: case Qt::Key_D:
    case Qt::Key_Up: case Qt::Key_Down: case Qt::Key_Left: case Qt::Key_Right:
    case Qt::Key_X: case Qt::Key_Z: case Qt::Key_Space:
    case Qt::Key_0: case Qt::Key_1: case Qt::Key_2: case Qt::Key_3:
    case Qt::Key_4: case Qt::Key_5: case Qt::Key_R:
    case Qt::Key_H:
    case Qt::Key_F1: case Qt::Key_Escape:
        return true;
    default:
        return false;
    }
}

bool Widget::eventFilter(QObject *obj, QEvent *ev)
{
    /* ---- 鼠标一碰控件，就把对应的量从键盘手里收回 ----
     *
     * 否则会出现"我和键盘抢方向盘"：用户用鼠标把油门拖到 40%，
     * 键盘那套回位逻辑还惦记着"这个值是我写的"，20ms 后给他退回去。
     * 按下鼠标 = 我接管，这是最符合直觉的约定。 */
    if (ev->type() == QEvent::MouseButtonPress)
    {
        if (obj == ui->accSlider)                              m_kbAcc   = false;
        if (obj == ui->brakeSlider)                            m_kbBrake = false;
        if (obj == ui->wheelDial || obj == ui->steerWheel)     m_kbWheel = false;
    }

    /* ---- 驾驶键：在主窗口激活的前提下，先斩后奏 ---- */
    if ((ev->type() == QEvent::KeyPress || ev->type() == QEvent::KeyRelease)
        && isActiveWindow())
    {
        QKeyEvent *ke = static_cast<QKeyEvent *>(ev);

        // 文本输入框里不抢：用户真的在输 IP，W 就得是字母 W。
        // （输完按回车会把焦点还给主窗口，见构造函数里的 returnPressed。）
        const bool typing = qobject_cast<QLineEdit *>(obj) != nullptr;

        if (!typing && isDriveKey(ke->key()))
        {
            if (ev->type() == QEvent::KeyPress) keyPressEvent(ke);
            else                                keyReleaseEvent(ke);
            return true;   // 吞掉，别让按钮把空格当点击、别让下拉框吃方向键
        }
    }

    return QWidget::eventFilter(obj, ev);
}

void Widget::changeEvent(QEvent *ev)
{
    /* 窗口失去激活（Alt+Tab、点开子窗口、弹了消息框）时，
     * 后面的 keyRelease 根本不会送到这里 —— 焦点已经不在本窗口了。
     * 结果 m_kAcc 永远停在 true：定时器一直跑、油门卡在 100%，
     * 回来再按什么键都像"失灵"。所以这里主动把键松开。
     *
     * 注意只清"按键状态"，不清 m_kbXxx —— 留着它，踏板会在定时器里
     * 自己慢慢回位到 0，跟真的松脚一样。 */
    if (ev->type() == QEvent::ActivationChange && !isActiveWindow())
        releaseDriveKeys();

    QWidget::changeEvent(ev);
}

void Widget::releaseDriveKeys()
{
    const bool hadKey = m_kAcc || m_kBrake || m_kLeft || m_kRight
                        || m_kHandbrake || m_kHorn;
    if (!hadKey)
        return;

    m_kAcc = m_kBrake = m_kLeft = m_kRight = false;

    if (m_kHandbrake)
    {
        m_kHandbrake = false;
        if (m_vehicleDlg)                     // 键盘拉的手刹，键盘负责放下
            m_vehicleDlg->setHandbrake(false);
    }
    if (m_kHorn)
        setHorn(false);                       // 切走窗口必须收声，不能一直鸣笛

    updateKeyTimer();   // 若还有踏板要回位，定时器会继续跑到回位结束
}

void Widget::setHorn(bool on)
{
    if (m_kHorn == on)
        return;

    m_kHorn = on;
    // 只改 BoardLink 里的状态，真正的字节由下一次 sendDownlink()（10Hz）带出去。
    // 最多延迟 100ms，人感觉不到；这样做的好处是喇叭和灯光走同一条路，
    // 不用为它单独开一条"立即发送"的旁路。
    board->setHorn(on);
    ui->hornLabel->setVisible(on);
}

void Widget::updateKeyTimer()
{
    // 有任意驾驶键按着，或者有踏板/方向盘正在自动回位，就得继续跑。
    //
    // 为什么不一直跑：定时器一直开着的话，用户用鼠标把油门拖到 40%，
    // 松手后 20ms 定时器又会按"当前状态"去写滑块 —— 现在虽然
    // 只在需要时才写，但停掉更省心，也省 CPU。
    const bool any = m_kAcc || m_kBrake || m_kLeft || m_kRight
                     || m_kbAcc || m_kbBrake || m_kbWheel;
    if (any && !m_keyTimer->isActive())
        m_keyTimer->start();
    else if (!any && m_keyTimer->isActive())
        m_keyTimer->stop();
}

void Widget::selectGear(int idx)
{
    switch (idx)
    {
    case 0: ui->gearN->setChecked(true); break;
    case 1: ui->gear1->setChecked(true); break;
    case 2: ui->gear2->setChecked(true); break;
    case 3: ui->gear3->setChecked(true); break;
    case 4: ui->gear4->setChecked(true); break;
    case 5: ui->gear5->setChecked(true); break;
    case 6: ui->gearR->setChecked(true); break;
    default: return;
    }
    // 界面上的挡位底板跟着亮 —— radio 是隐藏的，只负责存状态
    ui->gearPlate->setActive(idx);

    m_gearCur = idx;
    refreshGearHint();
}

// ------------------------------------------------------------------
//  换挡规则 + 自动挡
// ------------------------------------------------------------------

void Widget::requestGear(int idx)
{
    if (idx < 0 || idx > 6)
        return;

    // 重入保护：下面被拒绝时会调 selectGear() 把挡位改回去，
    // 那一改又会触发 gearPlate::gearChanged → 再进本函数。
    if (m_gearGuard)
        return;
    if (idx == m_gearCur)
        return;                       // 就在这个挡上，不用折腾

    const bool autoMode = ui->autoGearCheck->isChecked();

    /* 被拒时的统一收尾。
     *
     * 顺序很讲究：必须【先】把挡位改回去，【再】写提示文字。
     * 反过来的话，selectGear() 内部那句 refreshGearHint() 会立刻把
     * 刚写上去的红字覆盖成常态文字，用户看到的就是"点了没反应、也没原因"。
     */
    auto reject = [this](const QString &why)
    {
        m_gearGuard = true;
        selectGear(m_gearCur);        // 把刚点出去的改动收回来
        m_gearGuard = false;
        showGearHint(why, true);
    };

    /* ---- 规则①：自动挡模式下，挡位由车速说了算 ---- */
    if (autoMode && idx >= 1 && idx <= 5)
    {
        reject(QStringLiteral("自动挡模式下挡位由车速决定"));
        return;
    }

    /* ---- 规则②：换挡要踩离合（回空挡不需要）---- */
    if (idx != 0 && ui->clutchSlider->value() < 20)
    {
        reject(QStringLiteral("不踩下离合无法换挡"));
        return;
    }

    /* ---- 规则③：手动挡模式，行驶中只能切空挡或倒挡 ----
     * 车还在动的时候从 3 挡直接跳 5 挡，只有模拟器才干得出来：
     * 真车这么做会把同步器打碎。这里只放行 N（滑行）和 R。
     */
    if (!autoMode && idx >= 1 && idx <= 5 && m_speed > 5.0)
    {
        reject(QStringLiteral("行驶中只能切空挡或倒挡"));
        return;
    }

    selectGear(idx);
}

void Widget::updateAutoGear()
{
    if (!ui->autoGearCheck->isChecked())
        return;

    const int g = m_gearCur;

    // 空挡和倒挡不归自动挡管 —— 自动变速箱也有 N 和 R，由人来选。
    if (g < 1 || g > 5)
        return;

    /* 换挡点（km/h）。升挡和降挡之间故意留了 8~12 的间隔，
     * 这就是"迟滞"：不这么做的话，车速停在 38 附近会 2↔3 挡来回跳，
     * 挡位牌一闪一闪，动力也跟着一顿一顿。
     */
    static const double kUp[6]   = { 0, 22, 38, 56, 74, 0 };  // g 挡升到 g+1 的车速
    static const double kDown[6] = { 0,  0, 14, 28, 44, 62 };  // g 挡降回 g-1 的车速

    int target = g;

    if (g < 5 && kUp[g] > 0 && m_speed > kUp[g])
        target = g + 1;
    else if (g > 1 && kDown[g] > 0 && m_speed < kDown[g])
        target = g - 1;

    if (target != g)
        selectGear(target);           // 内部切换，不走 requestGear 的校验
}

void Widget::showGearHint(const QString &text, bool warn)
{
    // 动态属性改了必须手动重刷样式，否则 QSS 里 [warn="true"] 那条不生效
    if (ui->gearHintLabel->property("warn").toBool() != warn)
    {
        ui->gearHintLabel->setProperty("warn", warn);
        ui->gearHintLabel->style()->unpolish(ui->gearHintLabel);
        ui->gearHintLabel->style()->polish(ui->gearHintLabel);
    }
    ui->gearHintLabel->setText(text);

    // 1.6 秒后自动回到常态文字。用单发定时器而不是每帧判断时间戳，
    // 因为这里只需要"提示显示多久"，和仿真帧率无关。
    if (warn)
        m_hintTimer->start(1600);
}

void Widget::refreshGearHint()
{
    if (ui->autoGearCheck->isChecked())
    {
        const QString g = (m_gearCur == 6) ? QStringLiteral("R")
                        : (m_gearCur == 0) ? QStringLiteral("N")
                                           : QString::number(m_gearCur);
        showGearHint(QStringLiteral("自动挡 · 当前 %1 挡").arg(g), false);
    }
    else
    {
        showGearHint(QStringLiteral("手动挡 · 踩离合才能换挡"), false);
    }
}

void Widget::on_autoGearCheck_toggled(bool on)
{
    // 自动挡下挡位由车速接管，手动挡下交还给用户 —— 这是同一个开关的两面。
    // 注意挡位牌【始终】可以点：点上去如果不是时候，requestGear() 会拒掉
    // 并在下面写一行红字说明原因。做成"点了完全没反应"反而像坏了。
    if (on && (m_gearCur == 0 || m_gearCur == 6))
        selectGear(1);                // 从 N/R 切进自动挡，先挂 1 挡，否则车不走

    refreshGearHint();
    saveConfig();
}

/* ==================================================================
 *  配置持久化
 * ================================================================== */

void Widget::loadConfig()
{
    QSettings cfg(QCoreApplication::applicationDirPath() + QStringLiteral("/drv_config.ini"),
                  QSettings::IniFormat);

    // 自动挡开关。要注意 setChecked() 会触发 toggled → on_autoGearCheck_toggled
    // → saveConfig()，属于"读的时候顺手写一次"，无害但没必要，
    // 所以用 QSignalBlocker 挡住，读完再手动应用一次。
    {
        const bool autoGear = cfg.value(QStringLiteral("gear/auto"), true).toBool();
        QSignalBlocker block(ui->autoGearCheck);
        ui->autoGearCheck->setChecked(autoGear);
    }

    // 路面条件：存文字而不是下标 —— 以后中间插一条"砂石路"，
    // 下标会整体错位，存到用户身上就是"上次选的结冰变成积雪"。
    const QString road = cfg.value(QStringLiteral("drive/road")).toString();
    if (!road.isEmpty())
    {
        const int idx = ui->roadCombo->findText(road);
        if (idx >= 0)
        {
            QSignalBlocker block(ui->roadCombo);
            ui->roadCombo->setCurrentIndex(idx);
            m_mu = ui->roadCombo->itemData(idx).toDouble();
        }
    }

    ui->ipEdit->setText(cfg.value(QStringLiteral("net/ip"),
                                  QStringLiteral("127.0.0.1")).toString());
    ui->portEdit->setText(cfg.value(QStringLiteral("net/port"),
                                    QString::number(GAME_PORT)).toString());

    // 串口【不】从配置里恢复：m_lastPort 一旦有值，1 秒后的扫描就会
    // 自动去连那块板子，连上之后方向盘输入会被板子接管 —— 用户刚打开
    // 程序还没反应过来，方向盘就先动不了了，容易以为程序坏了。
    // 板子什么时候连，交给用户点"连接板子"。

    refreshGearHint();
}

void Widget::saveConfig()
{
    QSettings cfg(QCoreApplication::applicationDirPath() + QStringLiteral("/drv_config.ini"),
                  QSettings::IniFormat);

    cfg.setValue(QStringLiteral("gear/auto"), ui->autoGearCheck->isChecked());
    cfg.setValue(QStringLiteral("drive/road"), ui->roadCombo->currentText());
    cfg.setValue(QStringLiteral("net/ip"),     ui->ipEdit->text());
    cfg.setValue(QStringLiteral("net/port"),   ui->portEdit->text());
    cfg.sync();
}


void Widget::onKeyDriveTick()
{
    // 每 tick 变化的量 = 每秒变化量 × tick 时长。
    // 写成"按秒"而不是"每帧固定几格"，改 interval 手感不会变。
    const double dt = m_keyTimer->interval() / 1000.0;

    // 板子接管时油门 / 方向盘都归板子（编码器），键盘不再参与；
    // 顺手把"归键盘管"的标志清掉，免得拔了板子突然开始回位。
    if (boardOnline)
        m_kbAcc = m_kbBrake = m_kbWheel = false;

    /* ---------- 油门：踩下 100%/s，松开 250%/s 回位 ----------
     *
     * 回位就是真实的回位弹簧：脚一抬，踏板在 0.4 秒内弹回 0，
     * 节气门跟着合上。不是"松开就瞬间归零"，也不是"松开就卡住不动"。 */
    if (m_kAcc) {
        m_kbAcc = true;
        const int step = qMax(1, int(100.0 * dt + 0.5));
        ui->accSlider->setValue(qMin(100, ui->accSlider->value() + step));
    } else if (m_kbAcc) {
        const int v = ui->accSlider->value() - qMax(1, int(250.0 * dt + 0.5));
        if (v <= 0) { ui->accSlider->setValue(0); m_kbAcc = false; }
        else        { ui->accSlider->setValue(v); }
    }

    /* ---------- 刹车：踩下 200%/s，松开 400%/s 回位 ----------
     *
     * 刹车回位比油门快得多 —— 真实刹车踏板靠回位弹簧 + 液压反推，
     * 抬脚基本是"啪"一下就回位，这也是为什么点刹能点得那么频。
     *
     * 踩到底会跨过 70% 且速率超过 120%/s，【会被判成急刹】——
     * 这不是 bug：0.5 秒把刹车踩到底本来就是急刹。
     * 想轻刹就按一下就松开，踏板会停在半路再慢慢回位。 */
    if (m_kBrake) {
        m_kbBrake = true;
        const int step = qMax(1, int(200.0 * dt + 0.5));
        ui->brakeSlider->setValue(qMin(100, ui->brakeSlider->value() + step));
    } else if (m_kbBrake) {
        const int v = ui->brakeSlider->value() - qMax(1, int(400.0 * dt + 0.5));
        if (v <= 0) { ui->brakeSlider->setValue(0); m_kbBrake = false; }
        else        { ui->brakeSlider->setValue(v); }
    }

    /* ---------- 方向盘 ---------- */
    if (!boardOnline)
    {
        if (m_kLeft != m_kRight)           // 只按一个方向（两个都按 = 对抗，不动）
        {
            m_kbWheel = true;
            const int step = qMax(1, int(180.0 * dt + 0.5));   // 1 秒打满
            wheel = qBound(-180, wheel + (m_kRight ? step : -step), 180);
            syncWheelUi();
            m_wheelPrev = wheel;   // 别让键盘的平滑转动被误判成"猛打"
        }
        else if (m_kbWheel)
        {
            /* 松手回正。真实车是靠主销后倾产生的回正力矩把前轮拉直的，
             * 力矩随车速增大 —— 所以停着几乎不回正，跑起来松手一下就直了。
             * 这里用 180°/s（静止）到 360°/s（60km/h 以上）近似这条曲线。
             * 360°/s × 0.1s 帧 = 36° < 60°，也不会被误判成"猛打方向"。 */
            const double rate = 180.0 + 3.0 * qMin(m_speed, 60.0);
            const int step = qMax(1, int(rate * dt + 0.5));
            if (qAbs(wheel) <= step) { wheel = 0; m_kbWheel = false; }
            else                     { wheel += (wheel > 0 ? -step : step); }
            syncWheelUi();
            m_wheelPrev = wheel;
        }
    }
}

void Widget::keyPressEvent(QKeyEvent *e)
{
    // 长按重复事件直接吞掉：真正的连续变化由 20ms 定时器负责。
    // 不吞的话 Windows 会每 30ms 补一个 press，和定时器叠加起来速度翻倍。
    if (e->isAutoRepeat()) {
        e->accept();
        return;
    }

    switch (e->key())
    {
    /* ---- 踏板与方向：按住持续生效 ---- */
    case Qt::Key_W:
    case Qt::Key_Up:
        m_kAcc = true;   updateKeyTimer(); break;
    case Qt::Key_S:
    case Qt::Key_Down:
        m_kBrake = true; updateKeyTimer(); break;
    case Qt::Key_A:
    case Qt::Key_Left:
        m_kLeft = true;  updateKeyTimer(); break;
    case Qt::Key_D:
    case Qt::Key_Right:
        m_kRight = true; updateKeyTimer(); break;

    /* ---- 一键到底：演示"急刹"最方便 ---- */
    case Qt::Key_X:
        // 直接写 100，一帧跳变 = 变化率爆表，必判急刹。
        // 语义是"一脚跺到底并踩住"：按住 X 就保持 100%，松开走正常回位，
        // 不然踩到底就再也松不开，车一直停在那儿，看着像"按键坏了"。
        ui->brakeSlider->setValue(100);
        m_kBrake = true;
        m_kbBrake = true;
        updateKeyTimer();
        break;
    case Qt::Key_Z:
        ui->accSlider->setValue(100);
        m_kAcc = true;
        m_kbAcc = true;
        updateKeyTimer();
        break;

    /* ---- 手刹：按住 = 拉起（>40km/h 会直接触发甩尾事故）---- */
    case Qt::Key_Space:
        if (!m_kHandbrake) {
            m_kHandbrake = true;
            m_vehicleDlg->setHandbrake(true);
        }
        break;

    /* ---- 喇叭：按住长鸣，松开即停 ---- */
    case Qt::Key_H:
        if (!m_kHorn)
            setHorn(true);
        break;

    /* ---- 档位 ---- */
    case Qt::Key_0: requestGear(0); break;
    case Qt::Key_1: requestGear(1); break;
    case Qt::Key_2: requestGear(2); break;
    case Qt::Key_3: requestGear(3); break;
    case Qt::Key_4: requestGear(4); break;
    case Qt::Key_5: requestGear(5); break;
    case Qt::Key_R: requestGear(6); break;

    /* ---- 帮助 / 退出 ---- */
    case Qt::Key_F1:
        QMessageBox::information(this, QStringLiteral("键盘驾驶"),
            QStringLiteral(
                "W / ↑      油门（握住加油，松手 0.4 秒自动回位）\n"
                "S / ↓      刹车（松手 0.25 秒自动回位）\n"
                "A / ←  D / →   方向盘左 / 右（松手自动回正，越快越灵）\n"
                "X          刹车一脚到底（急刹演示，松开自动回位）\n"
                "Z          油门一脚到底\n"
                "空格        手刹（按住拉起，>40km/h 直接甩尾）\n"
                "H          喇叭（按住长鸣，开发板上的蜂鸣器响）\n"
                "0~5 / R    空挡 / 1~5 挡 / 倒挡\n"
                "F1         本帮助\n"
                "Esc        退出\n\n"
                "按了没反应？点一下窗口空白处或标题栏，\n"
                "让键盘焦点回到主窗口（IP 输入框里打字时不会开车）。"));
        break;
    case Qt::Key_Escape:
        close();
        break;

    default:
        // 不认识的键交回父类，别把 Tab 导航、输入法这些吃掉
        QWidget::keyPressEvent(e);
        return;
    }
    e->accept();
}

void Widget::keyReleaseEvent(QKeyEvent *e)
{
    if (e->isAutoRepeat()) {
        e->accept();
        return;
    }

    switch (e->key())
    {
    case Qt::Key_W:
    case Qt::Key_Up:     m_kAcc = false;   updateKeyTimer(); break;
    case Qt::Key_S:
    case Qt::Key_Down:   m_kBrake = false; updateKeyTimer(); break;
    case Qt::Key_A:
    case Qt::Key_Left:   m_kLeft = false;  updateKeyTimer(); break;
    case Qt::Key_D:
    case Qt::Key_Right:  m_kRight = false; updateKeyTimer(); break;
    case Qt::Key_X:      m_kBrake = false; updateKeyTimer(); break;
    case Qt::Key_Z:      m_kAcc = false;   updateKeyTimer(); break;
    case Qt::Key_Space:
        if (m_kHandbrake) {
            m_kHandbrake = false;
            m_vehicleDlg->setHandbrake(false);
        }
        break;
    case Qt::Key_H:
        if (m_kHorn)
            setHorn(false);
        break;
    default:
        QWidget::keyReleaseEvent(e);
        return;
    }
    e->accept();
}

void Widget::closeEvent(QCloseEvent *e)
{
    // 只在"串口还连着"的时候拦一下。
    //
    // 为什么不无脑弹确认：日志是即时落库的，不存在"没保存"的风险；
    // 每次关窗都问一遍会非常烦人，用户最后会养成闭眼点 Yes 的习惯，
    // 到时候真该拦的那次也拦不住。
    // 真正值得拦的只有一种情况：还在和开发板通信，直接退出会让板子
    // 停在上一次下发的状态（比如双闪开着）没人管。
    if (board && board->isOpen())
    {
        const auto ret = QMessageBox::question(
            this, QStringLiteral("退出"),
            QStringLiteral("串口 %1 还连着开发板，退出后开发板会停在上一次的状态。\n确定退出？")
                .arg(board->portName()),
            QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        if (ret != QMessageBox::Yes) {
            e->ignore();       // 第2课：ignore() = 阻止这次关闭
            return;
        }
        board->closePort();
    }
    e->accept();
}
