#include "steerwheelwidget.h"

#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

SteerWheelWidget::SteerWheelWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pm = QPixmap(QStringLiteral(":/images/wheel.jpg"));

    // theme.qss 里有一条全局 QWidget{background-color:...}，
    // 自定义绘图的控件必须自己声明透明，否则会画出一块方底把圆角糊掉
    setStyleSheet(QStringLiteral("background: transparent;"));

    setMinimumSize(240, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

QSize SteerWheelWidget::sizeHint() const      { return QSize(420, 420); }
QSize SteerWheelWidget::minimumSizeHint() const { return QSize(240, 240); }

void SteerWheelWidget::setAngle(int deg)
{
    deg = qBound(-180, deg, 180);
    if (deg == m_deg)
        return;
    m_deg = deg;
    update();
}

void SteerWheelWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF box = QRectF(rect());
    const QPointF c  = box.center();

    // 留 14px 给外圈金属环 + 12 点指针
    const qreal r = qMin(box.width(), box.height()) / 2.0 - 14.0;
    if (r < 20.0)
        return;

    // ---------- 1. 外圈金属环 ----------
    QRadialGradient ring(c, r + 14.0);
    ring.setColorAt(0.00, QColor(0x1A, 0x1B, 0x1E));
    ring.setColorAt(0.86, QColor(0x1A, 0x1B, 0x1E));
    ring.setColorAt(0.94, QColor(0x4A, 0x4D, 0x53));
    ring.setColorAt(1.00, QColor(0x14, 0x15, 0x18));
    p.setPen(Qt::NoPen);
    p.setBrush(ring);
    p.drawEllipse(c, r + 14.0, r + 14.0);

    // ---------- 2. 贴图（圆形裁剪 + 旋转） ----------
    QPainterPath clip;
    clip.addEllipse(c, r, r);

    p.save();
    p.setClipPath(clip);                 // 裁剪用固定圆，必须在 translate 之前设
    p.translate(c);
    p.rotate(m_deg * VISUAL_RATIO);

    if (!m_pm.isNull())
    {
        // 把"图里那个圆"放大到正好等于控件半径 r
        const qreal side = 2.0 * r / IMG_WHEEL_DIA;
        const QRectF dst(-IMG_CX * side, -IMG_CY * side, side, side);
        p.drawPixmap(dst, m_pm, QRectF(m_pm.rect()));
    }
    else
    {
        drawFallback(p, r);
    }
    p.restore();

    // ---------- 3. 12 点回正标（固定不转） ----------
    QPolygonF mark;
    mark << QPointF(c.x() - r * 0.055, c.y() - r - 13.0)
         << QPointF(c.x() + r * 0.055, c.y() - r - 13.0)
         << QPointF(c.x(),              c.y() - r + 6.0);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xE5, 0x35, 0x2B));
    p.drawPolygon(mark);
}

void SteerWheelWidget::drawFallback(QPainter &p, qreal r)
{
    // 图片丢了也别白屏：画个三辐条方向盘占位
    QPen pen(QColor(0x3A, 0x3C, 0x41), r * 0.09);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(0, 0), r * 0.88, r * 0.88);

    p.setPen(QPen(QColor(0x4A, 0x4D, 0x53), r * 0.07, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(QPointF(-r * 0.88, 0), QPointF(r * 0.88, 0));
    p.drawLine(QPointF(0, 0), QPointF(0, r * 0.88));
    p.setBrush(QColor(0x2C, 0x2E, 0x33));
    p.setPen(Qt::NoPen);
    p.drawEllipse(QPointF(0, 0), r * 0.22, r * 0.22);
}
