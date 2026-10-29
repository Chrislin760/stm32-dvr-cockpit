#include "dashwindow.h"
#include "ui_dashwindow.h"
#include <QDebug>

DashWindow::DashWindow(QTcpSocket* sock, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::DashWindow)
    , socket(sock)
{
    ui->setupUi(this);
    setWindowTitle("行车记录仪仪表盘");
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
    ui->speedLabel->setText(QString::number(f.speed, 'f', 1));
    ui->wheelLabel->setText(QString("方向盘角度: %1°").arg(f.wheel));

    ui->accSlider->setValue(f.acc);
    ui->brakeSlider->setValue(f.brake);
    ui->clutchSlider->setValue(f.clutch);

    ui->gear1->setChecked(f.gear==1);
    ui->gear2->setChecked(f.gear==2);
    ui->gear3->setChecked(f.gear==3);
    ui->gear4->setChecked(f.gear==4);
    ui->gear5->setChecked(f.gear==5);
    ui->gearR->setChecked(f.gear==6);

    ui->leftTurnCheck->setChecked(f.leftTurn);
    ui->rightTurnCheck->setChecked(f.rightTurn);
    ui->brakeLightCheck->setChecked(f.brakeLight);
    ui->lowBeamCheck->setChecked(f.lowBeam);
    ui->highBeamCheck->setChecked(f.highBeam);
}
