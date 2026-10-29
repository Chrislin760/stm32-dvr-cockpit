#include "widget.h"
#include "ui_widget.h"
#include "sessionwindow.h"
#include "protocol.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>
#include <QMessageBox>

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
        "`highB` INTEGER NOT NULL"
        ");");
    if (!ret) {
        QMessageBox::critical(this, "数据库",
                              "数据表创建失败：" + query.lastError().text());
        return;
    }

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

bool Widget::insertFrame(const CarFrame &f, const QString &time)
{
    QSqlQuery query;
    query.prepare(
        "INSERT INTO `car_data`"
        "(time, speed, acc, brake, clutch, gear, wheel,"
        " leftT, rightT, brakeL, lowB, highB) "
        "VALUES (:time, :speed, :acc, :brake, :clutch, :gear, :wheel,"
        " :leftT, :rightT, :brakeL, :lowB, :highB)");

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

    if (!query.exec()) {
        // 每 100ms 写一帧，失败不能弹窗（会刷屏），只打印到应用输出面板
        qWarning() << "数据库插入失败：" << query.lastError().text();
        return false;
    }
    return true;
}
