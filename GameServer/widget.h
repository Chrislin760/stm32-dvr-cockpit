#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QTcpServer>
#include <QTcpSocket>
#include <QSqlDatabase>

QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

// 前向声明：widget.h 里只用 SessionWindow* 指针，不需要它的完整定义
class SessionWindow;
struct CarFrame;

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

private:
    Ui::Widget *ui;
    QTcpServer* server;
    QTcpSocket* vehicleSocket = nullptr;  // 车辆端（DVRTestTool，发数据上来）
    QTcpSocket* dashSocket = nullptr;     // 仪表盘端（GameClient，只收转发）
    SessionWindow* session = nullptr;
    QSqlDatabase db;                      // SQLite 数据库连接（程序生命周期内一直打开）
};

#endif // WIDGET_H
