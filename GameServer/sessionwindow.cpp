#include "sessionwindow.h"
#include "ui_sessionwindow.h"
#include <QHeaderView>
#include <QTableWidgetItem>
#include <QSqlQuery>
#include <QSqlError>

SessionWindow::SessionWindow(QTcpSocket* sock, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::SessionWindow)
    , m_sock(sock)
{
    ui->setupUi(this);
    setWindowTitle("车辆数据 - " + sock->peerAddress().toString());

    // 12 列：第 0 列时间戳，后面 11 列车辆状态
    ui->tableWidget->setColumnCount(12);
    ui->tableWidget->setHorizontalHeaderLabels(
        {
            "time",
            "speed","acc","brake","clutch","gear","wheel",
            "leftT","rightT","brakeL","lowB","highB"
        });
    ui->tableWidget->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
}

SessionWindow::~SessionWindow()
{
    delete ui;
}

void SessionWindow::appendRow(const CarFrame& f, const QString& time)
{
    int row = ui->tableWidget->rowCount();
    ui->tableWidget->insertRow(row);

    ui->tableWidget->setItem(row, 0, new QTableWidgetItem(time));
    ui->tableWidget->setItem(row, 1, new QTableWidgetItem(QString::number(f.speed,'f',1)));
    ui->tableWidget->setItem(row, 2, new QTableWidgetItem(QString::number(f.acc)));
    ui->tableWidget->setItem(row, 3, new QTableWidgetItem(QString::number(f.brake)));
    ui->tableWidget->setItem(row, 4, new QTableWidgetItem(QString::number(f.clutch)));
    ui->tableWidget->setItem(row, 5, new QTableWidgetItem(QString::number(f.gear)));
    ui->tableWidget->setItem(row, 6, new QTableWidgetItem(QString::number(f.wheel)));
    ui->tableWidget->setItem(row, 7, new QTableWidgetItem(f.leftTurn?"1":"0"));
    ui->tableWidget->setItem(row, 8, new QTableWidgetItem(f.rightTurn?"1":"0"));
    ui->tableWidget->setItem(row, 9, new QTableWidgetItem(f.brakeLight?"1":"0"));
    ui->tableWidget->setItem(row,10, new QTableWidgetItem(f.lowBeam?"1":"0"));
    ui->tableWidget->setItem(row,11, new QTableWidgetItem(f.highBeam?"1":"0"));

    ui->tableWidget->scrollToBottom();
}

void SessionWindow::loadHistory(QSqlDatabase& db)
{
    QSqlQuery query(db);
    bool ret = query.exec(
        "SELECT time, speed, acc, brake, clutch, gear, wheel,"
        "       leftT, rightT, brakeL, lowB, highB "
        "FROM `car_data` ORDER BY id ASC;");
    if (!ret) {
        qWarning() << "历史记录查询失败：" << query.lastError().text();
        return;
    }

    // 按笔记案例的写法：first() 取第一行，next() 逐行往下走，没有数据时 first() 返回 false
    while (query.next()) {
        CarFrame f;
        QString time = query.value(0).toString();
        f.speed    = query.value(1).toFloat();
        f.acc      = query.value(2).toInt();
        f.brake    = query.value(3).toInt();
        f.clutch   = query.value(4).toInt();
        f.gear     = query.value(5).toInt();
        f.wheel    = query.value(6).toInt();
        f.leftTurn  = query.value(7).toInt()  != 0;
        f.rightTurn= query.value(8).toInt()  != 0;
        f.brakeLight=query.value(9).toInt()  != 0;
        f.lowBeam  = query.value(10).toInt() != 0;
        f.highBeam = query.value(11).toInt() != 0;
        appendRow(f, time);
    }
}
