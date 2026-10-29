#include "dbworker.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QVariant>
#include <QDebug>
#include <utility>

// 工作线程这条连接的名字。
// 必须和主线程的【默认连接】区分开：addDatabase 不传第二个参数就是用默认连接名，
// 那等于两个线程抢同一个连接对象 —— 这正是 Qt 要禁止的用法。
static const char *kConnName = "db_worker";

DbWorker::DbWorker(QString dbPath, QObject *parent)
    : QObject(parent)
    , m_dbPath(std::move(dbPath))
{
    // ⚠ 这里【故意什么都不做】。
    //
    // 构造函数是在主线程里跑的（new DbWorker(...) 那一刻还在主线程），
    // 如果在这里 addDatabase，连接就归属主线程了，之后在工作线程里用必炸。
    // 真正的打开动作放在 openDb()，而 openDb() 是被 QThread::started
    // 信号触发的 —— 那时候已经切换到工作线程了。
}

DbWorker::~DbWorker()
{
    // 正常情况下 closeDb() 已经由 QThread::finished 调用过了，这里是兜底。
    // closeDb 内部有 isOpen/contains 判断，重复调用是安全的（幂等）。
    closeDb();
}

void DbWorker::openDb()
{
    // 能走到这里，说明这个槽是在工作线程里被执行的（QThread::started 触发）。
    // 所以下面创建的连接，归属就是工作线程 —— 可以放心在这里做所有数据库操作。
    m_db = QSqlDatabase::addDatabase("QSQLITE", kConnName);
    m_db.setDatabaseName(m_dbPath);

    if (!m_db.open()) {
        emit insertFailed("工作线程打开数据库失败：" + m_db.lastError().text());
        return;
    }

    QSqlQuery q(m_db);

    // busy_timeout 是【每个连接】各自的设置：
    // 万一主线程正在读（导出 CSV、回填历史）而这边要写，SQLite 会短暂加锁，
    // 默认立刻返回 SQLITE_BUSY 报错；设了超时就会自动重试最多 3 秒。
    q.exec("PRAGMA busy_timeout=3000;");

    // WAL 是【整个数据库文件】的持久设置（写进文件头），主线程已经设过了，
    // 这里再设一次是幂等的，顺便确认一下实际生效的模式。
    if (q.exec("PRAGMA journal_mode=WAL;") && q.next())
        qDebug() << "[DbWorker] journal_mode =" << q.value(0).toString();

    m_ready = true;
    qDebug() << "[DbWorker] 落库线程已就绪，连接名" << kConnName;
}

void DbWorker::insertFrame(const CarFrame &f, const QString &time)
{
    if (!m_ready) {
        emit insertFailed("数据库未就绪，丢弃一帧");
        return;
    }

    // QSqlQuery 必须绑定到本线程的连接（m_db），不能用主线程那个。
    QSqlQuery query(m_db);
    query.prepare(
        "INSERT INTO `car_data`"
        "(time, speed, acc, brake, clutch, gear, wheel,"
        " leftT, rightT, brakeL, lowB, highB,"
        " hazard, drl, frontPos, rearPos, fog, handbrake,"
        " doorFL, doorFR, doorRL, doorRR,"
        " beltFL, beltFR, beltRL, beltRR, fault) "
        "VALUES (:time, :speed, :acc, :brake, :clutch, :gear, :wheel,"
        " :leftT, :rightT, :brakeL, :lowB, :highB,"
        " :hazard, :drl, :frontPos, :rearPos, :fog, :handbrake,"
        " :doorFL, :doorFR, :doorRL, :doorRR,"
        " :beltFL, :beltFR, :beltRL, :beltRR, :fault)");

    query.bindValue(":time", time);
    query.bindValue(":speed", f.speed);
    query.bindValue(":acc", f.acc);
    query.bindValue(":brake", f.brake);
    query.bindValue(":clutch", f.clutch);
    query.bindValue(":gear", f.gear);
    query.bindValue(":wheel", f.wheel);
    query.bindValue(":leftT", f.leftTurn ? 1 : 0);
    query.bindValue(":rightT", f.rightTurn ? 1 : 0);
    query.bindValue(":brakeL", f.brakeLight ? 1 : 0);
    query.bindValue(":lowB", f.lowBeam ? 1 : 0);
    query.bindValue(":highB", f.highBeam ? 1 : 0);

    query.bindValue(":hazard",   f.hazard   ? 1 : 0);
    query.bindValue(":drl",      f.drl      ? 1 : 0);
    query.bindValue(":frontPos", f.frontPos ? 1 : 0);
    query.bindValue(":rearPos",  f.rearPos  ? 1 : 0);
    query.bindValue(":fog",      f.fogLight ? 1 : 0);
    query.bindValue(":handbrake",f.handbrake? 1 : 0);
    query.bindValue(":doorFL",   f.doorFL   ? 1 : 0);
    query.bindValue(":doorFR",   f.doorFR   ? 1 : 0);
    query.bindValue(":doorRL",   f.doorRL   ? 1 : 0);
    query.bindValue(":doorRR",   f.doorRR   ? 1 : 0);
    query.bindValue(":beltFL",   f.beltFL   ? 1 : 0);
    query.bindValue(":beltFR",   f.beltFR   ? 1 : 0);
    query.bindValue(":beltRL",   f.beltRL   ? 1 : 0);
    query.bindValue(":beltRR",   f.beltRR   ? 1 : 0);
    query.bindValue(":fault",    f.fault    ? 1 : 0);

    if (!query.exec()) {
        emit insertFailed(query.lastError().text());
        return;
    }

    // 写成功了才回执。主线程收到这个信号才往表格里加行，
    // 从而保证"表格行数 == 数据库行数"这个不变量。
    emit frameInserted(f, time);
}

void DbWorker::closeDb()
{
    m_ready = false;

    if (m_db.isOpen())
        m_db.close();

    // 先把句柄置空，再 removeDatabase。
    // 如果 m_db 还引用着这个连接就 removeDatabase，Qt 会警告
    // "connection is still in use"，而且可能导致资源没释放。
    m_db = QSqlDatabase();

    if (QSqlDatabase::contains(kConnName))
        QSqlDatabase::removeDatabase(kConnName);
}
