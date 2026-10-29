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
    if (deserializeFrame(buf, f)) {
        // 本帧时间戳，精确到毫秒，保证 100ms 一帧也能区分
        QString time = QDateTime::currentDateTime().toString("yyyy-MM-dd hh:mm:ss.zzz");

        insertFrame(f, time);                       // 写数据库
        if (session) session->appendRow(f, time);   // 写表格

        // 转发给仪表盘端
        if (dashSocket && dashSocket->state() == QAbstractSocket::ConnectedState) {
            dashSocket->write(serializeFrame(f));
        }
    }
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
