#ifndef SESSIONWINDOW_H
#define SESSIONWINDOW_H

#include <QWidget>
#include <QTcpSocket>
#include <QSqlDatabase>
#include "protocol.h"

class QLabel;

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

    /**
     * 4-C+：告诉窗口"本次连接已经跳过多少帧重复数据"。
     *
     * 为什么这个数字要给用户看：
     *   改成变化触发存储之后，界面上不再每 100ms 冒一行，
     *   用户第一反应是"程序卡死了"。把跳过的帧数打在标签上，
     *   数字一直在涨 = 程序活得好好的，只是数据是重复的不用存。
     *   这既是状态指示，也是这个优化的"可视化证据"。
     */
    void setSkippedCount(quint64 skipped);

    /**
     * 顶部两个连接状态灯：座舱（发数据的 DVRTestTool）与仪表盘（收数据的 GameClient）。
     *
     * 为什么要在这张窗口里显示：这张窗口是"某一路车辆数据"的窗口，它由车辆端
     * 连上时创建。但演示时经常是仪表盘先连、车辆后连，或者中途拔掉一根网线 ——
     * 光看表格有没有新行，分不清"车停了"还是"仪表盘断了"。
     * 两个灯各自独立，一眼就能定位是哪一头出了问题。
     *
     * 由 Widget 在连接/断开时调用（它才同时持有两条 socket）。
     */
    void setLinkStatus(bool cockpit, bool dash);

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

    /// 单个状态灯的绘制（在线绿点 / 离线灰点），setLinkStatus 内部用
    static void setDot(QLabel *lb, bool online, const QString &name);

    /**
     * 把一帧的 12 个字段填进【已存在的】第 row 行。
     *
     * 只填单元格，不插行、不滚动、不刷新标签 —— 这三件事由调用方决定做不做。
     * 拆出来的原因：批量回填历史时，每行都滚动+刷标签是纯浪费
     * （上万行就是上万次 scrollToBottom，主线程直接卡死）。
     */
    void fillRow(int row, const CarFrame& f, const QString& time);

    Ui::SessionWindow *ui;
    QTcpSocket* m_sock;
    QSqlDatabase m_db;           // 数据库句柄的副本（Qt 里 QSqlDatabase 是值语义，
                                 // 拷贝仍指向同一个连接，不会新开一个）

    quint64 m_skipped = 0;       // 本次连接跳过（未落库）的重复帧数
    int     m_rowsAtLoad = 0;    // loadHistory 结束时表格已有的行数，
                                 // 用来算"本次连接新存了几条" = 当前行数 - 这个值
    bool    m_bulkLoading = false;  // true = 正在批量回填，跳过逐行的滚动和标签刷新
};

#endif // SESSIONWINDOW_H
