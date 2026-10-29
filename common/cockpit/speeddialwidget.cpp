#include "speeddialwidget.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QLinearGradient>
#include <QtMath>

SpeedDialWidget::SpeedDialWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pm = QPixmap(QStringLiteral(":/images/speed_dial.jpg"));
    setStyleSheet(QStringLiteral("background: transparent;"));
    setMinimumSize(180, 180);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

QSize SpeedDialWidget::sizeHint() const        { return QSize(300, 300); }
QSize SpeedDialWidget::minimumSizeHint() const { return QSize(180, 180); }

void SpeedDialWidget::setSpeed(double kmh)
{
    kmh = qBound(0.0, kmh, m_maxKmh);
    if (qFuzzyCompare(kmh + 1.0, m_speed + 1.0))
        return;
    m_speed = kmh;
    update();
}

void SpeedDialWidget::setMaxKmh(double v)
{
    if (v > 1.0) { m_maxKmh = v; update(); }
}

void SpeedDialWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const QRectF  box = QRectF(rect());
    const QPointF c   = box.center();
    const qreal   r   = qMin(box.width(), box.height()) / 2.0 - 2.0;
    if (r < 40.0)
        return;

    // ---------- 1. 底图 ----------
    QPainterPath clip;
    clip.addEllipse(c, r, r);
    p.setClipPath(clip);

    if (!m_pm.isNull())
    {
        const qreal side = 2.0 * r / IMG_DIAL_DIA;
        const QRectF dst(c.x() - IMG_CX * side, c.y() - IMG_CY * side, side, side);
        p.drawPixmap(dst, m_pm, QRectF(m_pm.rect()));
    }
    else
    {
        p.translate(c);
        drawFallback(p, r);
        p.translate(-c.x(), -c.y());
    }
    p.setClipping(false);

    // ---------- 2. 指针 ----------
    const double ratio = m_speed / m_maxKmh;
    const double ang   = START_DEG + ratio * SWEEP_DEG;

    p.save();
    p.translate(c);
    p.rotate(ang);

    QLinearGradient ng(0, 0, r * 0.80, 0);
    ng.setColorAt(0.00, QColor(0x8A, 0x16, 0x0F, 190));
    ng.setColorAt(0.35, QColor(0xE5, 0x35, 0x2B, 230));
    ng.setColorAt(0.92, QColor(0xFF, 0x4A, 0x3A, 255));
    ng.setColorAt(1.00, QColor(0xFF, 0xD8, 0xD2, 255));

    QPolygonF needle;
    needle << QPointF(r * 0.16, -r * 0.035)
           << QPointF(r * 0.80, -r * 0.008)
           << QPointF(r * 0.80,  r * 0.008)
           << QPointF(r * 0.16,  r * 0.035);
    p.setPen(Qt::NoPen);
    p.setBrush(ng);
    p.drawPolygon(needle);
    p.restore();

    // ---------- 3. 中央轮毂（盖住指针根部） ----------
    QRadialGradient hub(c, r * 0.115);
    hub.setColorAt(0.00, QColor(0x0E, 0x0F, 0x11));
    hub.setColorAt(0.72, QColor(0x1A, 0x1B, 0x1E));
    hub.setColorAt(0.90, QColor(0x6E, 0x72, 0x78));
    hub.setColorAt(1.00, QColor(0x14, 0x15, 0x18));
    p.setPen(Qt::NoPen);
    p.setBrush(hub);
    p.drawEllipse(c, r * 0.115, r * 0.115);

    // ---------- 4. 中央红色数字 ----------
    const QString txt = QString::number(qRound(m_speed));

    QFont f = font();
    f.setFamily(QStringLiteral("Consolas"));
    f.setBold(true);
    f.setPixelSize(qMax(18, int(r * 0.40)));
    p.setFont(f);

    QRectF numRect(c.x() - r * 0.62, c.y() - r * 0.30, r * 1.24, r * 0.52);

    // 外发光：同一段文字用半透明红色多画两遍，比 QGraphicsDropShadowEffect 便宜
    p.setPen(QColor(0xE5, 0x35, 0x2B, 60));
    p.drawText(numRect.adjusted(-2, -2, 2, 2), Qt::AlignCenter, txt);
    p.setPen(QColor(0xE5, 0x35, 0x2B, 110));
    p.drawText(numRect.adjusted(-1, -1, 1, 1), Qt::AlignCenter, txt);
    p.setPen(QColor(0xFF, 0x3A, 0x2A));
    p.drawText(numRect, Qt::AlignCenter, txt);

    f.setBold(false);
    f.setPixelSize(qMax(9, int(r * 0.115)));
    p.setFont(f);
    p.setPen(QColor(0xB9, 0xBC, 0xC2));
    p.drawText(QRectF(c.x() - r * 0.62, c.y() + r * 0.20, r * 1.24, r * 0.20),
               Qt::AlignCenter, QStringLiteral("km/h"));
}

void SpeedDialWidget::drawFallback(QPainter &p, qreal r)
{
    p.setPen(QPen(QColor(0x3A, 0x3C, 0x41), 2));
    p.setBrush(QColor(0x14, 0x15, 0x18));
    p.drawEllipse(QPointF(0, 0), r * 0.95, r * 0.95);
    p.drawEllipse(QPointF(0, 0), r * 0.72, r * 0.72);
}
