#ifndef DASHWINDOW_H
#define DASHWINDOW_H

#include <QWidget>
#include <QTcpSocket>
#include "protocol.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class DashWindow;
}
QT_END_NAMESPACE

class DashWindow : public QWidget
{
    Q_OBJECT

public:
    explicit DashWindow(QTcpSocket* sock, QWidget *parent = nullptr);
    ~DashWindow();

private slots:
    void readyReadSlot();

private:
    Ui::DashWindow *ui;
    QTcpSocket* socket;
    void refresh(const CarFrame& f);
};

#endif // DASHWINDOW_H
