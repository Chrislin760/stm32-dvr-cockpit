#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <QtGlobal>
#include <QByteArray>
#include <QDataStream>
#include <QIODevice>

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

#endif // PROTOCOL_H
