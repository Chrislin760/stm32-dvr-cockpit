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
    if (parts.size() != 5)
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

    QByteArray line = QString("P,%1,%2,%3,%4,%5\r\n")
                          .arg(f.leftTurn   ? 1 : 0)
                          .arg(f.rightTurn  ? 1 : 0)
                          .arg(f.lowBeam    ? 1 : 0)
                          .arg(f.highBeam   ? 1 : 0)
                          .arg(f.brakeLight ? 1 : 0)
                          .toLatin1();

    m_port->write(line);

}