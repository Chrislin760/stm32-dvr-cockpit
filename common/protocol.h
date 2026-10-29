#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <QtGlobal>
#include <QByteArray>
#include <QDataStream>
#include <QIODevice>
#include <QList>
#include <QMetaType>

// ==================================================================
//  一帧车辆数据
//
//  ★ 加字段的唯一正确姿势：一律【追加在末尾】。
//
//  为什么：
//   1. TCP 这边 serializeFrame 是按顺序写字节的，中间插一个字段，
//      后面所有字段的偏移全都错位 —— 旧版服务器解析出来的会是垃圾数据；
//   2. 串口那边 sendDownlink() 发的是文本 "P,左转,右转,近光,远光,刹车\r\n"，
//      只认前 5 个值。追加字段完全不影响它，所以【板子固件一次都不用重烧】。
//
//  所以 4-A3 之后新增的车门/安全带/完整灯组，全部排在 highBeam 后面。
// ==================================================================
struct CarFrame {
    // ---- 原有 11 项（顺序一个字都不能动）----
    float speed = 0;         // 速度 km/h
    int acc = 0;             // 油门 0~100
    int brake = 0;           // 刹车 0~100
    int clutch = 0;          // 离合 0~100
    int gear = 0;            // 0=空挡, 1~5=前进挡, 6=倒挡
    int wheel = 0;           // 方向盘角度 -180~180
    bool leftTurn = false;   // 左转向灯
    bool rightTurn = false;  // 右转向灯
    bool brakeLight = false; // 刹车灯
    bool lowBeam = false;    // 近光灯
    bool highBeam = false;   // 远光灯

    // ---- 4-A4 追加：完整灯组（对齐老师示例的 11 个开关）----
    bool hazard = false;       // 双闪（左右转向同时闪）
    bool drl = false;          // 日间行车灯
    bool frontPos = false;     // 前示廓灯
    bool rearPos = false;      // 后示廓灯
    bool fogLight = false;     // 雾灯
    bool handbrake = false;    // 手刹（驻车制动）

    // ---- 4-A4 追加：车门 4 门 ----
    bool doorFL = false;       // 左前门
    bool doorFR = false;       // 右前门
    bool doorRL = false;       // 左后门
    bool doorRR = false;       // 右后门

    // ---- 4-A4 追加：安全带 4 座 ----
    bool beltFL = false;       // 左前安全带已系
    bool beltFR = false;       // 右前
    bool beltRL = false;       // 左后
    bool beltRR = false;       // 右后

    // ---- 4-A4 追加：故障标志（"模拟发生故障"按钮注入）----
    bool fault = false;        // true = 车辆处于故障/事故状态
};

// 结构体 -> QByteArray（发的时候用）
inline QByteArray serializeFrame(const CarFrame &f)
{
    QByteArray buf;
    QDataStream ds(&buf, QIODevice::WriteOnly);
    ds.setFloatingPointPrecision(QDataStream::SinglePrecision);
    ds << f.speed << f.acc << f.brake << f.clutch << f.gear << f.wheel
       << f.leftTurn << f.rightTurn << f.brakeLight << f.lowBeam << f.highBeam
       // ↓ 4-A4 追加部分，顺序必须和上面结构体声明一致
       << f.hazard << f.drl << f.frontPos << f.rearPos << f.fogLight << f.handbrake
       << f.doorFL << f.doorFR << f.doorRL << f.doorRR
       << f.beltFL << f.beltFR << f.beltRL << f.beltRR
       << f.fault;
    return buf;
}

// QByteArray -> 结构体（收的时候用）
//
// 注意：这里做成"短包也能读"的写法。
// 如果对面是旧版本（只发前 11 项），读到后面会 status()!=Ok，
// 但前面 11 项已经填进去了，新增字段保持默认 false —— 不会崩，只是没有车门/安全带数据。
// 排查问题时这个特性很有用：协议升级期间新旧两端能共存。
inline bool deserializeFrame(const QByteArray &buf, CarFrame &f)
{
    QDataStream ds(buf);
    ds.setFloatingPointPrecision(QDataStream::SinglePrecision);

    ds >> f.speed >> f.acc >> f.brake >> f.clutch >> f.gear >> f.wheel
       >> f.leftTurn >> f.rightTurn >> f.brakeLight >> f.lowBeam >> f.highBeam;
    if (ds.status() != QDataStream::Ok)
        return false;                      // 连老字段都不全，这包是坏的

    // 老版本只有 11 项：剩下的读不到就算了，保持默认值
    ds >> f.hazard >> f.drl >> f.frontPos >> f.rearPos >> f.fogLight >> f.handbrake
       >> f.doorFL >> f.doorFR >> f.doorRL >> f.doorRR
       >> f.beltFL >> f.beltFR >> f.beltRL >> f.beltRR
       >> f.fault;

    return true;
}

const quint16 GAME_PORT = 10086;

// ==================================================================
//  帧封装：长度前缀（length-prefix framing）
//
//  【为什么需要这一层】
//  TCP 是「字节流」，它只保证"字节按顺序到达"，没有任何"消息边界"的概念。
//  一次 readyRead() 可能给你：半帧、刚好一帧、或者三帧粘在一起。
//
//  原来那种写法：
//      QByteArray buf = socket->readAll();
//      deserializeFrame(buf, f);        // ← 隐含假设"一次读 = 一帧"
//  在 100ms 一帧的低速场景下能跑，但一旦发生粘包，
//  多出来的帧会被【静默丢掉】—— 不报错、不崩溃，只是数据少了。
//  这种 bug 最难查：程序看着一切正常，就是偶尔少几条记录。
//
//  【方案】
//  每帧前面加 4 字节大端长度（只算 payload，不含这 4 字节本身）：
//
//      +----------+---------------------+
//      | len (4B) |   payload (len 字节) |
//      +----------+---------------------+
//
//  接收端自己维护一个缓冲区，循环"够长就切一帧，不够就等下次 readyRead"。
//  这是所有二进制 TCP 协议的标准做法（TLV / length-prefix framing），
//  MQTT、Modbus TCP、gRPC、HTTP/2 全都有等价的长度字段。
//
//  【为什么不加魔数(magic number)】
//  TCP 是有序可靠流，字节不会丢、不会错位，长度前缀已经足够定位边界。
//  魔数主要给串口那种"可能丢字节、需要重新找同步头"的链路用。
//  但长度字段【本身】可能是坏数据（对面版本不匹配、数据被污染），
//  所以下面必须校验它的范围，见 MAX_PAYLOAD。
// ==================================================================

// 一帧 payload 的上限。超了就当字节流已经错位，不再往下猜。
// 现在实际 payload 是 44 字节，留 4096 是为了以后加字段不用改这里。
const quint32 MAX_PAYLOAD = 4096;

/** 结构体 -> 带长度前缀的完整字节块（发送用） */
inline QByteArray packFrame(const CarFrame &f)
{
    const QByteArray payload = serializeFrame(f);
    const quint32 n = quint32(payload.size());

    QByteArray out;
    out.reserve(4 + payload.size());
    // 大端（网络字节序）：高位在前。收发两端约定一致即可，用大端是为了跟
    // 各种网络协议的习惯对齐，抓包看也更直观。
    out.append(char((n >> 24) & 0xFF));
    out.append(char((n >> 16) & 0xFF));
    out.append(char((n >>  8) & 0xFF));
    out.append(char( n        & 0xFF));
    out.append(payload);
    return out;
}

/**
 * 从接收缓冲区里尽可能多地切出完整帧。
 *
 * 用法（每次 readyRead 都这么调）：
 *      m_rxBuffer.append(socket->readAll());
 *      QList<CarFrame> frames;
 *      int n = takeFrames(m_rxBuffer, frames);
 *      if (n < 0) { 流坏了，断开重连 }
 *      for (frame : frames) { 处理 }
 *
 * @param buffer  接收缓冲区，函数会就地消费掉已切出的字节，
 *                剩下的半帧字节原样保留，等下一次数据补齐。
 * @param out     切出来的帧追加到这里。
 * @return 切出的帧数；返回 -1 表示字节流已错位（长度字段非法），
 *         此时 buffer 已被清空，调用方应该断开连接。
 */
inline int takeFrames(QByteArray &buffer, QList<CarFrame> &out)
{
    int count = 0;

    while (buffer.size() >= 4) {
        // ---- 读 4 字节大端长度 ----
        // 注意必须转成无符号再移位，char 在 x86 上是有符号的，
        // 直接 buffer.at(0) << 24 会在高位是 1 时变成负数。
        const quint32 len =
              (quint32(quint8(buffer.at(0))) << 24)
            | (quint32(quint8(buffer.at(1))) << 16)
            | (quint32(quint8(buffer.at(2))) <<  8)
            |  quint32(quint8(buffer.at(3)));

        if (len == 0 || len > MAX_PAYLOAD) {
            // 长度字段显然不是我们写进去的 —— 说明从某个字节开始已经错位，
            // 继续往下猜只会越错越离。清空缓冲，让调用方断开重连。
            buffer.clear();
            return -1;
        }

        if (quint32(buffer.size()) < 4 + len)
            break;                       // 这一帧还没收全，留着等下次

        const QByteArray payload = buffer.mid(4, int(len));
        buffer.remove(0, 4 + int(len));  // 消费掉这一帧

        CarFrame f;
        // 长度字段可信 → 帧边界一定是对的，这一点由长度前缀保证。
        //
        // 但注意：【payload 内容是否正确，这一层校验不了】。
        // deserializeFrame 只能发现"字节数不够读满字段"（短包），
        // 发现不了"字节数够、但值是垃圾"（比如长度 44 但内容是随机字节 ——
        // 每个字段的读取都"合法"，只会读出一堆荒谬的数值）。
        // 要检测这种情况得在 payload 里加 CRC 或魔数+版本号，代价是每帧多几字节。
        // 对 TCP 来说没必要：TCP 自带 16 位校验和，位翻转基本不可能漏过来；
        // 而协议版本不一致的情况，会被上面的"短包也能读"逻辑优雅处理掉。
        // 真要做，就该做在 payload 里，而不是塞进这一层。
        if (deserializeFrame(payload, f)) {
            out.append(f);
            ++count;
        }
    }
    return count;
}

// 让 CarFrame 能跨线程通过信号槽传递（4-B 落库线程化要用）：
// 跨线程的队列连接必须把参数拷贝进队列，Qt 要求该类型已注册到元类型系统。
Q_DECLARE_METATYPE(CarFrame)

#endif // PROTOCOL_H
