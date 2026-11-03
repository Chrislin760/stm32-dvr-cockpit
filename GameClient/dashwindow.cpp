#include "dashwindow.h"
#include "ui_dashwindow.h"

#include "themehelper.h"

#include <QDebug>
#include <QIcon>
#include <QLabel>
#include <QHBoxLayout>

/** 指示灯的两套样式：点亮 / 熄灭。颜色由灯自己的 tone 决定，底纹统一。 */
static QString lampStyle(bool on, const QString &color)
{
    if (on) {
        return QStringLiteral(
            "QLabel{background-color:%1;color:#0B0C0E;border:1px solid %1;"
            "border-radius:13px;font-size:11px;font-weight:700;padding:0 6px;}").arg(color);
    }
    return QStringLiteral(
        "QLabel{background-color:#17181C;color:#5C6169;border:1px solid #2A2C32;"
        "border-radius:13px;font-size:11px;font-weight:600;padding:0 6px;}");
}

DashWindow::DashWindow(QTcpSocket* sock, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::DashWindow)
    , socket(sock)
{
    ui->setupUi(this);

    // GameClient 之前没套主题，所以窗口是 Windows 毛坯 —— 跟另外两个程序
    // 完全不像一个项目。这里补上：QSS 是逐窗口生效的，必须自己再套一次。
    applyTheme(this);

    setWindowTitle(QStringLiteral("行车记录仪仪表盘"));
    setWindowIcon(QIcon(QStringLiteral(":/images/app_icon.jpg")));

    // 只读：方向盘和挡位牌禁用鼠标输入。
    // 注意 setEnabled(false) 只挡鼠标事件，paintEvent 照常跑 ——
    // setAngle()/setActive() 也照常工作，所以画面还是会跟着数据动。
    // 速度表和车身图本来就没有鼠标交互，不用管。
    ui->steerWheel->setEnabled(false);
    ui->gearPlate->setEnabled(false);

    buildLamps();

    // 链路状态：连上就一直显示"在线"，断开立刻变灰。
    // 仪表盘最怕"画面定住了但没人发现" —— 有一盏明确的链路灯，
    // 演示时一眼就知道是车停了还是网络断了。
    ui->linkStateLabel->setStyleSheet(
        QStringLiteral("color:#33D17A;font-size:12px;font-weight:600;letter-spacing:1px;"));
    connect(socket, &QTcpSocket::disconnected, this, [this]() {
        ui->linkStateLabel->setText(QStringLiteral("○ 已断开"));
        ui->linkStateLabel->setStyleSheet(
            QStringLiteral("color:#7A808A;font-size:12px;font-weight:600;letter-spacing:1px;"));
    });

    connect(socket, &QTcpSocket::readyRead, this, &DashWindow::readyReadSlot);
}

DashWindow::~DashWindow()
{
    delete ui;
}

void DashWindow::buildLamps()
{
    // 灯的顺序 = 真实仪表盘从左到右的阅读顺序：转向 → 灯光 → 制动 → 车况 → 故障。
    //
    // 门和安全带合成一个"车况"灯而不是各占一个：中屏顶栏的宽度是要留给车身图的，
    // 十个灯会把它们挤成一条细缝。而且仪表盘本来就只该告诉驾驶员"有异常"，
    // 具体哪扇门开着、哪个座位没系，车身图上已经用高亮和橙色标出来了。
    struct Def { const char *key; const char *text; const char *color; };
    static const Def defs[] = {
        { "leftTurn",  "左转",   "#33D17A" },
        { "rightTurn", "右转",   "#33D17A" },
        { "hazard",    "双闪",   "#F5A623" },
        { "lowBeam",   "近光",   "#4A9EFF" },
        { "highBeam",  "远光",   "#4A9EFF" },
        { "brake",     "刹车",   "#FF3A2A" },
        { "handbrake", "手刹",   "#FF3A2A" },
        { "body",      "车况",   "#F5A623" },
        { "fault",     "故障",   "#FF3A2A" },
    };

    for (const Def &d : defs) {
        auto *lb = new QLabel(QString::fromUtf8(d.text), ui->indicatorHost);
        lb->setAlignment(Qt::AlignCenter);
        lb->setFixedHeight(26);
        lb->setMinimumWidth(48);
        lb->setStyleSheet(lampStyle(false, QString::fromLatin1(d.color)));
        ui->indicatorRow->addWidget(lb);

        Lamp lamp;
        lamp.widget = lb;
        lamp.color  = QString::fromLatin1(d.color);
        lamp.on     = false;
        m_lamps.insert(QString::fromLatin1(d.key), lamp);
    }
    ui->indicatorRow->addStretch(1);   // 灯靠左排，右边留白，不要被拉伸成等分
}

void DashWindow::setLamp(const QString &key, bool on)
{
    auto it = m_lamps.find(key);
    if (it == m_lamps.end() || it->on == on)
        return;

    it->on = on;
    it->widget->setStyleSheet(lampStyle(on, it->color));
}

void DashWindow::refreshLamps(const CarFrame &f, const CarLights &disp)
{
    // 转向灯：双闪时左右灯其实都在闪，但仪表盘只该亮"双闪"一个指示，
    // 否则三个绿灯一起跳，看不出到底是打了转向还是开了双闪。
    setLamp("leftTurn",  disp.leftTurn  && !disp.hazard);
    setLamp("rightTurn", disp.rightTurn && !disp.hazard);
    setLamp("hazard",    disp.hazard);
    setLamp("lowBeam",   disp.lowBeam);
    setLamp("highBeam",  disp.highBeam);
    setLamp("brake",     disp.brake);
    setLamp("handbrake", disp.handbrake);

    // 门 / 安全带聚合成一个"车况"灯 —— 仪表盘不需要告诉你是哪一扇门，
    // 它的职责只是提醒"有情况"，具体位置在中间的车身图上看。
    setLamp("body", disp.doorFL || disp.doorFR || disp.doorRL || disp.doorRR
                    || !(disp.beltFL && disp.beltFR && disp.beltRL && disp.beltRR));

    setLamp("fault", f.fault);
}

void DashWindow::readyReadSlot()
{
    // 先全部追加进缓冲区，再按长度前缀切帧。
    // 一次可能切出 0 帧（只收到半个包头）、1 帧（正常）、或多帧（粘包）。
    m_rxBuffer.append(socket->readAll());

    QList<CarFrame> frames;
    const int n = takeFrames(m_rxBuffer, frames);

    if (n < 0) {
        // 长度字段非法 = 字节流已经错位（多半是服务器/客户端版本不匹配）。
        // 与其继续解析出乱七八糟的方向盘角度，不如断开，让上层重连。
        qWarning() << "帧同步失败，断开连接";
        socket->abort();
        return;
    }

    // 只把【最后一帧】喂给界面：仪表盘显示的是"当前状态"，
    // 中间那些帧如果一帧一帧刷，只会让界面白闪几次，没有意义。
    // （注意这跟 GameServer 不一样 —— 那边每一帧都要落库，一帧都不能丢。）
    if (!frames.isEmpty())
        refresh(frames.last());
}

void DashWindow::refresh(const CarFrame& f)
{
    // ---- 数字 + 表盘 + 挡位牌 + 方向盘 ----
    ui->speedLabel->setText(QString("%1 km/h").arg(f.speed, 0, 'f', 1));
    ui->speedDial->setSpeed(f.speed);
    ui->gearPlate->setActive(f.gear);

    ui->steerWheel->setAngle(f.wheel);
    ui->wheelLabel->setText(QString("方向盘 %1°").arg(f.wheel));

    // ---- 车身图：把协议帧映射成 CarLights，再喂给 CarTopWidget ----
    // 这段跟 DVRTestTool::sendFrame() 里那一块是一模一样的映射，
    // 因为两边用的是同一个控件 —— 状态包的拼法当然也得一致。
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
    // 倒车灯是派生量：挂 R 档就亮，协议里不存第二份
    disp.reverse = (f.gear == 6);

    // 数据源（DVRTestTool）那边发出来之前就已经 normalizeCarLights 过了，
    // 这里再跑一遍是 defense in depth —— 万一以后接一个老版本/没归一化的源，
    // 显示端也不会画出"远光亮近光灭"这种车上不存在的组合。
    normalizeCarLights(disp);

    ui->carTop->setState(disp);

    // 顶栏状态灯跟着同一份 disp 走 —— 车身图和指示灯说的是同一件事，
    // 两处各算一遍迟早会不一致。
    refreshLamps(f, disp);
}
