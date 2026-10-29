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

    // 接收缓冲区：TCP 是字节流，一次 readyRead 可能只有半帧，也可能好几帧粘一起。
    // 所以不能"读一次当一帧"，必须攒到缓冲区里再按长度前缀切（见 protocol.h 的 takeFrames）。
    QByteArray m_rxBuffer;

    void refresh(const CarFrame& f);
};

#endif // DASHWINDOW_H
