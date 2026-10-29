#ifndef COCKPITDIAL_H
#define COCKPITDIAL_H

#include <QDial>

/**
 * AMG 暗黑风格的旋钮（QDial 子类）
 *
 * 为什么继承 QDial 还要自己重写 paintEvent / 鼠标事件：
 *   QDial 在 Qt6 的 Fusion 样式里画的是一个浅蓝灰圆盘，而且**不吃 QPalette**
 *   （把 Window/Button/Light/Dark 全设成深灰，实测一点变化都没有；
 *    挂 QGraphicsColorizeEffect 也只能改强度、改不掉色相）。
 *   在暗色面板上它就是一颗突兀的蓝点。
 *
 *   所以这里保留 QDial 的语义（value/minimum/maximum/valueChanged/setValue），
 *   只把"长什么样"和"怎么拖"换成自己的实现——这也是线程/模型分离的常规做法，
 *   不是绕过控件。
 *
 * 角度约定沿用 QDial 的手感：
 *   12 点方向 = 中点，顺时针为正，扫角 270°（左下和右下各留 45° 缺口）。
 *   所以 -180 在左下缺口边、0 在正上、+180 在右下缺口边。
 */
class CockpitDial : public QDial
{
    Q_OBJECT
public:
    explicit CockpitDial(QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    double angleOf(const QPointF &p) const;    ///< 相对圆心极角，-180~180（0 = 3 点）
    void   setFromPoint(const QPointF &p);     ///< 把鼠标位置换算成 value

    bool m_drag = false;
};

#endif // COCKPITDIAL_H
