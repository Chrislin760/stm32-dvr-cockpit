#ifndef EVENTLOG_H
#define EVENTLOG_H

#include <QObject>
#include <QVector>
#include <QString>
#include <QStringList>
#include <QDateTime>
#include <QSqlDatabase>

/**
 * 行车事件日志（第 6 课 SQLite）
 *
 * 为什么需要它：
 *   在这之前，事故 / 急刹 / 超速全都只在屏幕上闪一下 ——
 *   关掉程序什么都不剩。可这个产品的名字里有"记录"两个字，
 *   真正的核心业务就是"把发生过的事留下来"。
 *
 * 为什么是 SQLite 而不是纯文本文件：
 *   · 要按类型筛、按时间排序、算统计 —— 这些用 SQL 一行动手写，
 *     用文本就得自己切字符串；
 *   · 嵌入式设备上没有 MySQL 那种 C/S 数据库，SQLite 单文件、
 *     零配置、几百 KB，正好是车载设备的常规选择；
 *   · 库文件能用 SQLiteStudio 之类工具直接打开看，演示时很有说服力。
 *
 * 表结构（注意 `id INTEGER PRIMARY KEY` 才是 rowid 别名、才会自增；
 * 写成 `INT UNSIGNED PRIMARY KEY` 在 SQLite 里只是普通主键，不会自增 ——
 * 这是 SQLite 和 MySQL 最容易踩的一个差异，讲义里也提过）：
 *
 *   drive_event(
 *     id     INTEGER PRIMARY KEY AUTOINCREMENT,
 *     ts     INTEGER,   -- Unix 秒
 *     type   TEXT,      -- 短码，见下方事件类型
 *     speed  REAL,      -- km/h
 *     wheel  INTEGER,   -- 方向盘角度 -180~180
 *     brake  INTEGER,   -- 刹车踏板 0~100
 *     mu     REAL,      -- 路面附着系数
 *     detail TEXT       -- 人类可读描述
 *   )
 *
 * 事件类型（短码 / 中文）：
 *   ACCIDENT  失控事故
 *   PANIC     急刹
 *   HARDSTEER 猛打方向
 *   OVERSPEED 超速
 *   DOOR      行驶中开门
 *   BELT      未系安全带
 *   ROAD      路面切换
 */
class EventLog : public QObject
{
    Q_OBJECT

public:
    /// 一条日志记录。字段和表结构一一对应。
    struct Event {
        qint64  id     = 0;
        qint64  ts     = 0;     // Unix 秒
        QString type;           // 短码
        double  speed  = 0.0;
        int     wheel  = 0;
        int     brake  = 0;
        double  mu     = 0.0;
        QString detail;
    };

    explicit EventLog(QObject *parent = nullptr);
    ~EventLog() override;

    /// 打开（不存在则创建）数据库并建表。成功后 isOpen() 为 true。
    bool open(const QString &path);

    bool    isOpen()   const { return m_ok; }
    QString lastError() const { return m_lastError; }
    QString path()     const { return m_path; }

    /**
     * 追加一条事件。
     *
     * 用 prepare + bindValue 而不是拼字符串，两个理由：
     *   ① 防 SQL 注入 —— 虽然这里的数据都是自己产生的，
     *      但"detail 里出现一个单引号就把语句搞坏"是实实在在会发生的；
     *   ② 类型安全 —— 数字不会因为拼错引号变成字符串。
     *
     * @return 写入成功返回 true
     */
    bool append(const QString &type, double speed, int wheel, int brake,
                double mu, const QString &detail);

    /**
     * 查事件。参数留空表示不限。
     *
     * @param type  只要这一种短码；空 = 全部
     * @param from  起始时间；无效（默认构造）= 不限
     * @param to    结束时间；无效 = 不限
     * @param limit 最多返回多少条，按时间【倒序】取（最新的在前）
     */
    QVector<Event> query(const QString &type  = QString(),
                         const QDateTime &from = QDateTime(),
                         const QDateTime &to   = QDateTime(),
                         int limit             = 2000) const;

    /// 库里出现过的所有类型短码（去重），用于填筛选下拉框
    QStringList types() const;

    /// 总条数
    int total() const;

    /// 清空整张表，返回删掉的行数；失败返回 -1
    int clearAll();

    /// 短码 → 中文名。认不出就原样返回，界面不会显示空白。
    static QString typeName(const QString &code);

    /// 全部类型短码（顺序即下拉框顺序）
    static QStringList typeCodes();

private:
    QSqlDatabase m_db;
    QString      m_path;
    bool         m_ok = false;
    QString      m_lastError;

    // 数据库连接名。
    // 不用默认连接（addDatabase 不传名字的那个）——
    // 万一以后项目里再加别的库，默认连接会被抢，两边互相看不到对方的表。
    static const char *kConnection;
};

#endif // EVENTLOG_H
