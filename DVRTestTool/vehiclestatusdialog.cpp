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
#include <QStringList>
#include <QStyle>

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

    // 刹车灯 / 倒车灯不在这里读：一个是踩踏板踩出来的，一个是挂 R 档挂出来的，
    // 面板上都没有对应开关。但它们会影响车身图的绘制，所以填最近一次的生效值，
    // 免得用户点复选框时看到刹车灯/倒车灯闪一下。
    s.brake   = m_liveBrake;
    s.reverse = m_liveReverse;

    return s;
}

void VehicleStatusDialog::setUiFromState(const CarLights &s)
{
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
        if (pr.first->isChecked() == pr.second)
            continue;      // 值没变就别动它，省一次信号 + 重绘

        // 挡住 toggled：否则 setChecked 会再触发 onUiToggled，
        // 而 onUiToggled 又要调 setUiFromState —— 转成无限递归。
        const QSignalBlocker block(pr.first);
        pr.first->setChecked(pr.second);
    }
}

void VehicleStatusDialog::applyState(const CarLights &s, bool fault, bool fromBoard,
                                     double speedKmh)
{
    // 接管状态切换的那一帧，把转向输入整体开/关一次。
    // 不要每帧都调：applyState 是 10Hz，onOneSideChanged 里还会重画。
    const bool changed = (fromBoard != m_fromBoard);
    m_fromBoard = fromBoard;
    if (changed)
        setTurnInputsEnabled(!fromBoard);

    // 记住这两个"没有复选框"的状态，供 onUiToggled() 重画时用
    m_liveBrake   = s.brake;
    m_liveReverse = s.reverse;

    if (fromBoard)
    {
        // 板子在线时灯是板子说了算。把复选框刷成板子的值 ——
        // 注意传进来的 s 已经过 normalizeCarLights()，所以刷出来的是
        // "真车实际亮成什么样"，例如板子开了远光，近光复选框也会跟着勾上。
        setUiFromState(s);
    }

    ui->carTop->setState(s);
    ui->brakeStateLabel->setText(s.brake ? QStringLiteral("刹车灯 · 亮")
                                         : QStringLiteral("刹车灯 · 关"));
    ui->faultBadge->setVisible(fault);

    // ---- 行报警（车门未关 / 未系安全带）----
    // 只在文字真的变了的时候刷：applyState 是 10Hz，每帧都 setStyleSheet
    // 会让 Qt 触发一次完整样式重算 + 重绘，白烧 CPU。
    const QString warn = buildWarning(s, speedKmh);
    if (warn != m_lastWarn)
    {
        m_lastWarn = warn;
        ui->warnLabel->setText(warn);

        // 有报警时换成红底样式。用动态属性 + 重新 polish，而不是直接
        // setStyleSheet：QSS 里能写出 :hover/继承那一套，也不会把
        // theme.qss 里对 #warnLabel 的基础定义冲掉。
        ui->warnLabel->setProperty("alarm", !warn.isEmpty());
        style()->unpolish(ui->warnLabel);
        style()->polish(ui->warnLabel);
    }
}

QString VehicleStatusDialog::buildWarning(const CarLights &s, double speedKmh) const
{
    // 两个阈值都是真车上的实际门槛，不是随手写的：
    //   5 km/h  —— 低于这个速度算"停车/挪车"，开门上下人完全正常
    //   20 km/h —— GB 要求 20km/h 起未系安全带必须报警
    static const double kDoorSpeed = 5.0;
    static const double kBeltSpeed = 20.0;

    QStringList msgs;

    if (speedKmh > kDoorSpeed && s.anyDoor())
    {
        QStringList which;
        if (s.doorFL) which << QStringLiteral("左前门");
        if (s.doorFR) which << QStringLiteral("右前门");
        if (s.doorRL) which << QStringLiteral("左后门");
        if (s.doorRR) which << QStringLiteral("右后门");
        msgs << QStringLiteral("⚠ 行驶中车门未关：%1").arg(which.join(QStringLiteral("、")));
    }

    if (speedKmh > kBeltSpeed)
    {
        QStringList which;
        if (!s.beltFL) which << QStringLiteral("驾驶座");
        if (!s.beltFR) which << QStringLiteral("副驾");
        if (!s.beltRL) which << QStringLiteral("左后");
        if (!s.beltRR) which << QStringLiteral("右后");
        if (!which.isEmpty())
            msgs << QStringLiteral("⚠ 未系安全带：%1").arg(which.join(QStringLiteral("、")));
    }

    return msgs.join(QStringLiteral("\n"));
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

    // 开雾灯的瞬间自动补上前示廓灯。
    //
    // 为什么要"帮用户补"而不是"直接拒绝"：
    //   真车上雾灯开关的电源是并到示廓灯回路上的，示廓灯不亮雾灯根本不通电。
    //   在这里如果只是把雾灯打回去，用户看到的就是"点了没反应"，像 bug；
    //   自动把示廓灯点亮，用户能直接看到"雾灯必然伴随示廓灯"这条法规关系。
    //
    // 反过来的方向（撤掉示廓灯 → 雾灯跟着灭）不用写：
    //   normalizeCarLights() 里第 ③ 条会自动把雾灯关掉，再写回复选框。
    if (sender() == ui->fogCheck && ui->fogCheck->isChecked()
        && !ui->frontPosCheck->isChecked()
        && !ui->rearPosCheck->isChecked()
        && !ui->lowBeamCheck->isChecked())
    {
        const QSignalBlocker block(ui->frontPosCheck);
        ui->frontPosCheck->setChecked(true);
    }

    // 界面这层也走同一份规则（common/cockpit/cartopwidget.h），
    // 不是另写一套 if —— 规则只留一份，改的时候不会漏。
    CarLights s = readUi();
    normalizeCarLights(s);

    // 归一化的结果写回复选框，否则会出现
    // "远光勾着、近光没勾，但近光却亮着"这种自相矛盾的界面。
    setUiFromState(s);
    ui->carTop->setState(s);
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

// ------------------------------------------------------------------
//  键盘驾驶：拉 / 松手刹
//
//  手刹的状态只有一份 —— 就是 handbrakeCheck 的勾选态。
//  主窗口 readState() 里通过 readUi() 读它，所以这里改完，
//  下一帧（100ms 内）车辆动力学就会跟着变。
//
//  用 QSignalBlocker 挡住 toggled 再手动调 onUiToggled()：
//  如果让 toggled 自己去触发，setChecked 的那一刻就会跑一遍重画，
//  而此时归一化还没做完，画出来的是中间态。手动调一次更干净。
// ------------------------------------------------------------------
void VehicleStatusDialog::setHandbrake(bool on)
{
    if (ui->handbrakeCheck->isChecked() == on)
        return;                        // 状态没变就别白跑一趟

    {
        QSignalBlocker block(ui->handbrakeCheck);
        ui->handbrakeCheck->setChecked(on);
    }
    onUiToggled();
}
