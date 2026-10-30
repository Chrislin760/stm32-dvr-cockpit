#include "dashwindow.h"
#include "ui_dashwindow.h"

#include "themehelper.h"

#include <QDebug>
#include <QIcon>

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

    connect(socket, &QTcpSocket::readyRead, this, &DashWindow::readyReadSlot);
}

DashWindow::~DashWindow()
{
    delete ui;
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
}
