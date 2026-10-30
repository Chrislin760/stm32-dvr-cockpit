// 渲染 GameClient 登录窗的预览（套主题后），grab 成 PNG。
#include <QApplication>
#include <QFile>
#include <QWidget>

#include "ui_loginwidget.h"

int main(int argc, char **argv)
{
    QApplication app(argc, argv);

    QWidget host;
    Ui::LoginWidget ui;
    ui.setupUi(&host);

    QFile qss(QStringLiteral(":/theme.qss"));
    if (qss.open(QIODevice::ReadOnly))
        host.setStyleSheet(QString::fromUtf8(qss.readAll()));

    host.resize(340, 200);
    host.show();
    app.processEvents();
    host.grab().save(QStringLiteral("loginprev.png"));
    return 0;
}
