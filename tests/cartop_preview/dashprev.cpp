// 渲染 GameClient 仪表盘的预览：用一帧假数据喂进去，grab 成 PNG。
// 不连服务器，单纯验证换肤后的布局和控件呈现。
#include <QApplication>
#include <QFile>
#include <QWidget>

#include "cartopwidget.h"
#include "protocol.h"
#include "ui_dashwindow.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    QWidget host;
    Ui::DashWindow ui;
    ui.setupUi(&host);

    // 套主题（跟 DashWindow 构造里一样）
    QFile qss(QStringLiteral(":/theme.qss"));
    if (qss.open(QIODevice::ReadOnly))
        host.setStyleSheet(QString::fromUtf8(qss.readAll()));

    // 只读：方向盘/挡位牌禁用鼠标，跟 DashWindow 构造里一致
    ui.steerWheel->setEnabled(false);
    ui.gearPlate->setEnabled(false);

    // 喂一帧假数据：5 档 142.3 km/h，方向盘 35°，远光+近光，前门开，驾驶座系了
    CarFrame f;
    f.speed = 142.3f;
    f.gear  = 5;
    f.wheel = 35;
    f.highBeam  = true;
    f.lowBeam   = true;
    f.frontPos  = true;
    f.rearPos   = true;
    f.doorFL    = true;
    f.beltFL    = true;
    f.beltFR    = true;

    ui.speedLabel->setText(QString("%1 km/h").arg(f.speed, 0, 'f', 1));
    ui.speedDial->setSpeed(f.speed);
    ui.gearPlate->setActive(f.gear);
    ui.steerWheel->setAngle(f.wheel);
    ui.wheelLabel->setText(QString("方向盘 %1°").arg(f.wheel));

    CarLights disp;
    disp.leftTurn = f.leftTurn;  disp.rightTurn = f.rightTurn;
    disp.hazard = f.hazard;      disp.lowBeam = f.lowBeam;
    disp.highBeam = f.highBeam;  disp.drl = f.drl;
    disp.frontPos = f.frontPos;  disp.rearPos = f.rearPos;
    disp.fog = f.fogLight;       disp.handbrake = f.handbrake;
    disp.brake = f.brakeLight;
    disp.doorFL = f.doorFL;  disp.doorFR = f.doorFR;
    disp.doorRL = f.doorRL;  disp.doorRR = f.doorRR;
    disp.beltFL = f.beltFL;  disp.beltFR = f.beltFR;
    disp.beltRL = f.beltRL;  disp.beltRR = f.beltRR;
    disp.reverse = (f.gear == 6);
    normalizeCarLights(disp);
    ui.carTop->setState(disp);

    host.resize(920, 560);
    host.show();
    app.processEvents();
    host.grab().save(QStringLiteral("dashprev.png"));
    return 0;
}
