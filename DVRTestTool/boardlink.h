#ifndef BOARDLINK_H
#define BOARDLINK_H

#include <QObject>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QByteArray>
#include "protocol.h"
// 板子上报上来的一帧状态（只含板子接管的字段）
struct BoardState {
    int  wheel    = 0;      // 方向盘 -180 ~ 180
    int  acc      = 0;      // 油门 0 ~ 100
    bool leftTurn  = false; // 左转向灯
    bool rightTurn = false; // 右转向灯
};

// BoardLink：封装串口打开/关闭、端口枚举、文本行收发与解析。
// 只负责"串口 ↔ BoardState"这一层，不碰 TCP 和 UI。
class BoardLink : public QObject
{
    Q_OBJECT
public:
    explicit BoardLink(QObject *parent = nullptr);

    // 列出当前可用串口名（COMx），供下拉框填充
    QStringList availablePortNames() const;

    // 按端口名打开串口，115200 8N1 无流控；成功返回 true
    bool openPort(const QString &name);

    void closePort();
    bool isOpen() const;
    QString portName() const;
    // 把整车当前灯光/刹车状态组成 P 帧发给板子；串口没开时静默返回
    void sendDownlink(const CarFrame &f);

signals:
    // 收到一帧合法上行数据时发出
    void boardStateReady(const BoardState &state);
    // 串口出错/被拔出，通知 widget 切回离线模式
    void disconnected();

private slots:
    void onReadyRead();
    void onErrorOccurred(QSerialPort::SerialPortError error);

private:
    QSerialPort *m_port = nullptr;
    QByteArray   m_rxBuffer; // 还没凑满一行的残留字节

    // 解析一行文本，成功填 out 并返回 true，失败返回 false
    bool parseLine(const QByteArray &line, BoardState &out);
    bool m_downlinkSent = false;   // 是否已经发过至少一帧（可选，用于首次强制发送）
};

#endif // BOARDLINK_H