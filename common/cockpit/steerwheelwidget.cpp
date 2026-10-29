#include "steerwheelwidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QWheelEvent>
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
    setCursor(Qt::OpenHandCursor);          // 提示"这玩意儿能拖"
    setToolTip(QStringLiteral("按住方向盘拖动即可转向；滚轮微调；双击回正"));
}

QSize SteerWheelWidget::sizeHint() const        { return QSize(420, 420); }
QSize SteerWheelWidget::minimumSizeHint() const { return QSize(240, 240); }

qreal SteerWheelWidget::wheelRadius() const
{
    return qMin(width(), height()) / 2.0 - 14.0;
}

void SteerWheelWidget::setAngle(int deg)
{
    deg = qBound(-180, deg, 180);
    if (deg == m_deg)
        return;
    m_deg = deg;
    update();
}

void SteerWheelWidget::applyDeg(int deg)
{
    deg = qBound(-180, deg, 180);
    if (deg == m_deg)
        return;
    m_deg = deg;
    update();
    emit angleChanged(m_deg);
}

// 鼠标相对圆心的极角，-180 ~ +180（0 = 3 点方向，顺时针为正，跟 QPainter::rotate 一致）
double SteerWheelWidget::pointerAngle(const QPointF &p) const
{
    const QPointF c = QRectF(rect()).center();
    return qRadiansToDegrees(std::atan2(p.y() - c.y(), p.x() - c.x()));
}

void SteerWheelWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF box = QRectF(rect());
    const QPointF c  = box.center();

    // 留 14px 给外圈金属环 + 12 点指针
    const qreal r = wheelRadius();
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

    // ---------- 4. 拖动时高亮一圈，给点反馈 ----------
    if (m_dragging)
    {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0xE5, 0x35, 0x2B, 150), 2));
        p.drawEllipse(c, r + 6.0, r + 6.0);
    }
}

// ------------------------------------------------------------------
//  拖动：按住方向盘 → 按鼠标极角增量改角度
// ------------------------------------------------------------------

void SteerWheelWidget::mousePressEvent(QMouseEvent *e)
{
    if (e->button() != Qt::LeftButton)
    {
        QWidget::mousePressEvent(e);
        return;
    }

    // 只有点在大圆内才算拖方向盘，点四角不抢事件
    const QPointF c   = QRectF(rect()).center();
    const QPointF d   = e->position() - c;
    if (std::hypot(d.x(), d.y()) > qMin(width(), height()) / 2.0)
    {
        e->ignore();
        return;
    }

    m_dragging  = true;
    m_lastAngle = pointerAngle(e->position());
    m_accum     = 0.0;
    m_pressDeg  = m_deg;
    setCursor(Qt::ClosedHandCursor);
    update();
    e->accept();
}

void SteerWheelWidget::mouseMoveEvent(QMouseEvent *e)
{
    if (!m_dragging)
    {
        QWidget::mouseMoveEvent(e);
        return;
    }

    const double cur = pointerAngle(e->position());
    double delta = cur - m_lastAngle;

    // 跨过 ±180° 边界时把增量掰回来，否则会突然跳一整圈
    if (delta >  180.0) delta -= 360.0;
    if (delta < -180.0) delta += 360.0;

    m_lastAngle = cur;
    m_accum    += delta;

    // 视觉跟手：鼠标转过 m_accum 度，内部角只变 m_accum / VISUAL_RATIO
    applyDeg(qRound(m_pressDeg + m_accum / VISUAL_RATIO));
    e->accept();
}

void SteerWheelWidget::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && m_dragging)
    {
        m_dragging = false;
        setCursor(Qt::OpenHandCursor);
        update();
        emit dragFinished(m_deg);
        e->accept();
        return;
    }
    QWidget::mouseReleaseEvent(e);
}

void SteerWheelWidget::mouseDoubleClickEvent(QMouseEvent *e)
{
    // 双击 = 回正，比去点按钮快
    if (e->button() == Qt::LeftButton && m_dragging)
    {
        applyDeg(0);
        emit dragFinished(m_deg);
        e->accept();
        return;
    }
    QWidget::mouseDoubleClickEvent(e);
}

void SteerWheelWidget::wheelEvent(QWheelEvent *e)
{
    const int step = e->angleDelta().y() > 0 ? 5 : -5;
    applyDeg(m_deg + step);
    e->accept();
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
