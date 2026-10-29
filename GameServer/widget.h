#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSqlDatabase>
#include <QDateTime>
#include <QThread>
#include <QByteArray>
// CarFrame 要按【值】存成成员（变化检测的基线），所以这里必须包含完整定义，
// 不能再像以前那样只写一句 struct CarFrame 前向声明 —— 前向声明只能用于指针。
#include "protocol.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

// 前向声明：这里只用指针，不需要完整定义
class SessionWindow;
class DbWorker;

class Widget : public QWidget
{
    Q_OBJECT

public:
    explicit Widget(QWidget *parent = nullptr);
    ~Widget() override;

signals:
    /**
     * 4-B：请工作线程把这一帧写进数据库。
     *
     * 注意它没有接收者写在 connect 里时的那层"直接调用"含义 ——
     * DbWorker 活在我的 m_dbThread 里，所以这个 signal 会被 Qt 自动判定为
     * Qt::QueuedConnection：参数被【拷贝】进工作线程的事件队列，emit 立刻返回。
     * 跨线程连接由 Qt 自动选择连接类型，不需要手动指定。
     */
    void requestInsert(const CarFrame& f, const QString& time);

private slots:
    void newConnectionSlot();
    void readyReadSlot();

    // 工作线程写库成功的回执（自动排队回主线程执行 → 可以安全操作 UI）
    void onFrameInserted(const CarFrame& f, const QString& time);
    // 工作线程写库失败的通知
    void onInsertFailed(const QString& error);

private:
    // 处理单帧：变化检测 → 决定是否落库 → 转发仪表盘
    void handleFrame(const CarFrame& f);

    // 老库补列：查现有列名，缺的用 ALTER TABLE 补上
    void migrateColumns();

    /**
     * 4-C2：判断两帧是不是"同一个状态"（变化触发存储的判据）。
     *
     * 必须是 static 的纯函数：不依赖任何成员，只比较入参，
     * 这样它天然可测、也不会不小心读到 m_lastState 造成递归比较。
     *
     * 注意 speed 是浮点，不能直接用 != 比 —— 判据要和界面显示精度对齐，
     * 详见 .cpp 里的实现说明。
     */
    static bool sameState(const CarFrame &a, const CarFrame &b);

private:
    Ui::Widget *ui;
    QTcpServer* server;
    QTcpSocket* vehicleSocket = nullptr;  // 车辆端（DVRTestTool，发数据上来）
    QTcpSocket* dashSocket = nullptr;     // 仪表盘端（GameClient，只收转发）
    SessionWindow* session = nullptr;

    // 主线程的数据库连接：只负责启动时建表/补列，以及只读查询（历史回填、CSV 导出）。
    // 写入全部交给 DbWorker —— 主线程不碰 INSERT，就不会被 fsync 卡住。
    QSqlDatabase db;

    // TCP 接收缓冲区：一次 readyRead 可能是半帧、一帧或多帧，必须自己攒着切
    QByteArray m_rxBuffer;

    // ---------- 4-C2 变化触发存储（deadband）的状态 ----------
    CarFrame  m_lastState;                // 上一次【真正存下来】的状态，作为比较基线
    bool      m_hasLast = false;          // false = 还没有基线（首帧 / 换车重连后必存）
    QDateTime m_lastStoreTime;            // 上一次写库的时刻，用来判断心跳是否到期
    quint64   m_skipped = 0;              // 本次连接累计跳过了多少帧重复数据

    // ---------- 4-B 落库线程 ----------
    QThread    m_dbThread;                // 只负责跑事件循环，本身不干活
    DbWorker*  m_dbWorker = nullptr;      // 真正的干活对象，被 moveToThread 到上面那个线程
};

#endif // WIDGET_H
