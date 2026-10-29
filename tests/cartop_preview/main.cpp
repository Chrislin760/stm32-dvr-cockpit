// 车身灯位预览工具（临时验证用，不进主工程）
//
// 目的：CarTopWidget 的灯位是归一化坐标，改一个数字肉眼很难判断对不对。
// 这里把几种典型状态并排画出来，一次性 grab() 成 PNG 看。
#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QGridLayout>
#include <QLabel>
#include <QStringList>
#include <QVBoxLayout>
#include <QWidget>

#include "cartopwidget.h"
#include "speeddialwidget.h"

// ---- normalizeCarLights 自检 ----
// 规则都是"输入一组开关 → 输出一组开关"，所以直接对拍即可。
static int g_fail = 0;
static QStringList g_log;

static void check(const char *name, CarLights in, bool expectOk,
                  const CarLights &expect)
{
    normalizeCarLights(in);
    const bool ok = (in.highBeam  == expect.highBeam  &&
                     in.lowBeam   == expect.lowBeam   &&
                     in.leftTurn  == expect.leftTurn  &&
                     in.rightTurn == expect.rightTurn &&
                     in.hazard    == expect.hazard    &&
                     in.fog       == expect.fog       &&
                     in.brake     == expect.brake     &&
                     in.handbrake == expect.handbrake);
    if (!ok || expectOk != ok)
        ++g_fail;

    // GUI 子系统下 stdout 会被丢掉，所以结果写文件
    g_log << QString("%1 %2  (out: HB=%3 LB=%4 LT=%5 RT=%6 HZ=%7 FOG=%8 BRK=%9)")
                 .arg(ok ? "PASS" : "FAIL", QString::fromUtf8(name))
                 .arg(in.highBeam).arg(in.lowBeam)
                 .arg(in.leftTurn).arg(in.rightTurn)
                 .arg(in.hazard).arg(in.fog).arg(in.brake);
}

static void selfTest()
{
    // ① 远光带近光
    { CarLights a; a.highBeam = true;  CarLights e; e.highBeam = true; e.lowBeam = true;
      check("远光 → 近光同时亮", a, true, e); }

    // ② 双闪优先，转向被清
    { CarLights a; a.hazard = true; a.leftTurn = true; a.rightTurn = true;
      CarLights e; e.hazard = true;
      check("双闪 → 左/右转向失效", a, true, e); }

    // ③ 雾灯无前置 → 灭
    { CarLights a; a.fog = true;  CarLights e;
      check("雾灯单独开 → 不亮", a, true, e); }
    { CarLights a; a.fog = true; a.frontPos = true;  CarLights e; e.fog = true; e.frontPos = true;
      check("雾灯 + 前示廓 → 亮", a, true, e); }
    // 远光带亮近光之后，雾灯的前置条件也应满足（验证 ①②③ 的先后顺序）
    { CarLights a; a.fog = true; a.highBeam = true;
      CarLights e; e.fog = true; e.highBeam = true; e.lowBeam = true;
      check("雾灯 + 远光（靠远光带出的近光满足前置）", a, true, e); }

    // ⑥ 手刹带刹车灯
    { CarLights a; a.handbrake = true;  CarLights e; e.handbrake = true; e.brake = true;
      check("手刹 → 刹车灯亮", a, true, e); }

    // 组合：故障注入的典型状态（双闪 + 刹车到底 + 之前拨着左转）
    { CarLights a; a.hazard = true; a.leftTurn = true; a.brake = true;
      CarLights e; e.hazard = true; e.brake = true;
      check("故障注入 → 双闪接管转向", a, true, e); }

    qInfo().noquote() << (g_fail == 0 ? "== 全部通过 ==" : "== 有失败 ==");
}

static void dumpLog()
{
    g_log << (g_fail == 0 ? "== 全部通过 ==" : QString("== 有 %1 项失败 ==").arg(g_fail));
    QFile f(QStringLiteral("selftest.txt"));
    if (f.open(QIODevice::WriteOnly | QIODevice::Text))
        f.write(g_log.join('\n').toUtf8());
}

static QWidget *cell(const QString &title, const CarLights &s)
{
    auto *box = new QWidget;
    auto *v = new QVBoxLayout(box);
    v->setContentsMargins(4, 4, 4, 4);
    v->setSpacing(2);

    auto *car = new CarTopWidget;
    car->setMinimumSize(420, 620);
    car->setState(s);
    v->addWidget(car, 1);

    auto *lb = new QLabel(title);
    lb->setAlignment(Qt::AlignCenter);
    lb->setStyleSheet("color:#D8DCE2;font-size:12px;");
    v->addWidget(lb);
    return box;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    selfTest();
    dumpLog();

    auto *root = new QWidget;
    root->setStyleSheet("background:#131417;");
    auto *g = new QGridLayout(root);
    g->setSpacing(6);

    CarLights a;                                    // 全灭
    CarLights b; b.highBeam = true; b.lowBeam = true;   // 远光（带近光）
    CarLights c; c.hazard = true;                       // 双闪
    CarLights d; d.reverse = true;                      // R 档倒车灯
    CarLights e; e.doorFL = true; e.doorFR = true; e.handbrake = true; e.brake = true;
    CarLights f; f.frontPos = true; f.fog = true;       // 雾灯 + 前示廓

    g->addWidget(cell("空 | 全灭", a),            0, 0);
    g->addWidget(cell("R 档 | 倒车灯", d),        0, 1);
    g->addWidget(cell("开门+手刹（顶灯/刹车灯）", e), 1, 0);
    g->addWidget(cell("远光+近光+雾灯", b),        1, 1);

    root->resize(940, 1440);
    root->show();
    app.processEvents();
    root->grab().save(QStringLiteral("cartop_preview.png"));

    // ---- 速度表：确认去掉中央读数之后的样子 ----
    auto *dialRoot = new QWidget;
    dialRoot->setStyleSheet("background:#131417;");
    auto *dg = new QGridLayout(dialRoot);
    dg->setSpacing(6);
    int col = 0;
    for (double v : {0.0, 60.0, 142.0, 240.0})
    {
        auto *box = new QWidget;
        auto *v2 = new QVBoxLayout(box);
        auto *d = new SpeedDialWidget;
        d->setMinimumSize(300, 300);
        d->setSpeed(v);
        v2->addWidget(d, 1);
        auto *lb = new QLabel(QString::number(v, 'f', 1) + " km/h");
        lb->setAlignment(Qt::AlignCenter);
        lb->setStyleSheet("color:#E5352B;font-size:13px;font-weight:600;");
        v2->addWidget(lb);
        dg->addWidget(box, 0, col++);
    }
    dialRoot->resize(1320, 360);
    dialRoot->show();
    app.processEvents();
    dialRoot->grab().save(QStringLiteral("dial_preview.png"));

    return 0;
}
