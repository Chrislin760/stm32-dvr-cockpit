#include "vehiclestatusdialog.h"
#include "ui_vehiclestatusdialog.h"

#include "themehelper.h"

#include <QIcon>
#include <QSignalBlocker>

VehicleStatusDialog::VehicleStatusDialog(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::VehicleStatusDialog)
{
    ui->setupUi(this);

    // 子窗口不会自动继承主窗口的 QSS，必须自己再套一次，
    // 否则弹出来是系统白底，跟暗黑座舱完全不搭。
    applyTheme(this);

    setWindowTitle(QStringLiteral("车身状态监控"));
    setWindowIcon(QIcon(QStringLiteral(":/images/app_icon.jpg")));

    // 非模态：show() 显示，父窗口照常能点。
    // 顺带把「关掉 = 丢状态」的担心挡掉 —— 关掉只是 hide，对象和复选框状态都还在。
    setModal(false);

    // 车身灯初始全灭（CarTopWidget 构造函数里已经把图里烘着的灯抠掉了）
    ui->carTop->setLights(false, false, false, false, false);
    ui->brakeStateLabel->setText(QStringLiteral("刹车灯 · 关"));

    // 复选框一动就把车身刷新一遍：用户不松手也能立刻看到反馈，
    // 不用等主窗口 100ms 那一帧。
    auto refresh = [this] {
        ui->carTop->setLights(ui->leftTurnCheck->isChecked(),
                              ui->rightTurnCheck->isChecked(),
                              ui->lowBeamCheck->isChecked(),
                              ui->highBeamCheck->isChecked(),
                              m_brake);
    };
    connect(ui->leftTurnCheck,  &QCheckBox::toggled, this, refresh);
    connect(ui->rightTurnCheck, &QCheckBox::toggled, this, refresh);
    connect(ui->lowBeamCheck,   &QCheckBox::toggled, this, refresh);
    connect(ui->highBeamCheck,  &QCheckBox::toggled, this, refresh);
}

VehicleStatusDialog::~VehicleStatusDialog()
{
    delete ui;
}

bool VehicleStatusDialog::leftTurn()  const { return ui->leftTurnCheck->isChecked(); }
bool VehicleStatusDialog::rightTurn() const { return ui->rightTurnCheck->isChecked(); }
bool VehicleStatusDialog::lowBeam()   const { return ui->lowBeamCheck->isChecked(); }
bool VehicleStatusDialog::highBeam()  const { return ui->highBeamCheck->isChecked(); }

void VehicleStatusDialog::applyLightState(bool lt, bool rt, bool low, bool high,
                                          bool brake, bool fromBoard)
{
    m_brake = brake;

    if (fromBoard)
    {
        // 板子在线时灯是板子说了算。把复选框刷成板子的值，
        // 用 QSignalBlocker 挡住 toggled，否则会触发 refresh 覆盖掉下面要画的图。
        QSignalBlocker b1(ui->leftTurnCheck);
        QSignalBlocker b2(ui->rightTurnCheck);
        QSignalBlocker b3(ui->lowBeamCheck);
        QSignalBlocker b4(ui->highBeamCheck);
        ui->leftTurnCheck->setChecked(lt);
        ui->rightTurnCheck->setChecked(rt);
        ui->lowBeamCheck->setChecked(low);
        ui->highBeamCheck->setChecked(high);
    }

    ui->carTop->setLights(lt, rt, low, high, brake);
    ui->brakeStateLabel->setText(brake ? QStringLiteral("刹车灯 · 亮")
                                       : QStringLiteral("刹车灯 · 关"));
}
