#ifndef THEMEHELPER_H
#define THEMEHELPER_H

#include <QFile>
#include <QString>
#include <QWidget>

/**
 * 把 common/resources.qrc 里的暗黑主题套到任意一个窗口上。
 *
 * 之前这个函数是 DVRTestTool/widget.cpp 里的 static，只能主窗口用。
 * 现在多了 VehicleStatusDialog 这个独立子窗口，两处都要用，
 * 所以提成 header-only 的 inline 函数（不用改 .pro 加 .cpp）。
 *
 * 注意：QSS 是【逐窗口】生效的 —— setStyleSheet 只影响该 widget 及其子孙。
 * 子窗口不会自动继承主窗口的样式表，必须自己再套一次，否则弹出来就是白底。
 */
inline void applyTheme(QWidget *w)
{
    if (!w)
        return;
    QFile f(QStringLiteral(":/theme.qss"));
    if (f.open(QIODevice::ReadOnly))
        w->setStyleSheet(QString::fromUtf8(f.readAll()));
}

#endif // THEMEHELPER_H
