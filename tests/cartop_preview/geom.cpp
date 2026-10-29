// 只为了量几何：用 uic 生成的 ui_widget.h 把界面搭起来，
// 然后打印"踏板图 / 滑块 / 说明文字"三者的水平中心，看有没有对齐。
// 不链接 widget.cpp，所以不含任何业务逻辑 —— 量到的就是真实布局结果。
#include <QApplication>
#include <QDebug>
#include <QFile>
#include <QLabel>
#include <QSlider>
#include <QTextStream>
#include <QWidget>

#include "ui_widget.h"

static void report(QTextStream &ts, const char *tag, QWidget *host,
                   QLabel *pad, QSlider *sl, QLabel *cap)
{
    ts << tag << ":\n";
    ts << "  列宽       " << pad->width() << "\n";
    ts << "  踏板中心   " << pad->x() + pad->width() / 2.0 << "\n";
    ts << "  滑块 x/宽  " << sl->x() << " / " << sl->width() << "\n";
    ts << "  滑块中心   " << sl->x() + sl->width() / 2.0 << "\n";
    ts << "  文字中心   " << cap->x() + cap->width() / 2.0 << "\n";
    ts << "  >> 滑块-踏板 偏差 = "
       << (sl->x() + sl->width() / 2.0) - (pad->x() + pad->width() / 2.0) << "\n";
    Q_UNUSED(host);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    QWidget host;
    Ui::Widget ui;
    ui.setupUi(&host);

    host.resize(1240, 832);      // 和 widget.ui 里设计尺寸一致
    host.show();
    app.processEvents();

    QFile f(QStringLiteral("geometry.txt"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return 3;
    QTextStream ts(&f);

    report(ts, "离合", &host, ui.pedalClutch, ui.clutchSlider, ui.capClutch);
    report(ts, "刹车", &host, ui.pedalBrake,  ui.brakeSlider,  ui.capBrake);
    report(ts, "油门", &host, ui.pedalAcc,    ui.accSlider,    ui.capAcc);
    ts.flush();
    return 0;
}
