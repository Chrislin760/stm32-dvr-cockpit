#ifndef SESSIONWINDOW_H
#define SESSIONWINDOW_H

#include <QWidget>
#include <QTcpSocket>
#include <QSqlDatabase>
#include "protocol.h"

namespace Ui {
class SessionWindow;
}

class SessionWindow : public QWidget
{
    Q_OBJECT

public:
    explicit SessionWindow(QTcpSocket* sock, QWidget *parent = nullptr);
    ~SessionWindow();

    // 追加一行实时数据；time 为本帧时间戳
    void appendRow(const CarFrame& f, const QString& time);

    // 从数据库读取历史记录，按时间顺序全部填进表格
    void loadHistory(QSqlDatabase& db);

private:
    Ui::SessionWindow *ui;
    QTcpSocket* m_sock;
};

#endif // SESSIONWINDOW_H
