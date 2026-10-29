#include "cartopwidget.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QtMath>

// ------------------------------------------------------------------
//  素材准备
// ------------------------------------------------------------------
static QPixmap cropFrac(const QPixmap &src, qreal x0, qreal x1, qreal y0, qreal y1)
{
    if (src.isNull())
        return QPixmap();
    const qreal w = src.width();
    const qreal h = src.height();
    const QRect r(int(x0 * w), int(y0 * h),
                  int((x1 - x0) * w), int((y1 - y0) * h));
    return src.copy(r);
}

// 边缘径向淡出，融进面板背景
static void fadeEdges(QImage &img, qreal solidRatio = 0.68)
{
    QPainter p(&img);
    p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
    QRadialGradient g(img.width() / 2.0, img.height() / 2.0,
                      qMax(img.width(), img.height()) * 0.5);
    g.setColorAt(0.0,        QColor(0, 0, 0, 255));
    g.setColorAt(solidRatio, QColor(0, 0, 0, 255));
    g.setColorAt(1.0,        QColor(0, 0, 0, 0));
    p.fillRect(img.rect(), g);
}

/**
 * 把图里"已经亮着的灯"全部熄掉 —— 一条规则搞定，不依赖任何灯位坐标。
 *
 * 判据是「相对饱和度」sat = (max-min) / max：
 *
 *    银色车漆 (203,206,212)  dev  9  sat 0.04   ← 不动
 *    引擎盖   (187,191,200)  dev 13  sat 0.065  ← 不动（最接近阈值的车身色）
 *    大灯冷白 (156,185,215)  dev 59  sat 0.27   ← 熄
 *    尾灯红   (213, 69, 77)  dev 144 sat 0.68   ← 熄
 *    尾灯暗晕 ( 89, 49, 59)  dev 40  sat 0.55   ← 熄
 *
 * 只看 dev 会误伤：车漆 dev 也有 13，和尾灯暗晕的 40 只差三倍，阈值不好卡。
 * 换成 sat 之后车漆掉到 0.04~0.065，尾灯暗晕 0.55，中间空出一大段，好卡了。
 *
 * 再用 dev 做一次 min() 调制：专门收拾"暗但发蓝"的地面雾光
 * （(56,65,78) sat 0.28 dev 只有 22）。这一步顺带把纯背景保住 ——
 * 背景 (34,37,42) sat 0.19 看着不低，但 dev 只有 8，min() 之后 k=0，背景原样不动。
 *
 * 熄灭的方式不是涂黑，而是：
 *    base = 灰度 × 0.28      亮度砍到 28%，看着就是熄火
 *    + 原色偏移 × 0.10       保留一点点冷暖，尾灯是暗酒红、大灯是暗冷灰，
 *                            不然两处都会变成死黑窟窿，比亮着还难看
 */
static void killAllLamps(QImage &img)
{
    for (int y = 0; y < img.height(); ++y)
    {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < img.width(); ++x)
        {
            const QRgb c = line[x];
            const int r = qRed(c), g = qGreen(c), b = qBlue(c);

            const int hi  = qMax(qMax(r, g), b);
            const int lo  = qMin(qMin(r, g), b);
            const int dev = hi - lo;
            if (dev <= 8)
                continue;                       // 中性灰：车身、玻璃、背景，原样保留

            const double sat   = dev / double(qMax(hi, 1));
            const double kSat  = qBound(0.0, (sat - 0.085) / 0.17, 1.0);
            const double kDev  = qBound(0.0, (dev - 8) / 14.0, 1.0);
            double k = qMin(kSat, kDev);

            // 很暗的像素就别折腾了，否则背景噪点会被压出脏斑
            if (hi < 30)
                k *= hi / 30.0;
            if (k <= 0.002)
                continue;

            const int gray = (r * 30 + g * 59 + b * 11) / 100;
            const int base = int(gray * 0.28);

            const int dr = qBound(0, base + int((r - gray) * 0.10), 255);
            const int dg = qBound(0, base + int((g - gray) * 0.10), 255);
            const int db = qBound(0, base + int((b - gray) * 0.10), 255);

            line[x] = qRgb(int(r + (dr - r) * k),
                           int(g + (dg - g) * k),
                           int(b + (db - b) * k));
        }
    }
}

/**
 * 把原图那块深灰底抠成透明。
 *
 * 为什么必须抠：car_top.jpg 的背景是 #22252A 左右，比暗色面板 #131417 亮一截。
 * 光靠 fadeEdges（径向淡出）只在最外圈把 alpha 打掉，左右两侧中段还留着 80% 不透明，
 * 于是控件边界就露出一块比面板亮的方形。
 *
 * 做法：
 *   1. 取图最外一圈像素的平均色当"背景色"；
 *   2. 逐像素算它和背景色的最大通道差 d：
 *      d 很小 → 就是背景，alpha 归 0；
 *      d 很大 → 是车身上的东西，alpha 保持 255；
 *      中间 → 线性过渡，避免车身边缘出现一圈硬锯齿。
 *
 * 阈值 14 / 34 是量出来的：背景自身的渐晕在 ±10 以内，车漆至少差 150。
 */
static void keyOutBackground(QImage &img, int lo = 14, int hi = 34)
{
    if (img.isNull())
        return;

    long sr = 0, sg = 0, sb = 0, n = 0;
    const int W = img.width(), H = img.height();
    for (int x = 0; x < W; ++x)
        for (int y : {0, H - 1})
        {
            const QRgb c = img.pixel(x, y);
            sr += qRed(c); sg += qGreen(c); sb += qBlue(c); ++n;
        }
    for (int y = 0; y < H; ++y)
        for (int x : {0, W - 1})
        {
            const QRgb c = img.pixel(x, y);
            sr += qRed(c); sg += qGreen(c); sb += qBlue(c); ++n;
        }
    const int br = int(sr / n), bg = int(sg / n), bb = int(sb / n);

    for (int y = 0; y < H; ++y)
    {
        QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(y));
        for (int x = 0; x < W; ++x)
        {
            const QRgb c  = line[x];
            const int  r  = qRed(c), g = qGreen(c), b = qBlue(c);
            const int  dr = qAbs(r - br), dg = qAbs(g - bg), db = qAbs(b - bb);
            const int  d  = qMax(dr, qMax(dg, db));

            int a;
            if (d <= lo)      a = 0;
            else if (d >= hi) a = 255;
            else              a = (d - lo) * 255 / (hi - lo);

            line[x] = qRgba(r, g, b, a);
        }
    }
}

static QPixmap buildCarPixmap()
{
    const QPixmap src(QStringLiteral(":/images/car_top.jpg"));
    if (src.isNull())
        return QPixmap();

    QImage img = cropFrac(src, 0.15, 0.85, 0.03, 0.97)
                     .toImage()
                     .convertToFormat(QImage::Format_ARGB32);

    killAllLamps(img);
    keyOutBackground(img);
    fadeEdges(img);
    return QPixmap::fromImage(img);
}

// ------------------------------------------------------------------

CarTopWidget::CarTopWidget(QWidget *parent)
    : QWidget(parent)
{
    m_pm = buildCarPixmap();

    setStyleSheet(QStringLiteral("background: transparent;"));  // 别被全局 QSS 糊上方底
    setMinimumSize(160, 220);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    // 转向灯 / 双闪的闪烁。320ms 半周期 ≈ 1.56Hz，跟真车转向灯的节奏接近。
    // 不闪的时候定时器是停的，不白耗 CPU。
    m_blink.setInterval(320);
    connect(&m_blink, &QTimer::timeout, this, &CarTopWidget::onBlinkTick);
}

QSize CarTopWidget::sizeHint() const        { return QSize(280, 320); }
QSize CarTopWidget::minimumSizeHint() const { return QSize(160, 220); }

void CarTopWidget::setState(const CarLights &s)
{
    m_s = s;

    if (s.anyBlink())
    {
        if (!m_blink.isActive())
        {
            m_blinkOn = true;      // 一打开就从"亮"开始，不然用户以为没反应
            m_blink.start();
        }
    }
    else
    {
        m_blink.stop();
        m_blinkOn = true;          // 恢复常亮，供刹车灯等使用
    }
    update();
}

void CarTopWidget::onBlinkTick()
{
    m_blinkOn = !m_blinkOn;
    update();
}

void CarTopWidget::drawBlob(QPainter &p, const QPointF &c, qreal rx, qreal ry,
                            const QColor &col, qreal alpha, bool add) const
{
    if (rx <= 0.5 || ry <= 0.5 || alpha <= 0.0)
        return;

    const qreal R  = qMax(rx, ry);
    const int   a0 = int(qBound(0.0, alpha, 1.0) * 255.0);

    p.setPen(Qt::NoPen);
    p.setCompositionMode(add ? QPainter::CompositionMode_Plus
                             : QPainter::CompositionMode_SourceOver);

    // 用椭圆而不是正圆：灯具是竖条/横条状的，正圆会溢到车身外面像个浮球。
    //
    // 注意：渐变必须建在 translate 之后的坐标系里（中心写 0,0）。
    // 要是在外面用 QRadialGradient g(c, R) 再 translate(c)，渐变坐标会被
    // 世界变换再加上一次 c —— 实际中心跑到 2c 去，光晕就"飘"到画面外了。
    p.save();
    p.translate(c);
    p.scale(rx / R, ry / R);

    QRadialGradient g(QPointF(0, 0), R);
    // 多档衰减：中间亮得快掉得早，尾巴拖得长 —— 这样才像"光晕"而不是"球"
    g.setColorAt(0.00, QColor(col.red(), col.green(), col.blue(), a0));
    g.setColorAt(0.16, QColor(col.red(), col.green(), col.blue(), int(a0 * 0.74)));
    g.setColorAt(0.38, QColor(col.red(), col.green(), col.blue(), int(a0 * 0.34)));
    g.setColorAt(0.66, QColor(col.red(), col.green(), col.blue(), int(a0 * 0.10)));
    g.setColorAt(1.00, QColor(col.red(), col.green(), col.blue(), 0));

    p.setBrush(g);
    p.drawEllipse(QPointF(0, 0), R, R);
    p.restore();

    p.setCompositionMode(QPainter::CompositionMode_SourceOver);
}

void CarTopWidget::drawLamp(QPainter &p, const QPointF &c,
                            qreal rx, qreal ry, const QColor &col, qreal power) const
{
    if (power <= 0.0)
        return;
    // 大光晕 → 中层 → 高亮芯。三层叠起来才有"灯泡 + 光晕"的层次。
    drawBlob(p, c, rx * 2.6, ry * 2.6, col, 0.26 * power, true);
    drawBlob(p, c, rx * 1.6, ry * 1.6, col, 0.50 * power, true);
    drawBlob(p, c, rx * 1.0, ry * 1.0, col, 0.95 * power, true);
}

/**
 * 一扇车门：绕铰链外摆。
 *
 * 俯视图里车门本来就是"一条细长条"，所以画法就是：从铰链点出发，
 * 沿车身方向画一个细长圆角矩形，然后整体绕铰链旋转。
 *
 * 三个容易搞错的地方：
 *
 * 1) 铰链在门的【前缘】（靠车头那侧），门身朝车尾长 → dir = -1（往上长）。
 *    车头朝下，所以 y 越大越靠前；前门的铰链 y 大、后门的铰链 y 小。
 *    一旦搞反，车门会跑到车尾去，看着像后备箱盖飞了。
 *
 * 2) 旋转方向。Qt 的 rotate 顺时针为正、屏幕 y 轴向下：
 *      本地 (0,1) 旋转 θ 后 = (-sinθ, cosθ)     → θ>0 往左倒
 *    dir=-1 时先 scale(1,-1) 把 y 翻过来，本地方向就成了 -y，
 *    (-1) 旋转 θ 后 = (sinθ, -cosθ)            → θ>0 往右倒
 *    所以左侧要往左倒、右侧往右倒，两组符号刚好相反。
 *    统一写法：rotate(-side * dir * ANGLE)。
 *
 * 3) 门板转开之后原来的位置会空出来。不画"门洞"的话，看起来像门浮在车身上、
 *    车身还是完整的。门洞就是一块压暗的细长条。
 */
void CarTopWidget::drawDoor(QPainter &p, double side, double hingeY, double dir,
                            double len, bool open) const
{
    if (m_pm.isNull())
        return;

    const QSizeF s = QSizeF(m_pm.size()).scaled(QSizeF(rect().size()),
                                                Qt::KeepAspectRatio);
    const QRectF d((width() - s.width()) / 2.0, (height() - s.height()) / 2.0,
                   s.width(), s.height());

    const qreal hx = d.left() + (side < 0 ? BODY_L : BODY_R) * d.width();
    const qreal hy = d.top()  + hingeY * d.height();
    const qreal L  = len * d.height();
    const qreal T  = DOOR_THICK * d.width();

    // 门板在本地坐标里的矩形：从铰链往"本地 +y"长，厚度朝车身内侧
    const QRectF local = (side < 0) ? QRectF(0, 0, T, L) : QRectF(-T, 0, T, L);

    // ---- 门洞 ----
    if (open)
    {
        p.save();
        p.translate(hx, hy);
        if (dir < 0)
            p.scale(1, -1);          // 门朝上长，门洞也得跟着翻
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(5, 6, 8, 200));
        p.drawRoundedRect(local.adjusted(0, 1, 0, -1), T * 0.4, T * 0.4);
        p.restore();
    }

    // ---- 门板 ----
    p.save();
    p.translate(hx, hy);
    if (dir < 0)
        p.scale(1, -1);
    if (open)
        p.rotate(side * dir * DOOR_OPEN_DEG);

    // 门板颜色压暗：原来是接近纯白，转到外面之后整块都在深色背景上，
    // 白得晃眼、像插了根棍子出去。用中灰 + 两侧暗边，才像一块金属门板。
    QLinearGradient g(local.topLeft(), local.topRight());
    g.setColorAt(0.00, QColor(0x8E, 0x93, 0x9B));
    g.setColorAt(0.30, QColor(0xD2, 0xD6, 0xDC));
    g.setColorAt(0.60, QColor(0xA6, 0xAB, 0xB3));
    g.setColorAt(1.00, QColor(0x4C, 0x50, 0x57));

    p.setPen(QPen(QColor(16, 18, 22, 230), 1.0));
    p.setBrush(g);
    p.drawRoundedRect(local, T * 0.40, T * 0.40);

    // 窗线：门板上半段压一条暗带，看着像玻璃/腰线，不是一块死板
    QRectF win = local.adjusted(T * 0.18, L * 0.10, -T * 0.18, -L * 0.45);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(22, 24, 28, 130));
    p.drawRoundedRect(win, T * 0.22, T * 0.22);
    p.restore();

    // ---- 摆动弧：一条很淡的虚线，说明这扇门是"转出来"的 ----
    if (open)
    {
        const double theta = side * dir * DOOR_OPEN_DEG;

        p.save();
        p.translate(hx, hy);
        if (dir < 0)
            p.scale(1, -1);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(210, 214, 220, 65), 1.0, Qt::DashLine));

        // 门板自由端在本地坐标里从 (0,L) 扫到"再转 theta 度"的位置。
        // 手算这个旋转而不是用 drawArc：drawArc 的角度是"0°=3点、逆时针为正"，
        // 跟 p.rotate 的顺时针约定正好相反，还要叠加 dir 的 y 翻转，
        // 符号错一次弧就跑到车的另一边去。直接按 p.rotate 的约定采样 24 个点，最稳。
        QPainterPath path;
        path.moveTo(QPointF(0, L));
        for (int i = 1; i <= 24; ++i)
        {
            const double a = qDegreesToRadians(theta * i / 24.0);
            path.lineTo(QPointF(-L * qSin(a), L * qCos(a)));
        }
        p.drawPath(path);
        p.restore();
    }
}

/**
 * 一个座位 + 安全带状态。
 *
 * 用"座位方块 + 一个状态点"表示：
 *   已系 → 绿色实心点
 *   未系 → 琥珀色空心圈（不是刺眼的红，默认 4 个红点会很吵）
 */
void CarTopWidget::drawSeat(QPainter &p, double nx, double ny, bool belted) const
{
    if (m_pm.isNull())
        return;

    const QSizeF s = QSizeF(m_pm.size()).scaled(QSizeF(rect().size()),
                                                Qt::KeepAspectRatio);
    const QRectF d((width() - s.width()) / 2.0, (height() - s.height()) / 2.0,
                   s.width(), s.height());

    const QPointF c(d.left() + nx * d.width(), d.top() + ny * d.height());
    const qreal w = d.width()  * 0.058;
    const qreal h = d.height() * 0.046;

    // 座垫
    p.setPen(QPen(QColor(255, 255, 255, 55), 1.0));
    p.setBrush(QColor(255, 255, 255, 14));
    p.drawRoundedRect(QRectF(c.x() - w / 2, c.y() - h / 2, w, h), 2.0, 2.0);

    // 状态点
    const qreal r = qMin(w, h) * 0.26;
    if (belted)
    {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x35, 0xC7, 0x5A));
        p.drawEllipse(c, r, r);
    }
    else
    {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0xFF, 0x9A, 0x1E, 210), qMax(1.0, r * 0.5)));
        p.drawEllipse(c, r, r);
    }
}

void CarTopWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (m_pm.isNull())
        return;

    const QSizeF s = QSizeF(m_pm.size()).scaled(QSizeF(rect().size()),
                                                Qt::KeepAspectRatio);
    const QRectF dst((width() - s.width()) / 2.0, (height() - s.height()) / 2.0,
                     s.width(), s.height());

    p.drawPixmap(dst, m_pm, QRectF(m_pm.rect()));

    auto P  = [&](double nx, double ny) {
        return QPointF(dst.left() + nx * dst.width(),
                       dst.top()  + ny * dst.height());
    };
    auto RX = [&](double n) { return n * dst.width();  };
    auto RY = [&](double n) { return n * dst.height(); };

    // 尾灯是竖条：半宽 0.020、半高 0.028（实测 x 0.325~0.365, y 0.132~0.188）
    const double TL_RX = 0.020, TL_RY = 0.028;
    // 大灯是圆弧条：半宽 0.030、半高 0.034（实测 x 0.310~0.370, y 0.798~0.866）
    const double HL_RX = 0.030, HL_RY = 0.034;

    const QPointF rearL  = P(REAR_L_X,  REAR_Y);
    const QPointF rearR  = P(REAR_R_X,  REAR_Y);
    const QPointF frontL = P(FRONT_L_X, FRONT_Y);
    const QPointF frontR = P(FRONT_R_X, FRONT_Y);

    const QColor amber(0xFF, 0x8C, 0x14);   // 转向灯：琥珀
    const QColor red  (0xFF, 0x24, 0x14);   // 刹车/尾灯：红
    const QColor warm (0xFF, 0xEE, 0xC0);   // 近光：暖白
    const QColor cool (0xC8, 0xE0, 0xFF);   // 远光：冷白
    const QColor day  (0xE8, 0xF2, 0xFF);   // 日行灯：偏冷白

    const bool blinkOn = (!m_s.anyBlink()) || m_blinkOn;

    // ================= 示廓灯：整条尾/前的一道弱光带 =================
    // 单独画成"横贯车尾的一条"，跟两个灯泡区分开，不然看不出示廓灯是干嘛的
    if (m_s.rearPos)
        drawBlob(p, P(0.500, REAR_Y - 0.004), RX(0.170), RY(0.016), red, 0.34, true);
    if (m_s.frontPos)
        drawBlob(p, P(0.500, FRONT_Y + 0.004), RX(0.170), RY(0.015), day, 0.30, true);

    // ================= 尾灯组 =================
    // 同侧优先级：转向（闪） > 刹车 > 雾灯
    // 转向和刹车如果都画，Plus 混合会把红 + 琥珀叠成橙色，看着像坏了。
    auto drawRear = [&](const QPointF &c, bool isLeftSide) {
        const bool turn = m_s.hazard || (isLeftSide ? m_s.leftTurn : m_s.rightTurn);
        if (turn)
        {
            if (blinkOn)
                drawLamp(p, c, RX(TL_RX), RY(TL_RY), amber, 1.00);
            return;
        }
        if (m_s.brake)
        {
            drawLamp(p, c, RX(TL_RX), RY(TL_RY), red, 0.92);
            return;
        }
        if (m_s.fog)
        {
            // 后雾灯：更亮、光晕摊得更开
            drawLamp(p, c, RX(TL_RX * 1.35), RY(TL_RY * 1.15), red, 1.00);
        }
    };
    drawRear(rearL, true);
    drawRear(rearR, false);

    // ================= 倒车灯 =================
    // 位置在尾灯【内侧】的行李箱盖/尾门上（真实车上倒车灯就在这个位置：
    // 要么是尾灯组靠内的那个白色灯碗，要么是尾门上的独立灯）。
    //
    // 为什么不做进上面 drawRear 的优先级链：
    //   尾灯组内部那几个是"同一个灯碗换颜色"（转向/刹车/雾灯共用一个壳），
    //   所以有优先级、只能亮一个。倒车灯是【独立的灯碗】，跟它们互斥关系，
    //   踩刹车同时挂 R 档时两个都该亮 —— 塞进优先级链反而会把它压掉。
    //
    // 为什么先画一个深色椭圆底：
    //   车身是亮银色，白色灯用 Plus 混合打上去直接过曝成一片白，
    //   等于没画。真车从这个角度看也是"深色灯壳里一个亮点"，
    //   所以先压一个暗灯壳，白色才立得起来。
    if (m_s.reverse)
    {
        const QColor revWhite(0xF4, 0xF8, 0xFF);
        const QColor lensDark(0x23, 0x26, 0x2C, 205);

        for (double nx : {0.404, 0.596})
        {
            p.setPen(Qt::NoPen);
            p.setBrush(lensDark);
            p.drawEllipse(P(nx, REAR_Y + 0.002), RX(0.017), RY(0.021));
            drawLamp(p, P(nx, REAR_Y + 0.002), RX(0.011), RY(0.014), revWhite, 1.00);
        }
    }

    // ================= 前灯组 =================
    // 远光 > 近光 > 日行灯（真车开近光时日行灯会自己灭，这里直接覆盖）
    if (m_s.highBeam)
    {
        drawLamp(p, frontL, RX(HL_RX), RY(HL_RY), cool, 1.00);
        drawLamp(p, frontR, RX(HL_RX), RY(HL_RY), cool, 1.00);
        drawBlob(p, P(FRONT_L_X, FRONT_Y + 0.062), RX(HL_RX * 2.2), RY(HL_RY * 3.2),
                 cool, 0.34, true);
        drawBlob(p, P(FRONT_R_X, FRONT_Y + 0.062), RX(HL_RX * 2.2), RY(HL_RY * 3.2),
                 cool, 0.34, true);
    }
    else if (m_s.lowBeam)
    {
        drawLamp(p, frontL, RX(HL_RX * 0.95), RY(HL_RY * 0.95), warm, 0.88);
        drawLamp(p, frontR, RX(HL_RX * 0.95), RY(HL_RY * 0.95), warm, 0.88);
        drawBlob(p, P(FRONT_L_X, FRONT_Y + 0.042), RX(HL_RX * 1.7), RY(HL_RY * 1.9),
                 warm, 0.20, true);
        drawBlob(p, P(FRONT_R_X, FRONT_Y + 0.042), RX(HL_RX * 1.7), RY(HL_RY * 1.9),
                 warm, 0.20, true);
    }
    else if (m_s.drl)
    {
        // 日行灯：只有两个小亮点，不往地面铺光
        drawLamp(p, P(FRONT_L_X, FRONT_Y - 0.008), RX(HL_RX * 0.8), RY(HL_RY * 0.55),
                 day, 0.80);
        drawLamp(p, P(FRONT_R_X, FRONT_Y - 0.008), RX(HL_RX * 0.8), RY(HL_RY * 0.55),
                 day, 0.80);
    }

    // ================= 手刹：后轮锁死 =================
    if (m_s.handbrake)
    {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(QColor(0xFF, 0x3A, 0x28, 230), qMax(1.5, dst.width() * 0.006)));
        p.drawEllipse(P(0.300, 0.318), RX(0.026), RY(0.020));
        p.drawEllipse(P(0.700, 0.318), RX(0.026), RY(0.020));
    }

    // ================= 车内顶灯（开门亮）=================
    // 从正上方俯视，顶灯亮起来的样子就是"座舱里那一片被照亮"：
    // 一块暖色柔光 + 中间一个更亮的灯碗，而不是真的画个灯。
    //
    // 这里用 SourceOver（drawBlob 的 add=false）而不是 Plus 混合：
    // 车身是亮银色，Plus 叠暖光会直接过曝成一片白，"暖"的感觉全丢了。
    // SourceOver 相当于给座舱蒙一层暖色玻璃，能看出车身轮廓。
    if (m_s.cabinLight())
    {
        const QColor cabin(0xFF, 0xD2, 0x8A);
        drawBlob(p, P(0.500, 0.492), RX(0.150), RY(0.235), cabin, 0.30, false);
        drawBlob(p, P(0.500, 0.492), RX(0.045), RY(0.060),
                 QColor(0xFF, 0xF2, 0xD2), 0.55, true);   // 灯碗高光
    }

    // ================= 车门 =================
    // 先画车门，再画安全带 —— 门板转出来会盖住座椅附近，顺序反了会把安全带点挡住
    // 车头朝下：前门在下（铰链 y 大），后门在上（铰链 y 小），门身都朝车尾长（dir=-1）
    drawDoor(p, -1, DOOR_F_HINGE_Y, -1, DOOR_F_LEN, m_s.doorFL);
    drawDoor(p, +1, DOOR_F_HINGE_Y, -1, DOOR_F_LEN, m_s.doorFR);
    drawDoor(p, -1, DOOR_R_HINGE_Y, -1, DOOR_R_LEN, m_s.doorRL);
    drawDoor(p, +1, DOOR_R_HINGE_Y, -1, DOOR_R_LEN, m_s.doorRR);

    // ================= 安全带（车头朝下：前排靠近车头 = y 大）=================
    drawSeat(p, 0.408, 0.610, m_s.beltFL);
    drawSeat(p, 0.592, 0.610, m_s.beltFR);
    drawSeat(p, 0.404, 0.372, m_s.beltRL);
    drawSeat(p, 0.596, 0.372, m_s.beltRR);
}
