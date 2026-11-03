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

    /* ---- 后加的板载传感器（只有 7 段报文才带）----
     *
     * 串口协议是"按位置"的文本协议：B,wheel,acc,left,right[,temp,ird]
     * 加字段只能往【末尾】追加，不能插在中间 —— 插中间的话老上位机
     * 会把温度当成左转向灯读，而且是静默读错，最难查。
     *
     * hasSensor 用来区分两种固件：false = 老固件（5 段），
     * 界面上就显示 "--"，而不是显示一个永远不变的 0.0℃。 */
    int  tempX10   = 0;     // 板载温度 ×10（265 = 26.5℃）
    bool irNear    = false; // 倒车雷达：true = 红外检测到障碍
    bool hasSensor = false; // 本帧是否带了传感器字段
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

    /**
     * 喇叭状态。和灯光不同，它不进 CarFrame、也不发给 GameServer ——
     * 喇叭是"板子上的执行器"，只有板子能发出声音，服务器和别的客户端
     * 知道也没用。所以它只存在于"串口下行"这一层。
     *
     * 下一次 sendDownlink() 会把它带在 P 帧末尾（第 6 个字段）。
     */
    void setHorn(bool on) { m_horn = on; }
    bool horn() const     { return m_horn; }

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
    bool m_horn = false;           // 喇叭：true = 正在鸣笛（随 P 帧下发）
};

#endif // BOARDLINK_H