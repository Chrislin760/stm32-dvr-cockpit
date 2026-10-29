#ifndef PROTOCOL_H
#define PROTOCOL_H

#include <QtGlobal>
#include <QByteArray>
#include <QDataStream>
#include <QIODevice>

// 一帧车辆数据（对应服务器表格的11列）
struct CarFrame {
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
};

// 结构体 -> QByteArray（发的时候用）
inline QByteArray serializeFrame(const CarFrame &f)
{
    QByteArray buf;
    QDataStream ds(&buf, QIODevice::WriteOnly);
    ds.setFloatingPointPrecision(QDataStream::SinglePrecision);
    ds << f.speed << f.acc << f.brake << f.clutch << f.gear << f.wheel
       << f.leftTurn << f.rightTurn << f.brakeLight << f.lowBeam << f.highBeam;
    return buf;
}

// QByteArray -> 结构体（收的时候用）
inline bool deserializeFrame(const QByteArray &buf, CarFrame &f)
{
    QDataStream ds(buf);
    ds.setFloatingPointPrecision(QDataStream::SinglePrecision);
    ds >> f.speed >> f.acc >> f.brake >> f.clutch >> f.gear >> f.wheel
       >> f.leftTurn >> f.rightTurn >> f.brakeLight >> f.lowBeam >> f.highBeam;
    return ds.status() == QDataStream::Ok;
}

const quint16 GAME_PORT = 10086;

#endif // PROTOCOL_H
