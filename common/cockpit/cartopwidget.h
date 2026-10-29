#ifndef CARTOPWIDGET_H
#define CARTOPWIDGET_H

#include <QPixmap>
#include <QWidget>

/**
 * 车身俯视状态监控（右侧那块）
 *
 * car_top.jpg 是把灯"烘"在图里的：尾灯是亮的红、大灯是亮的蓝白光带。
 * 所以"默认全灭"靠盖色块是盖不干净的（尾灯是竖条，圆形色块盖不住，还会在
 * 车身上留一块暗斑）。这里换成直接改像素：
 *
 *   「彩色程度」dev = max(r,g,b) - min(r,g,b)
 *   实测：银色车漆 dev 8~13，尾灯芯 dev 144，大灯芯 dev 59，地面蓝雾 dev 22。
 *   所以 dev ≤ 14 的一律不动（车身原样保留），dev 越大压得越狠，
 *   彩色灯被压成"熄火的暗灯壳"，车身一点不受影响。
 *
 * 然后谁亮，就在灯位上按 3 层椭圆叠辉光（Plus 混合才像发光）。
 *
 * 车头朝下（格栅、车标在下方），所以：
 *   尾灯在画面上方 → 刹车灯 / 转向灯
 *   大灯在画面下方 → 近光灯 / 远光灯
 *
 * 灯位坐标是相对"裁紧后的车身图"的归一化值，用 0.1 网格叠图实测过。
 * 换了车图要重新量。
 */
class CarTopWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CarTopWidget(QWidget *parent = nullptr);

    /// 五个灯的开/关。enabled=false 时对应位置完全不发光（默认状态）
    void setLights(bool leftTurn, bool rightTurn,
                   bool lowBeam,  bool highBeam, bool brake);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    /// 画一团椭圆渐变。add=true 用 Plus（加法混合，才是真的"发光"）
    void drawBlob(QPainter &p, const QPointF &c, qreal rx, qreal ry,
                  const QColor &col, qreal alpha, bool add) const;

    /// 一处灯具的完整辉光：大光晕 + 中层 + 高亮芯
    void drawLamp(QPainter &p, const QPointF &c,
                  qreal rx, qreal ry, const QColor &col, qreal power) const;

    QPixmap m_pm;

    bool m_lt = false;      // 左转向
    bool m_rt = false;      // 右转向
    bool m_low = false;     // 近光
    bool m_high = false;    // 远光
    bool m_brake = false;   // 刹车灯

    // ---- 灯位（相对裁紧后的车身图，0~1）----
    static constexpr double REAR_L_X = 0.345;
    static constexpr double REAR_R_X = 0.655;
    static constexpr double REAR_Y   = 0.160;

    static constexpr double FRONT_L_X = 0.340;
    static constexpr double FRONT_R_X = 0.660;
    static constexpr double FRONT_Y   = 0.832;
};

#endif // CARTOPWIDGET_H
