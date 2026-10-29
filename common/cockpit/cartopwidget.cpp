#include "cartopwidget.h"

#include <QPainter>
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
 * 于是控件边界就露出一块比面板亮的方形……放在主窗口里不明显，放大到独立窗口里一眼就看见。
 *
 * 做法：
 *   1. 取图最外一圈像素的平均色当"背景色"（避开画面内容，且能吃掉一点 JPEG 偏色）；
 *   2. 逐像素算它和背景色的最大通道差 d；
 *      d 很小 → 就是背景，alpha 归 0；
 *      d 很大 → 是车身上的东西，alpha 保持 255；
 *      中间 → 线性过渡，避免车身边缘出现一圈硬锯齿。
 *
 * 阈值 14 / 34 是量出来的：背景自身的渐晕（暗角）在 ±10 以内，车漆至少差 150。
 * 车身底下那片阴影会被一起抠掉，但面板本来就是黑的，掉了反而更干净。
 */
static void keyOutBackground(QImage &img, int lo = 14, int hi = 34)
{
    if (img.isNull())
        return;

    // ---- 1. 边框一圈求平均色 ----
    long sr = 0, sg = 0, sb = 0, n = 0;
    const int W = img.width(), H = img.height();
    for (int x = 0; x < W; ++x)
    {
        for (int y : {0, H - 1})
        {
            const QRgb c = img.pixel(x, y);
            sr += qRed(c); sg += qGreen(c); sb += qBlue(c); ++n;
        }
    }
    for (int y = 0; y < H; ++y)
    {
        for (int x : {0, W - 1})
        {
            const QRgb c = img.pixel(x, y);
            sr += qRed(c); sg += qGreen(c); sb += qBlue(c); ++n;
        }
    }
    const int br = int(sr / n), bg = int(sg / n), bb = int(sb / n);

    // ---- 2. 逐像素按"离背景色多远"给 alpha ----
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
}

QSize CarTopWidget::sizeHint() const        { return QSize(280, 320); }
QSize CarTopWidget::minimumSizeHint() const { return QSize(160, 220); }

void CarTopWidget::setLights(bool leftTurn, bool rightTurn,
                             bool lowBeam, bool highBeam, bool brake)
{
    if (leftTurn == m_lt && rightTurn == m_rt && lowBeam == m_low
        && highBeam == m_high && brake == m_brake)
        return;

    m_lt    = leftTurn;
    m_rt    = rightTurn;
    m_low   = lowBeam;
    m_high  = highBeam;
    m_brake = brake;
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
    // 大光晕 → 中层 → 高亮芯。三层叠起来才有"灯泡 + 光晕"的层次，
    // 单层渐变要么是一块平涂，要么是个硬边圆盘。
    drawBlob(p, c, rx * 2.6, ry * 2.6, col, 0.26 * power, true);
    drawBlob(p, c, rx * 1.6, ry * 1.6, col, 0.50 * power, true);
    drawBlob(p, c, rx * 1.0, ry * 1.0, col, 0.95 * power, true);
}

void CarTopWidget::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    if (m_pm.isNull())
        return;

    // 等比缩放、居中
    const QSizeF s = QSizeF(m_pm.size()).scaled(QSizeF(rect().size()),
                                                Qt::KeepAspectRatio);
    const QRectF dst((width() - s.width()) / 2.0, (height() - s.height()) / 2.0,
                     s.width(), s.height());

    p.drawPixmap(dst, m_pm, QRectF(m_pm.rect()));

    // 归一化坐标 → 屏幕坐标；半径也按同一套归一化单位给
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
    const QColor red  (0xFF, 0x24, 0x14);   // 刹车灯：红
    const QColor warm (0xFF, 0xEE, 0xC0);   // 近光：暖白
    const QColor cool (0xC8, 0xE0, 0xFF);   // 远光：冷白

    // ---- 尾灯：同侧"转向优先于刹车"，不然两种颜色叠成橙色 ----
    if (m_lt)         drawLamp(p, rearL, RX(TL_RX), RY(TL_RY), amber, 1.00);
    else if (m_brake) drawLamp(p, rearL, RX(TL_RX), RY(TL_RY), red,   0.92);

    if (m_rt)         drawLamp(p, rearR, RX(TL_RX), RY(TL_RY), amber, 1.00);
    else if (m_brake) drawLamp(p, rearR, RX(TL_RX), RY(TL_RY), red,   0.92);

    // ---- 前灯：远光更亮、往前铺得更远 ----
    if (m_high)
    {
        drawLamp(p, frontL, RX(HL_RX), RY(HL_RY), cool, 1.00);
        drawLamp(p, frontR, RX(HL_RX), RY(HL_RY), cool, 1.00);
        // 远光打在车头前方地面上的光锥（车头在画面下方，所以往 +y 铺）
        drawBlob(p, P(FRONT_L_X, FRONT_Y + 0.062), RX(HL_RX * 2.2), RY(HL_RY * 3.2),
                 cool, 0.34, true);
        drawBlob(p, P(FRONT_R_X, FRONT_Y + 0.062), RX(HL_RX * 2.2), RY(HL_RY * 3.2),
                 cool, 0.34, true);
    }
    else if (m_low)
    {
        drawLamp(p, frontL, RX(HL_RX * 0.95), RY(HL_RY * 0.95), warm, 0.88);
        drawLamp(p, frontR, RX(HL_RX * 0.95), RY(HL_RY * 0.95), warm, 0.88);
        // 近光落地光斑，比远光短很多
        drawBlob(p, P(FRONT_L_X, FRONT_Y + 0.042), RX(HL_RX * 1.7), RY(HL_RY * 1.9),
                 warm, 0.20, true);
        drawBlob(p, P(FRONT_R_X, FRONT_Y + 0.042), RX(HL_RX * 1.7), RY(HL_RY * 1.9),
                 warm, 0.20, true);
    }
}
