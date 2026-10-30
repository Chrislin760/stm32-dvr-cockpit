#include "widget.h"
#include "ui_widget.h"
#include "vehiclestatusdialog.h"
#include "musicplayerdialog.h"
#include "themehelper.h"
#include <QDateTime>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QMessageBox>
#include <QScreen>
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

    // 4-G：车载音乐播放器。也是构造时建好但不 show。
    m_musicDlg = new MusicPlayerDialog(this);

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
    // 注意这里是【可写副本】：板子接管和故障注入会改它，
    // 最后还要过一遍 normalizeCarLights() 才写进协议帧。
    CarLights L = m_vehicleDlg->readUi();

    //挡位
    if(ui->gear1->isChecked()) f.gear=1;
    else if(ui->gear2->isChecked()) f.gear=2;
    else if(ui->gear3->isChecked()) f.gear=3;
    else if(ui->gear4->isChecked()) f.gear=4;
    else if(ui->gear5->isChecked()) f.gear=5;
    else if(ui->gearR->isChecked()) f.gear=6;
    else f.gear=0;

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
        if (L.handbrake && m_speed > 40.0)
        {
            m_faultActive = true;
            m_faultReason = QStringLiteral("高速拉手刹 → 后轮抱死甩尾失控");
            m_faultTimer->start();
        }
        else if (m_mu < 0.6 && m_speed > 60.0 && (m_panicBrake || m_hardSteer))
        {
            m_faultActive = true;
            if (m_panicBrake)
                m_faultReason = QStringLiteral("湿滑路面高速急刹 → 轮胎抱死失控");
            else
                m_faultReason = QStringLiteral("湿滑路面高速猛打方向 → 甩尾失控");
            m_faultTimer->start();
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
 *  ⚠ 参数是按"1.6L 家用车"调的手感，不是精确物理仿真。
 *    真要严谨得建发动机万有特性曲线 MAP，那是另一个量级的工作。
 * ================================================================== */

namespace {

// 每个档位三个参数：低速段加速度、功率项、该档极速
struct GearSpec {
    double aMax;    // 低速段最大加速度 km/h/s（扭矩限制）
    double power;   // 功率项：高速段 a = power / v
    double vmax;    // 该档能跑到的最高速 km/h（红线/齿比决定）
};

// 下标就是协议里的 gear 值：0=空挡，1~5=前进挡，6=倒挡
const GearSpec kGears[7] = {
    //  aMax   power   vmax
    {  0.0,    0.0,    0.0},   // 0 空挡：动力完全断开
    { 10.0,  600.0,   45.0},   // 1 档：最猛，极速最低
    {  8.0,  600.0,   75.0},   // 2 档
    {  6.5,  620.0,  105.0},   // 3 档
    {  5.0,  680.0,  140.0},   // 4 档
    {  4.5,  750.0,  180.0},   // 5 档：最肉，能到 180
    {  3.0,  200.0,   25.0},   // 6 倒挡：倒车必须慢，极速 25
};

const double kRollResist   = 0.35;    // 滚动阻力 km/h/s
const double kAeroK        = 1.0e-4;  // 空气阻力：a = k * v²
const double kEngineBrake  = 3.0;     // 松油门时的发动机制动 km/h/s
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

    // 4-G+：把车速推给音乐窗口做 SDVC（车速越高音量补得越多）。
    // 只在窗口可见时推，关着就跳过 —— 它自己会在打开时重新同步。
    if (m_musicDlg && m_musicDlg->isVisible())
        m_musicDlg->setVehicleSpeed(m_speed);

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

    // 立刻同步一次当前车速，不然要等下一个 100ms 帧才开始补偿
    m_musicDlg->setVehicleSpeed(m_speed);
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
    m_faultReason = QStringLiteral("手动注入故障（车身面板触发）");
    m_faultTimer->start();

    // 立刻刷新一次，别等下一个 100ms 才看到车亮起来
    sendFrame();
}

void Widget::clearVehicleFault()
{
    m_faultActive = false;
    m_faultReason.clear();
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
