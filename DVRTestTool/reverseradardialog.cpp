#include "reverseradardialog.h"
#include "themehelper.h"

#include <QCheckBox>
#include <QFontMetrics>
#include <QHideEvent>
#include <QIcon>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QShowEvent>
#include <QTimer>
#include <cmath>

/* ==================================================================
 *  配色 / 版面常量
 * ================================================================== */
namespace {

const QColor kBg      ("#141619");
const QColor kEdge    ("#262A31");
const QColor kText    ("#E9EBED");
const QColor kTextDim ("#6E7178");
const QColor kGreen   ("#33D17A");
const QColor kAmber   ("#F5C542");
const QColor kRed     ("#FF3A2A");
const QColor kGuide   ("#FFD23F");   // 倒车辅助轨迹线的亮黄

constexpr int kHeaderH = 54;         // 顶栏（标题 + 三颗数据胶囊）
constexpr int kFooterH = 44;         // 底栏（勾选框 + 提示）

// 统一字体入口。显式指定雅黑，缺字时 Qt 会自己做字形回退（emoji 就靠这个）。
QFont uiFont(int px, bool bold = false, int spacing = 0)
{
    QFont f(QStringLiteral("Microsoft YaHei UI"));
    f.setPixelSize(px);
    f.setBold(bold);
    if (spacing != 0)
        f.setLetterSpacing(QFont::AbsoluteSpacing, spacing);
    return f;
}

/**
 * 顶栏的数据胶囊：左边灰色小标题、右边彩色读数。
 *
 * 为什么不做成 QLabel：三颗胶囊要跟着窗口宽度右对齐、还要按最长的
 * "123.4 km/h" 自动定宽，用控件得算 sizeHint + 手动 move，反而更啰嗦；
 * 这里整个窗口本来就是自绘的，画两段文字更直接。
 */
void drawChip(QPainter &p, const QRectF &r,
              const QString &cap, const QString &val, const QColor &valColor)
{
    QPainterPath path;
    path.addRoundedRect(r, 8, 8);
    p.fillPath(path, QColor("#16181C"));
    p.setPen(QPen(QColor("#2A2E35"), 1));
    p.drawPath(path);

    p.setFont(uiFont(10));
    p.setPen(kTextDim);
    p.drawText(r.adjusted(10, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter, cap);

    p.setFont(uiFont(14, true));
    p.setPen(valColor);
    p.drawText(r.adjusted(38, 0, -10, 0), Qt::AlignRight | Qt::AlignVCenter, val);
}

} // namespace

/* ==================================================================
 *  构造
 * ================================================================== */

ReverseRadarDialog::ReverseRadarDialog(QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("ReverseRadarDialog"));
    setWindowTitle(QStringLiteral("🅿️ 倒车雷达影像"));
    setWindowIcon(QIcon(QStringLiteral(":/images/app_icon.jpg")));

    // 和车身面板 / 音乐播放器一样：非模态，显示时主窗口照常能开。
    setModal(false);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    resize(1000, 600);
    setMinimumSize(920, 560);

    // 子窗口不继承主窗口 QSS，不套一次会弹成白底。
    applyTheme(this);

    m_autoCheck = new QCheckBox(QStringLiteral("挂 R 挡自动弹出 / 关闭"), this);
    m_autoCheck->setObjectName(QStringLiteral("reverseAutoCheck"));
    m_autoCheck->setChecked(true);
    m_autoCheck->setCursor(Qt::PointingHandCursor);
    m_autoCheck->setToolTip(QStringLiteral(
        "勾选后：切入 R 挡自动弹出本窗口，离开 R 挡自动收起。\n"
        "手动点「打开倒车雷达影像」打开的窗口不受 R 挡影响。"));

    // 呼吸/闪烁动画：只有在红外告警时才跑，平时完全不占 CPU。
    // 33ms ≈ 30fps，比 10Hz 的数据刷新细，肉眼看不到台阶。
    m_animTimer = new QTimer(this);
    m_animTimer->setInterval(33);
    connect(m_animTimer, &QTimer::timeout, this, &ReverseRadarDialog::onAnimTick);
}

/* ==================================================================
 *  数据入口
 * ================================================================== */

void ReverseRadarDialog::syncState(int gear, double speedKmh, int wheelDeg,
                                   bool radarNear, bool sensorOnline)
{
    // 传感器掉线时不能沿用上一次的"安全"结论 —— 那是假的。
    // 统一按"未知"处理：扇形压暗、文字显示 "--"。
    const bool near = sensorOnline && radarNear;

    const bool changed = (near != m_near);

    m_gear         = gear;
    m_speed        = speedKmh;
    m_wheel        = qBound(-180, wheelDeg, 180);
    m_near         = near;
    m_sensorOnline = sensorOnline;

    if (changed)
    {
        // 告警呼吸只在"窗口看得见"的时候跑 —— 隐藏状态下 30fps 重绘是纯浪费
        if (m_near && isVisible())
        {
            m_phase = 0.0;
            m_animTimer->start();
        }
        else
        {
            m_animTimer->stop();
        }
    }

    update();
}

bool ReverseRadarDialog::autoShowOnR() const
{
    return m_autoCheck && m_autoCheck->isChecked();
}

void ReverseRadarDialog::onAnimTick()
{
    // 2π / 36 ≈ 0.175 —— 一格走 1/36 圈，30fps 下大约 1.2 秒一次呼吸
    m_phase += 0.175;
    if (m_phase > 6.2831853)
        m_phase -= 6.2831853;
    update();
}

/* ==================================================================
 *  事件
 * ================================================================== */

void ReverseRadarDialog::resizeEvent(QResizeEvent *e)
{
    QDialog::resizeEvent(e);

    // 勾选框放在底栏里。窗口里其余部分都是自绘的，只有它需要一个真控件
    // （QCheckBox 自带三态绘制 + 键盘空格），这里手工摆位比塞布局更好控。
    if (m_autoCheck)
    {
        const QSize hint = m_autoCheck->sizeHint();
        m_autoCheck->setGeometry(22,
                                 height() - kFooterH + (kFooterH - hint.height()) / 2,
                                 qMin(hint.width(), width() / 2),
                                 hint.height());
    }
}

void ReverseRadarDialog::showEvent(QShowEvent *e)
{
    QDialog::showEvent(e);

    // 窗口在"已经处于告警态"时被打开（比如按住 R 挡时雷达已经贴上了），
    // syncState 里那条"状态翻转才启动动画"的分支不会触发，这里补一次。
    if (m_near && !m_animTimer->isActive())
    {
        m_phase = 0.0;
        m_animTimer->start();
    }
}

void ReverseRadarDialog::hideEvent(QHideEvent *e)
{
    QDialog::hideEvent(e);

    // 停掉动画 —— 窗口都看不见了还在 30fps 重绘就是纯浪费。
    m_animTimer->stop();
    m_phase = 0.0;

    // 通知主窗口："这次是你自己关掉的"，好让它把"由 R 挡拉起"的标记清掉，
    // 否则下次离开 R 挡会对着一个已经关掉的窗口再 hide() 一次。
    emit dialogHidden();
}

/* ==================================================================
 *  绘制总入口
 * ================================================================== */

void ReverseRadarDialog::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    p.fillRect(rect(), kBg);

    drawHeader(p);

    const qreal top    = kHeaderH;
    const qreal bottom = height() - kFooterH;
    const qreal bodyH  = bottom - top;

    // 左右 6.15 : 3.85 —— 摄像头画面是主视区，声呐图是佐证，不能平分
    const qreal margin = 16.0;
    const qreal leftW  = (width() - margin * 3) * 0.615;

    const QRectF camRect(margin, top + 4, leftW, bodyH - 12);
    const QRectF radRect(camRect.right() + margin, top + 4,
                         width() - margin - (camRect.right() + margin), bodyH - 12);

    drawCamera(p, camRect);
    drawRadar(p, radRect);

    // 底栏右侧的说明文字
    p.setFont(uiFont(10));
    p.setPen(kTextDim);
    p.drawText(QRectF(0, bottom, width() - 22, kFooterH),
               Qt::AlignRight | Qt::AlignVCenter,
               QStringLiteral("数据源：主控台 10 Hz 实时同步 · 轨迹线随方向盘转角弯曲"));
}

void ReverseRadarDialog::drawHeader(QPainter &p)
{
    // 顶部一道渐隐红边，和主界面入口按钮的"红色顶边高光"是同一个语汇
    QLinearGradient lg(0, 0, width(), 0);
    lg.setColorAt(0.0, QColor("#E5352B"));
    lg.setColorAt(0.28, QColor(229, 53, 43, 110));
    lg.setColorAt(1.0, QColor(229, 53, 43, 0));
    p.fillRect(QRectF(0, 0, width(), 2), lg);

    const QString title = QStringLiteral("🅿️ 倒车雷达影像");
    p.setFont(uiFont(19, true, 1));
    p.setPen(kText);
    p.drawText(QRectF(22, 0, 460, kHeaderH), Qt::AlignLeft | Qt::AlignVCenter, title);

    // 副标题紧跟在标题后面，用文字宽度定位，不猜固定偏移
    const QFontMetrics fmTitle(p.font());
    p.setFont(uiFont(9, false, 2));
    p.setPen(kTextDim);
    p.drawText(QRectF(22 + fmTitle.horizontalAdvance(title) + 12, 4, 260, kHeaderH - 4),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("REVERSE RADAR & CAMERA"));

    // ---- 右上角三颗胶囊：挡位 / 车速 / 转角 ----
    struct ChipDef { QString cap; QString val; QColor col; int w; };

    const ChipDef chips[3] = {
        { QStringLiteral("挡位"), gearText(m_gear), gearColor(m_gear), 84 },
        { QStringLiteral("车速"), QStringLiteral("%1 km/h").arg(qAbs(m_speed), 0, 'f', 1),
          m_gear == 6 ? QColor("#FF7A6E") : kText, 128 },
        { QStringLiteral("转角"), QStringLiteral("%1°").arg(m_wheel), kGuide, 92 },
    };

    const qreal gap = 8.0;
    qreal total = gap * 2;
    for (const ChipDef &c : chips)
        total += c.w;

    qreal x = width() - 22 - total;
    for (const ChipDef &c : chips)
    {
        drawChip(p, QRectF(x, (kHeaderH - 32) / 2.0, c.w, 32), c.cap, c.val, c.col);
        x += c.w + gap;
    }
}

/* ==================================================================
 *  左：车尾广角摄像头
 * ================================================================== */

void ReverseRadarDialog::drawCamera(QPainter &p, const QRectF &r)
{
    const qreal horizon = r.top() + r.height() * 0.40;

    p.save();
    QPainterPath clip;
    clip.addRoundedRect(r, 12, 12);
    p.setClipPath(clip);

    // 天/远处
    QLinearGradient sky(r.topLeft(), QPointF(r.left(), horizon));
    sky.setColorAt(0.0, QColor("#07090B"));
    sky.setColorAt(1.0, QColor("#161A21"));
    p.fillRect(QRectF(r.left(), r.top(), r.width(), horizon - r.top()), sky);

    // 地面
    QLinearGradient gnd(QPointF(0, horizon), QPointF(0, r.bottom()));
    gnd.setColorAt(0.0, QColor("#1A1E24"));
    gnd.setColorAt(0.55, QColor("#13161B"));
    gnd.setColorAt(1.0, QColor("#090A0C"));
    p.fillRect(QRectF(r.left(), horizon, r.width(), r.bottom() - horizon), gnd);

    // 地平线：一道很淡的冷光，把"远处"和"地面"分开
    QLinearGradient hz(0, horizon - 12, 0, horizon + 12);
    hz.setColorAt(0.0, QColor(120, 150, 190, 0));
    hz.setColorAt(0.5, QColor(120, 150, 190, 40));
    hz.setColorAt(1.0, QColor(120, 150, 190, 0));
    p.fillRect(QRectF(r.left(), horizon - 12, r.width(), 24), hz);

    drawPerspectiveGrid(p, r, horizon);
    // 顺序很关键：标尺是被"压"在底下的地面标记，轨迹线才是主角。
    // 反过来的话，黄绿红三条线会横穿辅助线，看着像画错了。
    drawDistanceScale(p, r, horizon);
    drawGuideLines(p, r, horizon);

    // 车尾保险杠 —— 给画面一个"摄像头装在车尾"的落脚点
    const qreal bh = 30;
    const QRectF bump(r.left(), r.bottom() - bh + 6, r.width(), bh);
    QLinearGradient bg(bump.topLeft(), bump.bottomLeft());
    bg.setColorAt(0.0, QColor(30, 33, 39));
    bg.setColorAt(1.0, QColor(8, 9, 11));
    p.fillRect(bump, bg);
    p.setPen(QPen(QColor(90, 98, 110, 130), 1));
    p.drawLine(QPointF(r.left(), bump.top()), QPointF(r.right(), bump.top()));

    // 画面角标
    p.setFont(uiFont(9, false, 1));
    p.setPen(QColor(140, 150, 165, 150));
    p.drawText(QRectF(r.left() + 14, r.top() + 10, r.width() - 28, 14),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("REAR CAM · 170° WIDE"));

    // 告警时画面上叠一条红色提示条
    if (m_near)
    {
        const qreal k = 0.45 + 0.55 * std::fabs(std::sin(m_phase));
        const QString warn = QStringLiteral("⚠ 障碍物过近");
        p.setFont(uiFont(13, true, 1));
        const QFontMetrics fm(p.font());
        const qreal tw = fm.horizontalAdvance(warn) + 28;
        const QRectF tag(r.center().x() - tw / 2, r.top() + 34, tw, 28);

        QPainterPath tp;
        tp.addRoundedRect(tag, 14, 14);
        p.fillPath(tp, QColor(255, 58, 42, int(52 + 90 * k)));
        p.setPen(QPen(QColor(255, 90, 78, int(150 + 100 * k)), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(tp);

        p.setPen(QColor(255, 220, 215));
        p.drawText(tag, Qt::AlignCenter, warn);
    }

    p.restore();   // 到这里为止都在圆角裁剪里

    // 边框放在裁剪外面画，否则 1px 的描边会被裁掉一半
    if (m_near)
    {
        const qreal k = 0.45 + 0.55 * std::fabs(std::sin(m_phase));

        // 外发光 + 实边，两层叠出"呼吸"的观感
        p.setBrush(Qt::NoBrush);
        QPen glow(QColor(255, 58, 42, int(45 + 55 * k)));
        glow.setWidthF(9);
        p.setPen(glow);
        p.drawRoundedRect(r.adjusted(4, 4, -4, -4), 12, 12);

        QPen edge(QColor(255, 70, 58, int(170 + 85 * k)));
        edge.setWidthF(2.4);
        p.setPen(edge);
        p.drawRoundedRect(r.adjusted(1, 1, -1, -1), 12, 12);
    }
    else
    {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(kEdge, 1));
        p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    }
}

void ReverseRadarDialog::drawPerspectiveGrid(QPainter &p, const QRectF &r, qreal horizon)
{
    const qreal cx      = r.center().x();
    const qreal groundH = r.bottom() - horizon;

    p.save();

    // 纵向：全部收束到灭点，模拟车尾正对的一条直路
    p.setPen(QPen(QColor(120, 140, 165, 42), 1));
    for (int i = -6; i <= 6; ++i)
    {
        const qreal xb = cx + i * (r.width() / 5.2);
        p.drawLine(QPointF(cx, horizon), QPointF(xb, r.bottom()));
    }

    // 横向：间距按 t² 递增。等间距会画成"梯子"，只有越靠近画面底部越疏，
    // 才是人眼看到的透视地面。
    for (int k = 1; k <= 9; ++k)
    {
        const qreal t = k / 9.0;
        const qreal y = horizon + groundH * t * t;
        QPen pen(QColor(120, 140, 165, int(16 + 36 * t)));
        pen.setWidthF(k == 9 ? 1.4 : 1.0);
        p.setPen(pen);
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }

    p.restore();
}

void ReverseRadarDialog::drawDistanceScale(QPainter &p, const QRectF &r, qreal horizon)
{
    const qreal groundH = r.bottom() - horizon;

    const QColor col[3]  = { kGreen, kAmber, kRed };
    const QString label[3] = { QStringLiteral("1.5 m  安全"),
                               QStringLiteral("0.8 m  注意"),
                               QStringLiteral("0.3 m  危险") };

    p.save();
    for (int i = 0; i < 3; ++i)
    {
        const qreal y = horizon + groundH * ZONE_T[i] * ZONE_T[i];

        // 一条横向光带（中间实、两端淡），比纯线条更"穿透"画面
        QColor c = col[i];
        QLinearGradient band(0, y - 8, 0, y + 8);
        c.setAlpha(0);   band.setColorAt(0.0, c);
        c.setAlpha(42);  band.setColorAt(0.5, c);
        c.setAlpha(0);   band.setColorAt(1.0, c);
        p.fillRect(QRectF(r.left(), y - 8, r.width(), 16), band);

        QColor lc = col[i];
        lc.setAlpha(190);
        p.setPen(QPen(lc, 1.6));
        p.drawLine(QPointF(r.left() + 12, y), QPointF(r.right() - 12, y));

        p.setFont(uiFont(9, true, 1));
        p.setPen(col[i]);
        p.drawText(QRectF(r.left() + 14, y - 18, 120, 15),
                   Qt::AlignLeft | Qt::AlignVCenter, label[i]);
    }
    p.restore();
}

void ReverseRadarDialog::drawGuideLines(QPainter &p, const QRectF &r, qreal horizon)
{
    const qreal cx    = r.center().x();
    const qreal yNear = r.bottom() - 42;                        // 车尾保险杠上沿
    const qreal yFar  = horizon + (r.bottom() - horizon) * 0.12; // 远端
    const qreal span  = yNear - yFar;

    /* 转角 → 远端横向偏移
     *
     * 用 sin 而不是线性映射：小角度时偏得细、满舵时收敛在画面内，
     * 观感和真车倒车影像一致。0.42 是把 sin(90°)=1 时的偏移量定在
     * 画面宽度的 42% —— 再大两条线就甩出画面了。
     */
    const qreal deg = qBound(-180.0, static_cast<double>(m_wheel), 180.0);
    const qreal dx  = std::sin(deg * 3.14159265358979 / 180.0) * r.width() * 0.42;

    const qreal halfNear = r.width() * 0.155;   // 车尾处两条线的半间距
    const qreal halfFar  = r.width() * 0.050;   // 远端收窄，制造纵深

    QPainterPath left, right;
    for (int s = -1; s <= 1; s += 2)
    {
        const QPointF a(cx + s * halfNear, yNear);
        const QPointF b(cx + dx + s * halfFar, yFar);

        /* 二次贝塞尔的控制点：横向只走 45%（曲线才"柔"），
         * 纵向落在 55% 处 —— 起点贴着车尾、越近越直、越远偏得越快，
         * 这正是真车辅助线的手感。 */
        const QPointF c(cx + dx * 0.45 + s * halfNear * 0.72, yNear - span * 0.55);

        QPainterPath path;
        path.moveTo(a);
        path.quadTo(c, b);

        if (s < 0) left  = path;
        else       right = path;
    }

    // 两条轨迹之间填一层极淡的黄，模拟真车摄像头里的"预测通行区域"
    {
        QPainterPath band = left;
        band.connectPath(right.toReversed());
        band.closeSubpath();
        p.fillPath(band, QColor(255, 210, 63, 26));
    }

    // 先粗后细两层：宽的当辉光，窄的才是线本身
    auto stroke = [&p](const QPainterPath &path)
    {
        QPen glow(QColor(255, 210, 63, 60));
        glow.setWidthF(11);
        glow.setCapStyle(Qt::RoundCap);
        p.setPen(glow);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);

        QPen core(kGuide);
        core.setWidthF(4.0);
        core.setCapStyle(Qt::RoundCap);
        p.setPen(core);
        p.drawPath(path);
    };
    stroke(left);
    stroke(right);

    /* 把静态距离标尺"投影"到动态轨迹上 —— 三条横杠连接左右两条曲线。
     *
     * 位置不能等分：标尺是按 y = 地平线 + 深度² 铺的，等分会和左边那三条
     * 彩色线错位。这里反算出每条标尺线对应的曲线百分比，所以方向盘回正时
     * 二者严丝合缝，打角时横杠跟着曲线一起摆。 */
    const qreal groundH = r.bottom() - horizon;
    const QColor col[3] = { kGreen, kAmber, kRed };

    for (int i = 0; i < 3; ++i)
    {
        const qreal y = horizon + groundH * ZONE_T[i] * ZONE_T[i];
        const qreal t = qBound(0.02, (yNear - y) / span, 0.98);

        const QPointF pl = left.pointAtPercent(t);
        const QPointF pr = right.pointAtPercent(t);

        QColor c = col[i];
        c.setAlpha(200);
        p.setPen(QPen(c, 2.0));
        p.drawLine(pl, pr);

        // 两端各打一个小方点，像真车影像里的刻度
        p.setPen(Qt::NoPen);
        p.setBrush(c);
        p.drawEllipse(pl, 2.6, 2.6);
        p.drawEllipse(pr, 2.6, 2.6);
    }
}

/* ==================================================================
 *  右：车尾声呐雷达
 * ================================================================== */

void ReverseRadarDialog::drawRadar(QPainter &p, const QRectF &r)
{
    p.save();
    QPainterPath clip;
    clip.addRoundedRect(r, 12, 12);
    p.fillPath(clip, QColor("#0D0F12"));
    p.setClipPath(clip);

    // ---- 小标题 ----
    p.setFont(uiFont(9, false, 1));
    p.setPen(kTextDim);
    p.drawText(QRectF(r.left() + 16, r.top() + 12, r.width() - 32, 14),
               Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("车尾声呐雷达  SONAR / IR"));

    // ---- 状态文字 ----
    QString line1, line2;
    QColor  c1;

    if (!m_sensorOnline)
    {
        line1 = QStringLiteral("⚪ 红外传感器未接入");
        line2 = QStringLiteral("距离: --   （开发板未连接，读数不可信）");
        c1    = QColor("#8B929C");
    }
    else if (m_near)
    {
        line1 = QStringLiteral("🔴 警告：后方障碍物过近！");
        line2 = QStringLiteral("(< 0.3m) 请立即停车");
        c1    = kRed;
    }
    else
    {
        line1 = QStringLiteral("🟢 后方安全");
        line2 = QStringLiteral("距离: > 1.5m");
        c1    = kGreen;
    }

    const qreal statusY = r.top() + 34;

    {
        QColor tc = c1;
        if (m_near && m_sensorOnline)
            tc.setAlpha(int(150 + 105 * (0.5 + 0.5 * std::sin(m_phase))));

        p.setFont(uiFont(17, true, 1));
        p.setPen(tc);
        p.drawText(QRectF(r.left() + 16, statusY, r.width() - 32, 26),
                   Qt::AlignLeft | Qt::AlignVCenter, line1);

        p.setFont(uiFont(12));
        p.setPen(m_sensorOnline ? QColor(c1.red(), c1.green(), c1.blue(), 200)
                                : QColor(139, 146, 156, 170));
        p.drawText(QRectF(r.left() + 16, statusY + 26, r.width() - 32, 20),
                   Qt::AlignLeft | Qt::AlignVCenter, line2);
    }

    // ---- 车尾轮廓 + 声呐扇形 ----
    const qreal areaTop    = statusY + 62;
    const qreal areaBottom = r.bottom() - 44;

    const qreal cx   = r.center().x();
    const qreal carW = qMin(r.width() * 0.44, 164.0);
    const qreal carH = carW * 0.60;
    const QRectF car(cx - carW / 2, areaTop, carW, carH);

    drawRadarCar(p, car);

    const QPointF origin(cx, car.bottom() + 2);
    // 半径按面板宽度和剩余高度取小值：宽度决定"扇面张得开不开"，
    // 高度决定"会不会顶到下面的读数"。两者取小，任何窗口尺寸都不会溢出。
    const qreal radius = qMin(r.width() * 0.46, areaBottom - origin.y() - 4);
    drawSonarFan(p, origin, radius);

    // ---- 距离读数：压在扇形正下方，别让它孤零零吊在面板底部 ----
    {
        const QString dist = !m_sensorOnline ? QStringLiteral("--")
                           : (m_near ? QStringLiteral("< 0.3 m") : QStringLiteral("> 1.5 m"));
        const QColor dc    = !m_sensorOnline ? QColor("#6E7178") : (m_near ? kRed : kGreen);
        const qreal  y     = qMin(origin.y() + radius + 16, r.bottom() - 62);

        p.setFont(uiFont(10, false, 1));
        p.setPen(kTextDim);
        p.drawText(QRectF(r.left(), y, r.width(), 14),
                   Qt::AlignHCenter | Qt::AlignVCenter, QStringLiteral("检 测 距 离"));

        p.setFont(uiFont(26, true, 1));
        p.setPen(dc);
        p.drawText(QRectF(r.left(), y + 15, r.width(), 34),
                   Qt::AlignHCenter | Qt::AlignVCenter, dist);
    }

    p.restore();

    // 边框
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(m_near ? QColor(255, 58, 42, 150) : kEdge, 1));
    p.drawRoundedRect(r.adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
}

void ReverseRadarDialog::drawRadarCar(QPainter &p, const QRectF &car)
{
    const qreal w = car.width();
    const qreal h = car.height();

    p.save();
    p.setBrush(Qt::NoBrush);

    // 车身
    QPainterPath body;
    body.addRoundedRect(car, h * 0.24, h * 0.24);
    QLinearGradient bg(car.topLeft(), car.bottomLeft());
    bg.setColorAt(0.0, QColor("#262B33"));
    bg.setColorAt(1.0, QColor("#171B21"));
    p.fillPath(body, bg);
    p.setPen(QPen(QColor("#3B424C"), 1.2));
    p.drawPath(body);

    // 后风挡
    const QRectF glass(car.left() + w * 0.15, car.top() + h * 0.11,
                       w * 0.70, h * 0.30);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor("#10161D"));
    p.drawRoundedRect(glass, 5, 5);

    // 尾灯 ×2
    const qreal tw = w * 0.24;
    const qreal th = h * 0.15;
    const QRectF tl(car.left() + w * 0.06, car.top() + h * 0.52, tw, th);
    const QRectF tr(car.right() - w * 0.06 - tw, car.top() + h * 0.52, tw, th);

    QLinearGradient red(0, tl.top(), 0, tl.bottom());
    red.setColorAt(0.0, QColor("#8E1A13"));
    red.setColorAt(0.5, QColor("#E5352B"));
    red.setColorAt(1.0, QColor("#7C130D"));

    p.setBrush(red);
    p.setPen(QPen(QColor(255, 110, 100, 90), 1));
    p.drawRoundedRect(tl, 3, 3);
    p.drawRoundedRect(tr, 3, 3);

    // 牌照凹槽
    const QRectF plate(car.center().x() - w * 0.13, car.top() + h * 0.76,
                       w * 0.26, h * 0.12);
    p.setBrush(QColor("#0B0E12"));
    p.setPen(QPen(QColor("#333A44"), 1));
    p.drawRoundedRect(plate, 2, 2);

    // 保险杠下沿：声呐就是从这条线上发出去的
    p.setPen(QPen(QColor("#4A525E"), 1.6));
    p.drawLine(QPointF(car.left() + w * 0.10, car.bottom() - 1),
               QPointF(car.right() - w * 0.10, car.bottom() - 1));

    p.restore();
}

void ReverseRadarDialog::drawSonarFan(QPainter &p, const QPointF &o, qreal radius)
{
    if (radius <= 6)
        return;

    // 由外到内三层：外层淡、内层实，读起来就是"由远及近"
    struct Layer { qreal k; int fill; int line; };
    const Layer layers[3] = {
        { 1.00, 12,  62 },
        { 0.68, 20,  92 },
        { 0.40, 32, 132 },
    };

    // 呼吸系数：告警时 0.45~1.0 之间摆动，正常时恒为 0（不启用）
    const qreal blink = m_near ? (0.45 + 0.55 * std::fabs(std::sin(m_phase))) : 0.0;

    p.save();

    for (int i = 0; i < 3; ++i)
    {
        const qreal rad   = radius * layers[i].k;
        const bool  inner = (i == 2);

        // 只有最内层会变红并闪烁 —— 外两层保持绿色，
        // 否则整块画面一起红，反而看不出"近"到什么程度。
        //
        // 但传感器离线时不能给绿色：此刻一个数据都没有，绿色会被读成
        // "后方安全"，这比不显示更危险。统一降成中性灰，只用亮度分层。
        QColor base = !m_sensorOnline ? QColor("#8B929C")
                     : ((inner && m_near) ? kRed : kGreen);

        QColor fill = base;
        QColor line = base;

        if (inner && m_near)
        {
            fill.setAlpha(int(40 + 86 * blink));
            line.setAlpha(int(150 + 105 * blink));
        }
        else
        {
            fill.setAlpha(layers[i].fill);
            line.setAlpha(layers[i].line);
        }

        const QRectF box(o.x() - rad, o.y() - rad, rad * 2, rad * 2);

        // 扇形填充（下半个圆）
        QPainterPath wedge;
        wedge.moveTo(o);
        wedge.arcTo(box, 180, 180);
        wedge.closeSubpath();
        p.setPen(Qt::NoPen);
        p.fillPath(wedge, fill);

        // 只描外圈那道弧
        QPainterPath arc;
        arc.arcMoveTo(box, 180);
        arc.arcTo(box, 180, 180);
        p.setBrush(Qt::NoBrush);
        QPen pen(line);
        pen.setWidthF(i == 2 ? 2.2 : 1.4);
        p.setPen(pen);
        p.drawPath(arc);
    }

    // 正中间一根短射线，标出雷达的朝向
    QPen axis(m_sensorOnline ? QColor(110, 200, 150, 90)
                             : QColor(139, 146, 156, 90));
    axis.setWidthF(1.2);
    axis.setStyle(Qt::DashLine);
    p.setPen(axis);
    p.drawLine(o, QPointF(o.x(), o.y() + radius * 1.02));

    p.restore();
}

/* ==================================================================
 *  小工具
 * ================================================================== */

QString ReverseRadarDialog::gearText(int gear)
{
    if (gear == 0) return QStringLiteral("N");
    if (gear == 6) return QStringLiteral("R");
    return QString::number(gear);
}

QColor ReverseRadarDialog::gearColor(int gear)
{
    return gear == 6 ? QColor("#FF5A4E") : kText;
}
