#ifndef SPEEDDIALWIDGET_H
#define SPEEDDIALWIDGET_H

#include <QWidget>
#include <QPixmap>

/**
 * 速度表盘（AMG 暗黑风格）
 *
 * speed_dial.jpg 是一张 1080x1080 的仪表底图，刻度 0~240 已经印在图上，
 * 控制这边只负责：把底图对到控件圆心 → 画红色指针 → 画中央红色数字。
 *
 * 指针角度换算（Qt 的 rotate：0° = 3 点方向，顺时针为正）：
 *     angle = START_DEG + speed / MAX_KMH * SWEEP_DEG
 * 这两个常量是按底图实测出来的：
 *   0 km/h   → 约 143°（左下，7 点半方向）
 *   240 km/h → 约 47° （右下，4 点半方向）
 * 如果指针和印刷刻度对不上，只改下面两个数字即可，不用动代码逻辑。
 */
class SpeedDialWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SpeedDialWidget(QWidget *parent = nullptr);

    void  setSpeed(double kmh);
    void  setMaxKmh(double v);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    void drawFallback(QPainter &p, qreal r);

    QPixmap m_pm;
    double  m_speed  = 0.0;
    double  m_maxKmh = 240.0;

    // ---- 视觉参数（按 speed_dial.jpg 实测标定，误差 <1.5°）----
    // 标定方法：在底图上量出 0 / 100 / 240 三处印刷刻度的角度，
    // 0°→137.5°、100→246.7°、240→39.6°，两点拟合得每 20km/h ≈ 21.83°。
    static constexpr double START_DEG     = 137.5;  // 0 km/h 对应角度
    static constexpr double SWEEP_DEG     = 262.0;  // 0 → 240 扫过的角度
    static constexpr double IMG_DIAL_DIA  = 0.845;  // 表盘外径 / 图幅
    static constexpr double IMG_CX        = 0.505;  // 圆心 x / 图幅
    static constexpr double IMG_CY        = 0.479;  // 圆心 y / 图幅
};

#endif // SPEEDDIALWIDGET_H
