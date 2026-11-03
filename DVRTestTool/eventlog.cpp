#include "eventlog.h"

#include <QDir>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>
#include <QDebug>

const char *EventLog::kConnection = "dvrtool_eventlog";

EventLog::EventLog(QObject *parent)
    : QObject(parent)
{
}

EventLog::~EventLog()
{
    // 析构时必须先把连接关掉、再 removeDatabase，
    // 否则 Qt 会在控制台骂一条
    //   "connection is still in use, all queries will cease to work"
    // 因为 QSqlDatabase 是个值类，多个副本共享同一个底层连接，
    // 只要还有一个副本活着，removeDatabase 就不算干净。
    if (m_db.isValid()) {
        const QString name = m_db.connectionName();
        if (m_db.isOpen())
            m_db.close();
        m_db = QSqlDatabase();       // 把本对象的副本置空
        QSqlDatabase::removeDatabase(name);
    }
}

bool EventLog::open(const QString &path)
{
    m_ok = false;
    m_lastError.clear();
    m_path = path;

    // 库文件放在 exe 同目录，和 drv_music_playlist.dat 一个思路。
    // 目录不存在就先建出来（用户可能把 exe 挪到别处跑）。
    const QFileInfo fi(path);
    QDir dir = fi.absoluteDir();
    if (!dir.exists() && !dir.mkpath(".")) {
        m_lastError = QStringLiteral("无法创建数据库目录: ") + dir.absolutePath();
        return false;
    }

    // 同一个连接名只能 addDatabase 一次，重复调用要先摘掉旧的
    if (QSqlDatabase::contains(QString::fromLatin1(kConnection)))
        QSqlDatabase::removeDatabase(QString::fromLatin1(kConnection));

    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                     QString::fromLatin1(kConnection));
    m_db.setDatabaseName(fi.absoluteFilePath());

    if (!m_db.open()) {
        m_lastError = QStringLiteral("数据库打开失败: ") + m_db.lastError().text();
        return false;
    }

    // 建表。IF NOT EXISTS 保证重复启动不会报错。
    //
    // 类型说明：
    //   id INTEGER PRIMARY KEY AUTOINCREMENT —— 必须是 INTEGER（不是 INT），
    //     这样它才是 rowid 的别名，才能真正自增。
    //     AUTOINCREMENT 保证删掉的行号不会被重复使用（行车记录里
    //     "事件编号"重复会让人对不上账，所以这里显式要求）。
    //   ts 存 Unix 秒而不是字符串 —— 排序、范围查询都靠它，
    //     显示的时候再格式化成 "yyyy-MM-dd hh:mm:ss"。
    QSqlQuery q(m_db);
    const QString ddl = QStringLiteral(
        "CREATE TABLE IF NOT EXISTS `drive_event` ("
        "  `id`     INTEGER PRIMARY KEY AUTOINCREMENT,"
        "  `ts`     INTEGER NOT NULL,"
        "  `type`   TEXT    NOT NULL,"
        "  `speed`  REAL    NOT NULL DEFAULT 0,"
        "  `wheel`  INTEGER NOT NULL DEFAULT 0,"
        "  `brake`  INTEGER NOT NULL DEFAULT 0,"
        "  `mu`     REAL    NOT NULL DEFAULT 0,"
        "  `detail` TEXT"
        ");");
    if (!q.exec(ddl)) {
        m_lastError = QStringLiteral("建表失败: ") + q.lastError().text();
        return false;
    }

    // 时间列建索引。表大了以后"按时间倒序取最近 500 条"全靠它，
    // 否则每次都是全表扫描。
    q.exec(QStringLiteral(
        "CREATE INDEX IF NOT EXISTS `idx_event_ts` ON `drive_event`(`ts` DESC);"));

    m_ok = true;
    return true;
}

bool EventLog::append(const QString &type, double speed, int wheel, int brake,
                      double mu, const QString &detail)
{
    if (!m_ok)
        return false;

    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "INSERT INTO `drive_event`(`ts`,`type`,`speed`,`wheel`,`brake`,`mu`,`detail`) "
        "VALUES(:ts,:type,:speed,:wheel,:brake,:mu,:detail);"));
    q.bindValue(QStringLiteral(":ts"),     QDateTime::currentSecsSinceEpoch());
    q.bindValue(QStringLiteral(":type"),   type);
    q.bindValue(QStringLiteral(":speed"),  speed);
    q.bindValue(QStringLiteral(":wheel"),  wheel);
    q.bindValue(QStringLiteral(":brake"),  brake);
    q.bindValue(QStringLiteral(":mu"),     mu);
    q.bindValue(QStringLiteral(":detail"), detail);

    if (!q.exec()) {
        m_lastError = QStringLiteral("写入失败: ") + q.lastError().text();
        qWarning() << "[EventLog] append failed:" << q.lastError().text();
        return false;
    }
    return true;
}

QVector<EventLog::Event> EventLog::query(const QString &type,
                                         const QDateTime &from,
                                         const QDateTime &to,
                                         int limit) const
{
    QVector<Event> out;
    if (!m_ok)
        return out;

    // 动态拼 WHERE —— 三种条件任意组合，只把用到的接进去。
    // 这里拼的是【条件骨架】，值一律走 bindValue，不拼进字符串。
    QStringList conds;
    if (!type.isEmpty())
        conds << QStringLiteral("`type` = :type");
    if (from.isValid())
        conds << QStringLiteral("`ts` >= :from");
    if (to.isValid())
        conds << QStringLiteral("`ts` <= :to");

    QString sql = QStringLiteral(
        "SELECT `id`,`ts`,`type`,`speed`,`wheel`,`brake`,`mu`,`detail` "
        "FROM `drive_event`");
    if (!conds.isEmpty())
        sql += QStringLiteral(" WHERE ") + conds.join(QStringLiteral(" AND "));
    sql += QStringLiteral(" ORDER BY `ts` DESC, `id` DESC LIMIT :limit;");

    QSqlQuery q(m_db);
    q.prepare(sql);
    if (!type.isEmpty())
        q.bindValue(QStringLiteral(":type"), type);
    if (from.isValid())
        q.bindValue(QStringLiteral(":from"), from.toSecsSinceEpoch());
    if (to.isValid())
        q.bindValue(QStringLiteral(":to"),   to.toSecsSinceEpoch());
    q.bindValue(QStringLiteral(":limit"), qMax(1, limit));

    if (!q.exec()) {
        qWarning() << "[EventLog] query failed:" << q.lastError().text();
        return out;
    }

    // 取结果三件套：first / next / value。
    // 讲义的写法是 first() 拿到第一行再循环 next()；
    // 这里用 exec 之后直接 while(next()) 也一样 —— 游标初始在第一行【之前】，
    // 第一次 next() 就落到第一行。
    while (q.next()) {
        Event e;
        e.id     = q.value(0).toLongLong();
        e.ts     = q.value(1).toLongLong();
        e.type   = q.value(2).toString();
        e.speed  = q.value(3).toDouble();
        e.wheel  = q.value(4).toInt();
        e.brake  = q.value(5).toInt();
        e.mu     = q.value(6).toDouble();
        e.detail = q.value(7).toString();
        out.push_back(e);
    }
    return out;
}

QStringList EventLog::types() const
{
    QStringList out;
    if (!m_ok)
        return out;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral(
            "SELECT DISTINCT `type` FROM `drive_event` ORDER BY `type`;")))
        return out;
    while (q.next())
        out << q.value(0).toString();
    return out;
}

int EventLog::total() const
{
    if (!m_ok)
        return 0;
    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("SELECT COUNT(*) FROM `drive_event`;")) || !q.next())
        return 0;
    return q.value(0).toInt();
}

int EventLog::clearAll()
{
    if (!m_ok)
        return -1;

    // 清空是【不可逆】操作，走事务：
    // 要么整张表清掉，要么什么都没发生 —— 不会出现清了一半的情况。
    // （DELETE 中途出错回滚，数据还在）
    if (!m_db.transaction())
        return -1;

    QSqlQuery q(m_db);
    if (!q.exec(QStringLiteral("DELETE FROM `drive_event`;"))) {
        m_lastError = q.lastError().text();
        m_db.rollback();
        return -1;
    }
    const int n = q.numRowsAffected();
    if (!m_db.commit()) {
        m_lastError = m_db.lastError().text();
        m_db.rollback();
        return -1;
    }
    return n;
}

QStringList EventLog::typeCodes()
{
    // 顺序即界面下拉框的顺序：按"危险程度"从高到低排，
    // 而不是按字母 —— 用户最想看的通常是失控事故。
    return QStringList{
        QStringLiteral("ACCIDENT"),
        QStringLiteral("PANIC"),
        QStringLiteral("HARDSTEER"),
        QStringLiteral("OVERSPEED"),
        QStringLiteral("DOOR"),
        QStringLiteral("BELT"),
        QStringLiteral("ROAD")
    };
}

QString EventLog::typeName(const QString &code)
{
    // 用 if 链而不是 QMap：只有 7 个，QMap 反而要在每次调用时构造一次静态表，
    // 而且这里要保证"认不出原样返回"的兜底，if 链写起来更直白。
    if (code == QLatin1String("ACCIDENT"))  return QStringLiteral("失控事故");
    if (code == QLatin1String("PANIC"))     return QStringLiteral("急刹");
    if (code == QLatin1String("HARDSTEER")) return QStringLiteral("猛打方向");
    if (code == QLatin1String("OVERSPEED")) return QStringLiteral("超速");
    if (code == QLatin1String("DOOR"))      return QStringLiteral("行驶中开门");
    if (code == QLatin1String("BELT"))      return QStringLiteral("未系安全带");
    if (code == QLatin1String("ROAD"))      return QStringLiteral("路面切换");
    return code;
}
