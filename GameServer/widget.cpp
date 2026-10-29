#include "widget.h"
#include "ui_widget.h"
#include "sessionwindow.h"
#include "protocol.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>
#include <QDebug>
#include <QMessageBox>
#include <QStringList>

// ===========================================================================
// 4-C+ 变化触发存储：心跳周期
//
// 概念：不再"来一帧存一帧"，而是【状态变了才存】。
//       但光这样还不够 —— 如果车停在那儿 1 小时状态没变，库里就只有 1 条，
//       事后回放时没法区分"车停了一小时"和"这一小时根本没采到数据"。
//       所以必须补一个心跳：不管变没变，至少每 N 毫秒落一条。
//
// 为什么选 10 秒：
//   车载 T-Box 的实时上报周期普遍在 10~30 秒这一档，10 秒是常见下限；
//   太短（1 秒）就退化成"降频全量存"，起不到压缩作用；
//   太长（60 秒）回放时对"某个状态持续了多久"的还原精度会明显变差。
//
// 想调的话改这一个常量就行，逻辑不用动。
// ===========================================================================
static const int HEARTBEAT_MS = 10000;

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
    , db(QSqlDatabase::addDatabase("QSQLITE"))
{
    ui->setupUi(this);
    setWindowTitle("GameServer");

    // ---------- 1. 打开（不存在则自动创建）SQLite 数据库 ----------
    db.setDatabaseName("car_data.db");
    if (!db.open()) {
        QMessageBox::critical(this, "数据库",
                              "数据库打开失败：" + db.lastError().text());
        return;
    }

    // ---------- 2. 建表（表已存在则跳过） ----------
    QSqlQuery query;
    bool ret = query.exec(
        "CREATE TABLE IF NOT EXISTS `car_data`("
        "`id` INTEGER PRIMARY KEY AUTOINCREMENT,"
        "`time` TEXT NOT NULL,"
        "`speed` REAL NOT NULL,"
        "`acc` INTEGER NOT NULL,"
        "`brake` INTEGER NOT NULL,"
        "`clutch` INTEGER NOT NULL,"
        "`gear` INTEGER NOT NULL,"
        "`wheel` INTEGER NOT NULL,"
        "`leftT` INTEGER NOT NULL,"
        "`rightT` INTEGER NOT NULL,"
        "`brakeL` INTEGER NOT NULL,"
        "`lowB` INTEGER NOT NULL,"
        "`highB` INTEGER NOT NULL,"
        // ↓ 4-A4 追加：完整灯组 + 车门 + 安全带 + 故障
        "`hazard` INTEGER NOT NULL DEFAULT 0,"
        "`drl` INTEGER NOT NULL DEFAULT 0,"
        "`frontPos` INTEGER NOT NULL DEFAULT 0,"
        "`rearPos` INTEGER NOT NULL DEFAULT 0,"
        "`fog` INTEGER NOT NULL DEFAULT 0,"
        "`handbrake` INTEGER NOT NULL DEFAULT 0,"
        "`doorFL` INTEGER NOT NULL DEFAULT 0,"
        "`doorFR` INTEGER NOT NULL DEFAULT 0,"
        "`doorRL` INTEGER NOT NULL DEFAULT 0,"
        "`doorRR` INTEGER NOT NULL DEFAULT 0,"
        "`beltFL` INTEGER NOT NULL DEFAULT 0,"
        "`beltFR` INTEGER NOT NULL DEFAULT 0,"
        "`beltRL` INTEGER NOT NULL DEFAULT 0,"
        "`beltRR` INTEGER NOT NULL DEFAULT 0,"
        "`fault` INTEGER NOT NULL DEFAULT 0"
        ");");
    if (!ret) {
        QMessageBox::critical(this, "数据库",
                              "数据表创建失败：" + query.lastError().text());
        return;
    }

    // ---------- 2.1 老库迁移 ----------
    // CREATE TABLE IF NOT EXISTS 对【已经存在】的表是直接跳过的，
    // 也就是说上一版跑出来的 car_data.db 里根本没有上面那 15 列。
    // 所以必须自己查一遍现有列，缺哪个补哪个（ALTER TABLE ADD COLUMN）。
    // 不写 DEFAULT 的话，老数据行会变成 NULL，后面读出来要处理空值，很烦。
    migrateColumns();

    // ---------- 3. 启动 TCP 服务 ----------
    server = new QTcpServer(this);
    server->listen(QHostAddress::Any, GAME_PORT);
    connect(server, &QTcpServer::newConnection,
            this, &Widget::newConnectionSlot);
}

Widget::~Widget()
{
    if (db.isOpen()) db.close();
    delete ui;
}

void Widget::newConnectionSlot()
{
    QTcpSocket* sock = server->nextPendingConnection();

    // 按启动顺序区分身份：先连上来的是仪表盘(GameClient)，后连上来的是车辆(DVRTestTool)
    if (!dashSocket) {
        dashSocket = sock;
        connect(sock, &QTcpSocket::disconnected, this, [this, sock](){
            if (sock == dashSocket) dashSocket = nullptr;
            sock->deleteLater();
        });
        return;
    }

    vehicleSocket = sock;

    // 换了一辆车（或断开后重连）：变化检测的基线必须清掉。
    // 否则会拿"上一辆车最后的状态"当对照，新车上来的第一帧如果碰巧一样，
    // 就会被当成重复帧跳过 —— 那辆车的第一条记录就凭空没了。
    m_hasLast       = false;
    m_skipped       = 0;
    m_lastStoreTime = QDateTime();

    session = new SessionWindow(vehicleSocket);
    session->setAttribute(Qt::WA_DeleteOnClose);
    session->show();

    // 车辆一连上，先把数据库里的历史记录回填到表格
    session->loadHistory(db);

    connect(vehicleSocket, &QTcpSocket::readyRead, this, &Widget::readyReadSlot);
    connect(vehicleSocket, &QTcpSocket::disconnected, this, [this](){
        if (session) session->close();
        session = nullptr;
        vehicleSocket = nullptr;
    });
}

void Widget::readyReadSlot()
{
    if (!vehicleSocket) return;
    QByteArray buf = vehicleSocket->readAll();
    CarFrame f;
    if (!deserializeFrame(buf, f))
        return;                                  // 坏包直接丢，别往库里写垃圾

    const QDateTime now = QDateTime::currentDateTime();
    // 本帧时间戳，精确到毫秒，保证 100ms 一帧也能区分
    const QString time = now.toString("yyyy-MM-dd hh:mm:ss.zzz");

    // ------------------------------------------------------------------
    // 4-C+ 变化触发存储：这一帧到底要不要落库？
    //
    //   changed   = 和上一条【存下来的】状态不一样（或者是首帧，还没有基线）
    //   heartbeat = 距上次写库已经超过 HEARTBEAT_MS
    //
    // 两者任一成立就写。都不成立就跳过 —— 这就是 deadband（死区）过滤。
    // ------------------------------------------------------------------
    const bool changed   = !m_hasLast || !sameState(f, m_lastState);
    const bool heartbeat = !m_lastStoreTime.isValid()
                        || m_lastStoreTime.msecsTo(now) >= HEARTBEAT_MS;

    if (changed || heartbeat) {
        // 基线只在【真的写进数据库】之后才更新。
        // 如果这一帧写库失败（磁盘满、库文件被占用…），基线保持不动，
        // 下一帧即使状态完全相同，也会重新走一次"变化/心跳"判断再试一遍
        // —— 代价是失败期间每 100ms 重试一次，好处是不会一次失败就永久丢数据。
        if (insertFrame(f, time)) {
            if (session) session->appendRow(f, time);   // 表格只在写库成功时同步，保证两边行数一致
            m_lastState     = f;
            m_hasLast       = true;
            m_lastStoreTime = now;
        }
    } else {
        ++m_skipped;
    }

    // 让界面上那行计数能看到"省了多少"
    if (session) session->setSkippedCount(m_skipped);

    // 转发给仪表盘端：这里【不能】跟着跳过。
    // 仪表盘要的是"当前状态"，每帧都有它才能算出指针该停在哪；
    // 而且它是纯内存转发，不做任何持久化，不存在冗余问题。
    if (dashSocket && dashSocket->state() == QAbstractSocket::ConnectedState) {
        dashSocket->write(serializeFrame(f));
    }
}

/**
 * 4-C+：两帧是不是同一个状态。
 *
 * 为什么不用 memcmp 直接比结构体：结构体里有 bool 和填充字节，
 * 填充字节的值是未定义的，memcmp 可能把"两个一模一样的逻辑状态"判成不同。
 * 所以老老实实一个字段一个字段比 —— 这也不是啰嗦，是把判据写明。
 *
 * 为什么 speed 用阈值而不是 ==：
 *   speed 是 float，来自对面序列化的单精度浮点。同一个"180.0"经过
 *   TCP、QDataStream 一趟回来，末位可能差 1e-6。用 == 会一直判"变了"，
 *   结果就是每帧都存，压缩完全失效 —— 这种 bug 还很隐蔽，因为数值看着一样。
 *
 *   阈值的选法：跟【界面显示精度】对齐。表格里 speed 是
 *   QString::number(speed,'f',1)，1 位小数。所以只要差值小于半个最小刻度
 *   （0.05），用户在屏幕上就看不出区别，那就该算"没变"。
 *
 *   这条原则值得记住：**存储判据要和展示精度一致**，
 *   否则会出现"界面上一模一样但数据库里疯狂增长"的诡异现象。
 */
bool Widget::sameState(const CarFrame &a, const CarFrame &b)
{
    if (qAbs(a.speed - b.speed) >= 0.05f)
        return false;                            // 速度变了

    return a.acc        == b.acc
        && a.brake      == b.brake
        && a.clutch     == b.clutch
        && a.gear       == b.gear
        && a.wheel      == b.wheel
        && a.leftTurn   == b.leftTurn
        && a.rightTurn  == b.rightTurn
        && a.brakeLight == b.brakeLight
        && a.lowBeam    == b.lowBeam
        && a.highBeam   == b.highBeam
        // ↓ 4-A4 追加的 15 项，一个都不能漏。
        //   漏一个的后果：那个字段变了却不触发存储，回放时看不到它变化
        && a.hazard     == b.hazard
        && a.drl        == b.drl
        && a.frontPos   == b.frontPos
        && a.rearPos    == b.rearPos
        && a.fogLight   == b.fogLight
        && a.handbrake  == b.handbrake
        && a.doorFL     == b.doorFL
        && a.doorFR     == b.doorFR
        && a.doorRL     == b.doorRL
        && a.doorRR     == b.doorRR
        && a.beltFL     == b.beltFL
        && a.beltFR     == b.beltFR
        && a.beltRL     == b.beltRL
        && a.beltRR     == b.beltRR
        && a.fault      == b.fault;
}

void Widget::migrateColumns()
{
    // 表里已有的列名
    QStringList have;
    QSqlQuery q(db);
    if (!q.exec("PRAGMA table_info(`car_data`)"))
        return;
    while (q.next())
        have << q.value(1).toString();      // 第 1 列是 name

    // 4-A4 新加的 15 列。老库缺哪列出补哪列。
    // 每列都给 DEFAULT 0：老数据行补出来的值是 0（= 关/未系），
    // 不会变成 NULL，后面统计、CSV 导出都省事。
    struct Col { const char *name; };
    static const Col cols[] = {
        {"hazard"}, {"drl"}, {"frontPos"}, {"rearPos"}, {"fog"}, {"handbrake"},
        {"doorFL"}, {"doorFR"}, {"doorRL"}, {"doorRR"},
        {"beltFL"}, {"beltFR"}, {"beltRL"}, {"beltRR"},
        {"fault"}
    };

    for (const Col &c : cols)
    {
        const QString name = QString::fromLatin1(c.name);
        if (have.contains(name))
            continue;

        QSqlQuery alt(db);
        const QString sql = QStringLiteral(
            "ALTER TABLE `car_data` ADD COLUMN `%1` INTEGER NOT NULL DEFAULT 0").arg(name);
        if (!alt.exec(sql))
            qWarning() << "补列失败" << name << ":" << alt.lastError().text();
        else
            qDebug() << "老库已补列:" << name;
    }
}

bool Widget::insertFrame(const CarFrame &f, const QString &time)
{
    QSqlQuery query;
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
        // 每 100ms 写一帧，失败不能弹窗（会刷屏），只打印到应用输出面板
        qWarning() << "数据库插入失败：" << query.lastError().text();
        return false;
    }
    return true;
}
