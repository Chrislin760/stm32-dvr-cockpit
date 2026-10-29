#ifndef GEARPLATEWIDGET_H
#define GEARPLATEWIDGET_H

#include <QMap>
#include <QPixmap>
#include <QWidget>

class QRadioButton;

/**
 * 5 速手动挡位底板（AMG 暗黑风格）
 *
 * gear_plate.jpg 上已经刻好了 1 3 5 / N / 2 4 R 的 H 型槽位，
 * 这个控件只负责：
 *   - 铺底图；
 *   - 在当前挡位处点一颗红色发光球；
 *   - 处理鼠标点击 → 切换到对应挡位。
 *
 * 为什么还要 QRadioButton：
 *   Widget::readState() 里是用 `ui->gear1->isChecked()` 读挡位的（3-C 之前就写好）。
 *   为了不动那段代码，这里把 7 个 QRadioButton 通过 bindRadio() 绑进来，
 *   控件被点击时反过来去 setChecked(true)，readState() 一行都不用改。
 *   这些 radio 在 .ui 里是隐藏的，用户只看得到底板上的红球。
 *
 * 挡位编码跟协议保持一致：0 = N，1~5 = 前进挡，6 = R。
 */
class GearPlateWidget : public QWidget
{
    Q_OBJECT
public:
    explicit GearPlateWidget(QWidget *parent = nullptr);

    void bindRadio(QRadioButton *r, int gearCode);
    void setActive(int gearCode);          ///< 外部同步（比如从协议回读）
    int  active() const { return m_active; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    void gearChanged(int gearCode);

protected:
    void paintEvent(QPaintEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;

private:
    QPointF normPos(int gearCode) const;   ///< 挡位球在底图上的归一化坐标

    QPixmap m_pm;
    QMap<int, QRadioButton *> m_radios;
    int   m_active = 0;

    // 底图四周留了一圈深灰背景，直接铺满会在面板上露出一块浅灰方底。
    // 这里把画面裁到"金属板"上（按 gear_plate.jpg 实测的归一化范围）。
    static constexpr double CROP_X0 = 0.186;
    static constexpr double CROP_Y0 = 0.150;
    static constexpr double CROP_W  = 0.628;
    static constexpr double CROP_H  = 0.672;
};

#endif // GEARPLATEWIDGET_H
