#include "speeddialwidget.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

SpeedDialWidget::SpeedDialWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pm = QPixmap(QStringLiteral(":/images/speed_dial.jpg"));
    setStyleSheet(QStringLiteral("background: transparent;"));
    setMinimumSize(180, 180);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);

    // 4-F：指针惯性动画，≈30Hz。懒启动——setSpeed 时才 start，
    // onAnimTick 追上目标后 stop，平时不空转省 CPU。
    m_anim.setInterval(33);
    connect(&m_anim, &QTimer::timeout, this, &SpeedDialWidget::onAnimTick);
}

QSize SpeedDialWidget::sizeHint() const        { return QSize(300, 300); }
QSize SpeedDialWidget::minimumSizeHint() const { return QSize(180, 180); }

void SpeedDialWidget::setSpeed(double kmh)
{
    kmh = qBound(0.0, kmh, m_maxKmh);
    // 4-F：只更新目标值，指针的实际位置由 onAnimTick 低通追赶。
    // 不做 qFuzzyCompare 提前返回：即使 target 没变，disp 可能还在追，
    // 但那种情况 timer 已经在跑、自己会停，这里不用管。
    m_target = kmh;
    if (!m_anim.isActive())
        m_anim.start();
}

void SpeedDialWidget::onAnimTick()
{
    const double delta = m_target - m_dispSpeed;
    // 收敛判据：剩余差距 < 0.05 km/h（比半个刻度还小）就认为到位，
    // 对齐到 target 后停表。否则每帧吃掉 30% 的差距（指数衰减），
    // 30Hz 下大约 0.8~1.2s 走完 0→240 全程，小变化（±10）约 200ms。
    if (qAbs(delta) < 0.05) {
        m_dispSpeed = m_target;
        m_anim.stop();
        return;
    }
    m_dispSpeed += delta * 0.30;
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
    // 4-F：角度用 m_dispSpeed（低通后的显示值），不是 m_target。
    // 所以急刹时指针会"滑"下去而不是瞬切，有机械表针的重量感。
    const double ratio = m_dispSpeed / m_maxKmh;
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

    // ---------- 4. 中央读数：不画 ----------
    // 底图 speed_dial.jpg 自带 "km/h" 和 AMG 标，指针负责"指示"，
    // 精确到小数点后一位的数字由表盘下方那行文字（ui->speedLabel）给。
    //
    // 原来这里画了一个 r*0.40 的大红数字 + 一行代码画的 "km/h"，两个问题：
    //   · 大数字把整个表盘的视觉重心抢走了，指针反而成了配角；
    //   · 那行 "km/h" 和底图自带的 "km/h" 上下叠着，表盘上出现两个 km/h。
    // 所以这一整段删掉，只留：底图 + 指针 + 中央轮毂。
    // （要恢复的话看 git 历史，这段是纯绘制代码，删了不影响任何数据流。）
}

void SpeedDialWidget::drawFallback(QPainter &p, qreal r)
{
    p.setPen(QPen(QColor(0x3A, 0x3C, 0x41), 2));
    p.setBrush(QColor(0x14, 0x15, 0x18));
    p.drawEllipse(QPointF(0, 0), r * 0.95, r * 0.95);
    p.drawEllipse(QPointF(0, 0), r * 0.72, r * 0.72);
}
