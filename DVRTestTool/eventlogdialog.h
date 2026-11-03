#ifndef EVENTLOGDIALOG_H
#define EVENTLOGDIALOG_H

#include <QDialog>
#include "eventlog.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class EventLogDialog;
}
QT_END_NAMESPACE

/**
 * 行车日志窗口（第 6 课 SQLite + 第 3 课 ItemView / QFile）
 *
 * 和车身面板、车载音乐一个模式：非模态独立窗口，主窗口点按钮打开，
 * 可以一边开车一边看日志刷新。
 *
 * 三件事：
 *   ① 把 drive_event 表读出来铺到 QTableWidget 里
 *      —— 这是第 3 课 ItemView 那一节的正经用法（虽然 QTableWidget 是
 *         "简化版"，但业务表就这么点数据，没必要上 QSqlTableModel）；
 *   ② 按类型 / 时间范围筛，筛选条件变成 SQL 的 WHERE 参数；
 *   ③ 导出 CSV —— 第 3 课 QFile + QFileDialog 的组合拳。
 *
 * 注意它不是 EventLog 的拥有者：数据库连接和写入都在主窗口那边，
 * 这个窗口只负责"读 + 展示 + 导出"，避免两处同时持有连接。
 */
class EventLogDialog : public QDialog
{
    Q_OBJECT

public:
    explicit EventLogDialog(EventLog *log, QWidget *parent = nullptr);
    ~EventLogDialog() override;

    /// 重新查库并刷表格（打开窗口时、以及切筛选条件时调用）
    void reload();

private slots:
    void on_btn_refresh_clicked();
    void on_btn_export_clicked();
    void on_btn_clear_clicked();
    void onFilterChanged();

private:
    /// 当前筛选条件翻译成 [from, to) 时间区间；无效 = 不限
    void currentRange(QDateTime &from, QDateTime &to) const;

    /// 把一行事件塞进表格第 row 行
    void fillRow(int row, const EventLog::Event &e);

    Ui::EventLogDialog *ui;
    EventLog *m_log;                 // 不拥有
    QVector<EventLog::Event> m_rows; // 当前显示的这一批，导出 CSV 要用
};

#endif // EVENTLOGDIALOG_H
