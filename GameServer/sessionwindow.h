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

private slots:
    /**
     * 4-C：把数据库里的【全量记录】导成 CSV。
     *
     * 为什么不导表格里显示的那 12 列：
     *   表格是"实时监视"用的精简视图（28 列横着摆根本看不清）。
     *   数据库里实际存了 26 个状态字段，导出时全部给出去才算完整的行车数据。
     *
     * Excel 兼容性三件事（缺一个就乱码或串行）：
     *   ① 文件开头写 UTF-8 BOM（EF BB BF），Excel 才认这是 UTF-8；
     *   ② 换行用 CRLF，Excel 对纯 LF 也能读，但 CRLF 更保险；
     *   ③ 字段里有逗号/双引号/换行时要整体加双引号并把内部引号翻倍，
     *      否则字段会被逗号劈开、整行错位。
     */
    void exportCsv();

private:
    void updateCountLabel();     // 刷新"共 N 条记录"

    Ui::SessionWindow *ui;
    QTcpSocket* m_sock;
    QSqlDatabase m_db;           // 数据库句柄的副本（Qt 里 QSqlDatabase 是值语义，
                                 // 拷贝仍指向同一个连接，不会新开一个）
};

#endif // SESSIONWINDOW_H
