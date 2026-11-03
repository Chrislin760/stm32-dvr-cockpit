#include "boardlink.h"

#include <QStringList>
#include <QIODevice>
#include <QtGlobal>

BoardLink::BoardLink(QObject *parent)
    : QObject(parent)
{
    m_port = new QSerialPort(this);

    // 串口有新数据 → onReadyRead；串口报错 → onErrorOccurred
    connect(m_port, &QSerialPort::readyRead,
            this, &BoardLink::onReadyRead);
    connect(m_port, &QSerialPort::errorOccurred,
            this, &BoardLink::onErrorOccurred);
}
QStringList BoardLink::availablePortNames() const
{
    QStringList names;
    const QList<QSerialPortInfo> infos = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo &info : infos)
        names << info.portName();
    return names;
}
bool BoardLink::openPort(const QString &name)
{
    if (m_port->isOpen())
        m_port->close();

    m_port->setPortName(name);
    m_port->setBaudRate(QSerialPort::Baud115200); // 115200
    m_port->setDataBits(QSerialPort::Data8);      // 8 数据位
    m_port->setParity(QSerialPort::NoParity);      // 无校验
    m_port->setStopBits(QSerialPort::OneStop);    // 1 停止位
    m_port->setFlowControl(QSerialPort::NoFlowControl); // 无流控

    if (!m_port->open(QIODevice::ReadWrite))
        return false;

    m_rxBuffer.clear();
    return true;
}
void BoardLink::closePort()
{
    if (m_port->isOpen())
        m_port->close();
    m_rxBuffer.clear();
}

bool BoardLink::isOpen() const
{
    return m_port->isOpen();
}

QString BoardLink::portName() const
{
    return m_port->portName();
}
void BoardLink::onReadyRead()
{
    // 把这次读到的字节追加到缓冲里，再按 \n 逐行拆出来
    m_rxBuffer.append(m_port->readAll());

    while (true) {
        int idx = m_rxBuffer.indexOf('\n');
        if (idx < 0)
            break; // 缓冲里还凑不齐一行，等下一批数据

        QByteArray line = m_rxBuffer.left(idx);
        m_rxBuffer.remove(0, idx + 1);
        line.replace('\r', ""); // 行尾可能是 \r\n，去掉 \r

        BoardState state;
        if (parseLine(line, state))
            emit boardStateReady(state);
    }
}
bool BoardLink::parseLine(const QByteArray &line, BoardState &out)
{
    QString text = QString::fromLatin1(line).trimmed();
    if (text.isEmpty())
        return false;

    const QStringList parts = text.split(',');
    // 5 段 = 老固件（只有方向盘/油门/转向灯）
    // 7 段 = 新固件（末尾多了温度、倒车雷达）
    // 两种都得认：刷固件和换上位机从来不是同时发生的，中间必然有一段
    // 时间"新固件配老软件"或"老固件配新软件"，不兼容就会直接连不上。
    if (parts.size() != 5 && parts.size() != 7)
        return false;
    if (parts[0] != "B")
        return false;

    bool ok1 = false, ok2 = false, ok3 = false, ok4 = false;
    const int wheel = parts[1].toInt(&ok1);
    const int acc   = parts[2].toInt(&ok2);
    const int left  = parts[3].toInt(&ok3);
    const int right = parts[4].toInt(&ok4);
    if (!(ok1 && ok2 && ok3 && ok4))
        return false;

    out.wheel     = qBound(-180, wheel, 180);
    out.acc       = qBound(0, acc, 100);
    out.leftTurn  = (left  != 0);
    out.rightTurn = (right != 0);

    if (parts.size() == 7)
    {
        bool ok5 = false, ok6 = false;
        const int temp = parts[5].toInt(&ok5);
        const int ird  = parts[6].toInt(&ok6);
        if (!(ok5 && ok6))
            return false;

        out.tempX10   = qBound(-400, temp, 1250);   // -40.0℃ ~ 125.0℃ 之外当噪声
        out.irNear    = (ird != 0);
        out.hasSensor = true;
    }
    else
    {
        out.tempX10   = 0;
        out.irNear    = false;
        out.hasSensor = false;
    }

    return true;
}
void BoardLink::onErrorOccurred(QSerialPort::SerialPortError error)
{
    if (error == QSerialPort::NoError)
        return;

    // 拔出串口、设备不可用等错误：关掉串口并通知上层切回离线
    closePort();
    emit disconnected();
}

void BoardLink::sendDownlink(const CarFrame &f)
{
    if (!m_port || !m_port->isOpen())
        return;

    // P,left,right,low,high,brakeL,horn
    // 最后一个 horn 是后加的：固件端先按 6 段解析，失败再退回 5 段，
    // 所以就算板子里还是老固件，这一帧也不会被丢掉（老固件只看前 5 个）。
    QByteArray line = QString("P,%1,%2,%3,%4,%5,%6\r\n")
                          .arg(f.leftTurn   ? 1 : 0)
                          .arg(f.rightTurn  ? 1 : 0)
                          .arg(f.lowBeam    ? 1 : 0)
                          .arg(f.highBeam   ? 1 : 0)
                          .arg(f.brakeLight ? 1 : 0)
                          .arg(m_horn       ? 1 : 0)
                          .toLatin1();

    m_port->write(line);

}