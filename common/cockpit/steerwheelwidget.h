#ifndef STEERWHEELWIDGET_H
#define STEERWHEELWIDGET_H

#include <QWidget>
#include <QPixmap>

/**
 * 方向盘可视化控件（AMG 暗黑风格）—— 可拖动旋转
 *
 * 贴图部分（第 7 课 graphicsView + 旋转那套思路，换成 QPainter 实现）：
 *   1. 圆形裁剪 —— 图片是 1920x1920 的方图，直接旋转会露出四个方角，
 *      所以必须 setClipPath(圆) 再画；
 *   2. 圆形对齐 —— 贴图里方向盘只占画幅 88%，直接铺满会小一圈、
 *      和外面的金属环之间留一道亮边。所以按 IMG_* 三个比例把
 *      "图里那个圆"放大到正好等于控件半径。
 *   （原来还有第 3 条"12 点回正标"红色三角，已经去掉了 —— 方向盘本身有辐条，
 *     转没转正一眼就看得出来，那个三角是多余的。）
 *
 * 交互部分（对应第 7 课 "QDial 驱动 setRotation" 那条链路）：
 *   本控件自己就是那个 "Dial" —— 按住方向盘拖，按鼠标绕圆心的极角变化改角度。
 *   外部也可以调 setAngle() 驱动它（QDial 的 valueChanged 就接到这里）。
 *   拖动是"跟手"的：鼠标转过 30°，画面也转过 30°，但内部角度只变 10°，
 *   因为 VISUAL_RATIO = 3（真车方向盘左右各 1.5 圈）。
 */
class SteerWheelWidget : public QWidget
{
    Q_OBJECT
public:
    explicit SteerWheelWidget(QWidget *parent = nullptr);

    void setAngle(int deg);          ///< 协议角度 -180 ~ +180（不发信号）
    int  angle() const { return m_deg; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    /// 用户拖动/滚轮改了角度。值已经 clamp 到 -180~+180。
    void angleChanged(int deg);
    /// 用户松手。外部可以用它做"松手后回正"之类的动作。
    void dragFinished(int deg);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void mouseDoubleClickEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void   drawFallback(QPainter &p, qreal r);   ///< 图片缺失时的兜底画法
    qreal  wheelRadius() const;                  ///< 方向盘（不含外圈）的半径
    double pointerAngle(const QPointF &p) const; ///< 鼠标相对圆心的极角 -180~180
    void   applyDeg(int deg);                    ///< 改角度 + 重绘 + 发信号

    QPixmap m_pm;
    int     m_deg = 0;

    // 拖动状态
    bool    m_dragging  = false;
    double  m_lastAngle = 0.0;   // 上一次鼠标极角，用来算增量
    double  m_accum     = 0.0;   // 本次按下累计转过的"视觉角度"
    int     m_pressDeg  = 0;     // 按下时的 m_deg

    // ---- 视觉参数（想微调外观改这里就行）----
    static constexpr double VISUAL_RATIO   = 3.0;    // 协议 ±180° → 视觉 ±540°
    static constexpr double IMG_WHEEL_DIA  = 0.880;  // 方向盘外径 / 图幅
    static constexpr double IMG_CX         = 0.491;  // 圆心 x / 图幅
    static constexpr double IMG_CY         = 0.468;  // 圆心 y / 图幅
};

#endif // STEERWHEELWIDGET_H
