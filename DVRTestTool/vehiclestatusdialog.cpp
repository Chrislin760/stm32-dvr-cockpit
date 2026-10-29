#include "vehiclestatusdialog.h"
#include "ui_vehiclestatusdialog.h"

#include "themehelper.h"

#include <QCheckBox>
#include <QIcon>
#include <QList>
#include <QPair>
#include <QPushButton>
#include <QRadioButton>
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
    setModal(false);

    // 车身灯初始全灭（CarTopWidget 构造函数里已经把图里烘着的灯抠掉了）
    ui->carTop->setState(CarLights());
    ui->brakeStateLabel->setText(QStringLiteral("刹车灯 · 关"));
    ui->faultBadge->hide();

    // 左/右 单选默认选"左"，并且先不激活（只开一侧没勾时它俩不生效）
    ui->sideLeftRadio->setChecked(true);
    ui->sideLeftRadio->setEnabled(false);
    ui->sideRightRadio->setEnabled(false);

    // 所有开关统一接到 onUiToggled：任一变了就把车身重画一遍
    for (QCheckBox *c : findChildren<QCheckBox *>())
        connect(c, &QCheckBox::toggled, this, &VehicleStatusDialog::onUiToggled);

    connect(ui->oneSideCheck,  &QCheckBox::toggled,     this, &VehicleStatusDialog::onOneSideChanged);
    connect(ui->sideLeftRadio, &QRadioButton::toggled,  this, &VehicleStatusDialog::onOneSideChanged);

    connect(ui->btn_fault, &QPushButton::clicked,
            this, &VehicleStatusDialog::faultRequested);
}

VehicleStatusDialog::~VehicleStatusDialog()
{
    delete ui;
}

CarLights VehicleStatusDialog::readUi() const
{
    CarLights s;
    s.leftTurn  = ui->leftTurnCheck->isChecked();
    s.rightTurn = ui->rightTurnCheck->isChecked();
    s.hazard    = ui->hazardCheck->isChecked();
    s.lowBeam   = ui->lowBeamCheck->isChecked();
    s.highBeam  = ui->highBeamCheck->isChecked();
    s.drl       = ui->drlCheck->isChecked();
    s.frontPos  = ui->frontPosCheck->isChecked();
    s.rearPos   = ui->rearPosCheck->isChecked();
    s.fog       = ui->fogCheck->isChecked();
    s.handbrake = ui->handbrakeCheck->isChecked();

    s.doorFL = ui->doorFLCheck->isChecked();
    s.doorFR = ui->doorFRCheck->isChecked();
    s.doorRL = ui->doorRLCheck->isChecked();
    s.doorRR = ui->doorRRCheck->isChecked();

    s.beltFL = ui->beltFLCheck->isChecked();
    s.beltFR = ui->beltFRCheck->isChecked();
    s.beltRL = ui->beltRLCheck->isChecked();
    s.beltRR = ui->beltRRCheck->isChecked();

    // 刹车灯不在这里：那是踏板踩出来的，由 CarFrame.brake 决定，主窗口填
    return s;
}

void VehicleStatusDialog::applyState(const CarLights &s, bool fault, bool fromBoard)
{
    // 接管状态切换的那一帧，把转向输入整体开/关一次。
    // 不要每帧都调：applyState 是 10Hz，onOneSideChanged 里还会重画。
    const bool changed = (fromBoard != m_fromBoard);
    m_fromBoard = fromBoard;
    if (changed)
        setTurnInputsEnabled(!fromBoard);

    if (fromBoard)
    {
        // 板子在线时灯是板子说了算。把复选框刷成板子的值，
        // 用 QSignalBlocker 挡住 toggled，否则会触发 onUiToggled 把刚画好的图盖掉。
        const QList<QPair<QCheckBox *, bool>> pairs = {
            {ui->leftTurnCheck,  s.leftTurn }, {ui->rightTurnCheck, s.rightTurn },
            {ui->hazardCheck,    s.hazard   }, {ui->lowBeamCheck,   s.lowBeam  },
            {ui->highBeamCheck,  s.highBeam }, {ui->drlCheck,       s.drl      },
            {ui->frontPosCheck,  s.frontPos }, {ui->rearPosCheck,   s.rearPos  },
            {ui->fogCheck,       s.fog      }, {ui->handbrakeCheck, s.handbrake},
            {ui->doorFLCheck,    s.doorFL   }, {ui->doorFRCheck,    s.doorFR   },
            {ui->doorRLCheck,    s.doorRL   }, {ui->doorRRCheck,    s.doorRR   },
            {ui->beltFLCheck,    s.beltFL   }, {ui->beltFRCheck,    s.beltFR   },
            {ui->beltRLCheck,    s.beltRL   }, {ui->beltRRCheck,    s.beltRR   },
        };
        for (const auto &pr : pairs)
        {
            const QSignalBlocker block(pr.first);
            pr.first->setChecked(pr.second);
        }
    }

    ui->carTop->setState(s);
    ui->brakeStateLabel->setText(s.brake ? QStringLiteral("刹车灯 · 亮")
                                         : QStringLiteral("刹车灯 · 关"));
    ui->faultBadge->setVisible(fault);
}

void VehicleStatusDialog::setTurnInputsEnabled(bool on)
{
    // 这一组全归板子：左/右转向复选框、"只开一侧"开关、左右单选
    ui->oneSideCheck->setEnabled(on);

    if (on)
    {
        // 交还给面板时，不能一律 setEnabled(true)：
        // 两个复选框和两个单选按钮的可用性还受"只开一侧"的勾选状态管辖，
        // 交给 onOneSideChanged() 按当前勾选情况重新分配。
        onOneSideChanged();
    }
    else
    {
        ui->leftTurnCheck->setEnabled(false);
        ui->rightTurnCheck->setEnabled(false);
        ui->sideLeftRadio->setEnabled(false);
        ui->sideRightRadio->setEnabled(false);
    }
}

void VehicleStatusDialog::onUiToggled()
{
    // 板子在线时不要抢着画：100ms 后 applyState() 会用板子的值覆盖回来，
    // 现在画一遍只会闪一下。
    if (m_fromBoard)
        return;

    ui->carTop->setState(readUi());
}

void VehicleStatusDialog::onOneSideChanged()
{
    const bool one = ui->oneSideCheck->isChecked();

    // "只开一侧"是给演示用的省事开关：勾上之后，转向灯由左/右单选决定，
    // 两个转向复选框被接管（禁掉），这样界面上看到的和实际发出去的永远一致。
    ui->sideLeftRadio->setEnabled(one);
    ui->sideRightRadio->setEnabled(one);
    ui->leftTurnCheck->setEnabled(!one);
    ui->rightTurnCheck->setEnabled(!one);

    if (one)
    {
        const bool left = ui->sideLeftRadio->isChecked();
        const QSignalBlocker b1(ui->leftTurnCheck);
        const QSignalBlocker b2(ui->rightTurnCheck);
        ui->leftTurnCheck->setChecked(left);
        ui->rightTurnCheck->setChecked(!left);
    }

    onUiToggled();      // 状态可能变了，重画
}
