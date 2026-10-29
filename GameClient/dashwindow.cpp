#include "dashwindow.h"
#include "ui_dashwindow.h"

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
    QByteArray buf = socket->readAll();
    CarFrame f;
    if(deserializeFrame(buf, f)) refresh(f);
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
