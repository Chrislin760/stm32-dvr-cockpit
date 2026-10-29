#include "cockpitdial.h"

#include <QMouseEvent>
#include <QPainter>
#include <QRadialGradient>
#include <QLinearGradient>
#include <QWheelEvent>
#include <QtMath>

CockpitDial::CockpitDial(QWidget *parent)
    : QDial(parent)
{
    setStyleSheet(QStringLiteral("background: transparent;"));
    setNotchesVisible(false);          // 刻度自己画
    setWrapping(false);
    setCursor(Qt::PointingHandCursor);
    setMinimumSize(48, 48);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
}

QSize CockpitDial::sizeHint() const        { return QSize(64, 64); }
QSize CockpitDial::minimumSizeHint() const { return QSize(48, 48); }

double CockpitDial::angleOf(const QPointF &p) const
{
    const QPointF c = QRectF(rect()).center();
    return qRadiansToDegrees(std::atan2(p.y() - c.y(), p.x() - c.x()));
}

void CockpitDial::setFromPoint(const QPointF &p)
{
    // 极角 0 = 3 点。换成"相对 12 点、顺时针为正"的坐标系
    double t = angleOf(p) + 90.0;
    if (t > 180.0)  t -= 360.0;        // 归到 -180 ~ +180
    t = qBound(-135.0, t, 135.0);      // 底盘扫角只有 ±135，缺口区直接顶到端点

    const double ratio = (t + 135.0) / 270.0;
    setValue(minimum() + qRound(ratio * (maximum() - minimum())));
}

void CockpitDial::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF box(rect());
    const QPointF c = box.center();
    const qreal R = qMin(box.width(), box.height()) / 2.0 - 2.0;
    if (R < 14.0)
        return;

    // ---- 底盘：暗色圆盘 + 一圈明显的金属描边 ----
    // 小尺寸下画满刻度只会糊成一团，所以这里只保留"环 + 针 + 帽"三个元素
    QRadialGradient base(c, R);
    base.setColorAt(0.00, QColor(0x33, 0x36, 0x3C));
    base.setColorAt(0.70, QColor(0x1E, 0x20, 0x24));
    base.setColorAt(0.999, QColor(0x14, 0x15, 0x18));
    p.setPen(QPen(QColor(0x6A, 0x6E, 0x75), 1.6));   // 金属环
    p.setBrush(base);
    p.drawEllipse(c, R, R);

    // ---- 指针：相对 12 点，扫角 270° ----
    const int    range = maximum() - minimum();
    const double ratio = range > 0 ? double(value() - minimum()) / range : 0.0;
    const double t     = -135.0 + ratio * 270.0;          // 相对 12 点，顺时针为正
    const double qt    = qDegreesToRadians(t - 90.0);     // 换回 Qt 角度（0 = 3 点）

    const QPointF tip (c.x() + std::cos(qt) * R * 0.76,
                       c.y() + std::sin(qt) * R * 0.76);
    const QPointF root(c.x() + std::cos(qt) * R * 0.16,
                       c.y() + std::sin(qt) * R * 0.16);

    // 先画一层半透明粗线做发光，再画实线
    p.setPen(QPen(QColor(0xE5, 0x35, 0x2B, 90), R * 0.34,
                  Qt::SolidLine, Qt::RoundCap));
    p.drawLine(root, tip);
    p.setPen(QPen(QColor(0xFF, 0x3A, 0x2A), R * 0.15,
                  Qt::SolidLine, Qt::RoundCap));
    p.drawLine(root, tip);

    // ---- 中心金属帽 ----
    QRadialGradient hub(c, R * 0.24);
    hub.setColorAt(0.00, QColor(0x8A, 0x8D, 0x93));
    hub.setColorAt(0.55, QColor(0x3A, 0x3D, 0x43));
    hub.setColorAt(1.00, QColor(0x1A, 0x1B, 0x1E));
    p.setPen(QPen(QColor(0x55, 0x58, 0x5E), 1));
    p.setBrush(hub);
    p.drawEllipse(c, R * 0.24, R * 0.24);
}

void CockpitDial::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
    {
        QDial::mousePressEvent(e);
        return;
    }
    m_drag = true;
    setFromPoint(e->position());
    update();
    e->accept();
}

void CockpitDial::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_drag)
    {
        QDial::mouseMoveEvent(e);
        return;
    }
    setFromPoint(e->position());
    update();
    e->accept();
}

void CockpitDial::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && m_drag)
    {
        m_drag = false;
        update();
        e->accept();
        return;
    }
    QDial::mouseReleaseEvent(e);
}

void CockpitDial::wheelEvent(QWheelEvent *e)
{
    setValue(value() + (e->angleDelta().y() > 0 ? 5 : -5));
    e->accept();
}
