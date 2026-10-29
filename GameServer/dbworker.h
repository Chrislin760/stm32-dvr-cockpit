#ifndef DBWORKER_H
#define DBWORKER_H

#include <QObject>
#include <QString>
#include <QSqlDatabase>
#include "protocol.h"

/**
 * 4-B：落库工作对象。
 *
 * 【为什么要单独一个类，而不是在 Widget 里开个 QThread】
 * Qt 有两种用线程的方式，很容易搞混：
 *
 *   ❌ 继承 QThread 然后重写 run()
 *      —— 只有 run() 里的代码在新线程里跑，QThread 对象本身还属于主线程。
 *         一旦你在 run() 里调用了这个对象自己的槽/成员函数用到的 UI，就翻车。
 *         而且槽函数默认还是在【旧线程】执行，很多人栽在这。
 *
 *   ✅ 一个普通 QObject + moveToThread(&thread)
 *      —— 对象的所有槽都在新线程里执行，符合直觉。
 *         这就是 Qt 官方文档推荐的 worker-object 模式，这里用的就是它。
 *
 * 【跨线程数据库连接：这是本项目最重要的一条限制】
 * QSqlDatabase 的每个连接都【归属于创建它的那个线程】。
 * 在主线程 addDatabase 建好连接、再把 QSqlDatabase 句柄传进工作线程用，
 * 得到的不是"能用"，而是运行时警告 + 查询全部失败：
 *
 *     QSqlDatabasePrivate::database: requested database does not belong
 *     to the calling thread.
 *
 * 所以正确姿势是：构造函数里【什么都不做】，等 openDb() 在工作线程里
 * 被调用时，才在该线程内部 addDatabase，并且必须给一个【独立的连接名】。
 */
class DbWorker : public QObject
{
    Q_OBJECT

public:
    explicit DbWorker(QString dbPath, QObject *parent = nullptr);
    ~DbWorker() override;

public slots:
    // ↓ 下面三个槽都运行在【工作线程】里（对象被 moveToThread 过去了）

    /** 在工作线程里创建并打开数据库连接。由 QThread::started 信号触发。 */
    void openDb();

    /** 写入一帧。成功 emit frameInserted，失败 emit insertFailed。 */
    void insertFrame(const CarFrame &f, const QString &time);

    /** 关闭并注销连接。由 QThread::finished 信号触发。 */
    void closeDb();

signals:
    // ↓ 这两个信号从工作线程发出，连接到主线程的槽时会自动排队（Queued）
    void frameInserted(const CarFrame &f, const QString &time);
    void insertFailed(const QString &error);

private:
    QString      m_dbPath;
    QSqlDatabase m_db;
    bool         m_ready = false;   // 连接是否已经在本线程里打开成功
};

#endif // DBWORKER_H
