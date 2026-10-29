#ifndef STEERWHEELWIDGET_H
#define STEERWHEELWIDGET_H

#include <QWidget>
#include <QPixmap>

/**
 * 方向盘可视化控件（AMG 暗黑风格）
 *
 * 用 resource 里的 wheel.jpg 做贴图：
 *   1. 圆形裁剪 —— 图片是 1080x1080 的方图，直接旋转会露出四个方角，
 *      所以必须 setClipPath(圆) 再画，这是 3-D 教程里踩过的坑；
 *   2. 圆形对齐 —— 贴图里方向盘只占画幅 88%，直接铺满会小一圈、
 *      和外面的金属环之间留一道亮边。所以按 IMG_* 三个比例把
 *      "图里那个圆"放大到正好等于控件半径；
 *   3. 12 点回正标 —— 固定不转的红色指针，让肉眼能判断当前打了多少度。
 *
 * 角度换算：协议 CarFrame::wheel 是 -180~+180（见 common/protocol.h），
 * 真车方向盘左右各 1.5 圈，所以视觉上乘 VISUAL_RATIO。
 */
class SteerWheelWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SteerWheelWidget(QWidget *parent = nullptr);

    void setAngle(int deg);          ///< 协议角度 -180 ~ +180
    int  angle() const { return m_deg; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void drawFallback(QPainter &p, qreal r);   ///< 图片缺失时的兜底画法

    QPixmap m_pm;
    int     m_deg = 0;

    // ---- 视觉参数（想微调外观改这里就行）----
    static constexpr double VISUAL_RATIO   = 3.0;    // 协议 ±180° → 视觉 ±540°
    static constexpr double IMG_WHEEL_DIA  = 0.880;  // 方向盘外径 / 图幅
    static constexpr double IMG_CX         = 0.491;  // 圆心 x / 图幅
    static constexpr double IMG_CY         = 0.468;  // 圆心 y / 图幅
};

#endif // STEERWHEELWIDGET_H
