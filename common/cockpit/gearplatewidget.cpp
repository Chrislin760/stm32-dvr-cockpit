#include "gearplatewidget.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRadioButton>
#include <QRadialGradient>
#include <QtMath>

GearPlateWidget::GearPlateWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pm = QPixmap(QStringLiteral(":/images/gear_plate.jpg"));
    setStyleSheet(QStringLiteral("background: transparent;"));
    setMinimumSize(180, 180);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
    setCursor(Qt::PointingHandCursor);
}

QSize GearPlateWidget::sizeHint() const        { return QSize(260, 260); }
QSize GearPlateWidget::minimumSizeHint() const { return QSize(180, 180); }

// 归一化坐标（相对"裁紧后的金属板"，左上角 0,0 / 右下角 1,1）
// 由 gear_plate.jpg 实测：槽位上端 y≈0.362、下端 y≈0.592、中间横槽 y≈0.474
// 再按 CROP_* 换算到裁剪后的坐标系。
QPointF GearPlateWidget::normPos(int code) const
{
    double x = 0.500, y = 0.474;            // N：中间横槽
    switch (code)
    {
    case 1: x = 0.335; y = 0.362; break;
    case 3: x = 0.500; y = 0.362; break;
    case 5: x = 0.660; y = 0.362; break;
    case 2: x = 0.335; y = 0.592; break;
    case 4: x = 0.500; y = 0.592; break;
    case 6: x = 0.660; y = 0.592; break;    // R
    case 0:
    default: break;
    }
    return QPointF((x - CROP_X0) / CROP_W, (y - CROP_Y0) / CROP_H);
}

void GearPlateWidget::bindRadio(QRadioButton *r, int gearCode)
{
    if (!r)
        return;
    m_radios.insert(gearCode, r);
    r->hide();                              // 用户不需要看见它，只要它 isChecked()

    connect(r, &QRadioButton::toggled, this, [this, r, gearCode](bool on) {
        if (!on)
            return;
        if (m_active == gearCode)
            return;
        m_active = gearCode;
        update();
        emit gearChanged(m_active);
    });

    if (r->isChecked())
        m_active = gearCode;
}

void GearPlateWidget::setActive(int gearCode)
{
    if (gearCode != 0 && gearCode != 1 && gearCode != 2 && gearCode != 3
        && gearCode != 4 && gearCode != 5 && gearCode != 6)
        gearCode = 0;

    if (m_active == gearCode)
        return;

    m_active = gearCode;

    if (QRadioButton *r = m_radios.value(gearCode, nullptr))
        r->setChecked(true);                // 反写回 radio，readState() 才能读到

    update();
}

void GearPlateWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF box(rect());
    const qreal  side = qMin(box.width(), box.height());
    if (side < 40.0)
        return;

    const QRectF dst(box.center().x() - side / 2.0,
                     box.center().y() - side / 2.0, side, side);

    // 只画金属板那块，圆角裁掉四角残留的底图背景
    QPainterPath clip;
    clip.addRoundedRect(dst, side * 0.075, side * 0.075);
    p.setClipPath(clip);

    if (!m_pm.isNull())
    {
        const QRectF src(m_pm.width()  * CROP_X0, m_pm.height() * CROP_Y0,
                         m_pm.width()  * CROP_W,  m_pm.height() * CROP_H);
        p.drawPixmap(dst, m_pm, src);
    }
    else
    {
        p.setPen(QPen(QColor(0x3A, 0x3C, 0x41), 1));
        p.setBrush(QColor(0x1E, 0x1F, 0x22));
        p.drawRoundedRect(dst.adjusted(1, 1, -1, -1), side * 0.07, side * 0.07);
    }
    p.setClipping(false);

    // ---------- 当前挡位红球 ----------
    const QPointF n = normPos(m_active);
    const QPointF pos(dst.left() + n.x() * dst.width(),
                      dst.top()  + n.y() * dst.height());

    const qreal R = side * 0.080;
    QRadialGradient glow(pos, R);
    glow.setColorAt(0.00, QColor(0xFF, 0x5A, 0x4A, 235));
    glow.setColorAt(0.35, QColor(0xE5, 0x35, 0x2B, 150));
    glow.setColorAt(1.00, QColor(0xE5, 0x35, 0x2B, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(glow);
    p.drawEllipse(pos, R, R);

    QRadialGradient core(pos, side * 0.022);
    core.setColorAt(0.00, QColor(0xFF, 0xFF, 0xFF));
    core.setColorAt(0.45, QColor(0xFF, 0x6B, 0x5E));
    core.setColorAt(1.00, QColor(0xE5, 0x35, 0x2B));
    p.setBrush(core);
    p.drawEllipse(pos, side * 0.022, side * 0.022);
}

void GearPlateWidget::mousePressEvent(QMouseEvent *e)
{
    const QRectF box(rect());
    const qreal  side = qMin(box.width(), box.height());
    if (side < 40.0)
        return;

    const QRectF dst(box.center().x() - side / 2.0,
                     box.center().y() - side / 2.0, side, side);

    const QPointF rel((e->position().x() - dst.left()) / dst.width(),
                      (e->position().y() - dst.top())  / dst.height());

    // 找最近的挡位球，超过 0.115 归一化距离就当没点中
    int    best  = m_active;
    double bestD = 1e9;
    const int codes[] = {0, 1, 2, 3, 4, 5, 6};
    for (int code : codes)
    {
        const QPointF d = normPos(code) - rel;
        const double dist = std::hypot(d.x(), d.y());
        if (dist < bestD) { bestD = dist; best = code; }
    }

    if (bestD <= 0.115)
    {
        setActive(best);
        emit gearChanged(best);
    }
    QWidget::mousePressEvent(e);
}
