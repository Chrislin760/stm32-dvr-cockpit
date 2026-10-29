#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSqlDatabase>
#include <QDateTime>
// CarFrame 要按【值】存成成员（变化检测的基线），所以这里必须包含完整定义，
// 不能再像以前那样只写一句 struct CarFrame 前向声明 —— 前向声明只能用于指针。
#include "protocol.h"

QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

// 前向声明：widget.h 里只用 SessionWindow* 指针，不需要它的完整定义
class SessionWindow;

class Widget : public QWidget
{
    Q_OBJECT

public:
    explicit Widget(QWidget *parent = nullptr);
    ~Widget() override;

private slots:
    void newConnectionSlot();
    void readyReadSlot();

private:
    // 把一帧数据写入数据库，成功返回 true
    bool insertFrame(const CarFrame &f, const QString &time);

    // 老库补列：查现有列名，缺的用 ALTER TABLE 补上
    void migrateColumns();

    /**
     * 4-C+：判断两帧是不是"同一个状态"（变化触发存储的判据）。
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
    QSqlDatabase db;                      // SQLite 数据库连接（程序生命周期内一直打开）

    // ---------- 4-C+ 变化触发存储（deadband）的状态 ----------
    CarFrame  m_lastState;                // 上一次【真正存下来】的状态，作为比较基线
    bool      m_hasLast = false;          // false = 还没有基线（首帧 / 换车重连后必存）
    QDateTime m_lastStoreTime;            // 上一次写库的时刻，用来判断心跳是否到期
    quint64   m_skipped = 0;              // 本次连接累计跳过了多少帧重复数据
};

#endif // WIDGET_H
