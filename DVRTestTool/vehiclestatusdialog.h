#ifndef VEHICLESTATUSDIALOG_H
#define VEHICLESTATUSDIALOG_H

#include <QDialog>

QT_BEGIN_NAMESPACE
namespace Ui {
class VehicleStatusDialog;
}
QT_END_NAMESPACE

/**
 * 车身状态监控（独立子窗口）
 *
 * 为什么从主窗口里拆出来：
 *   主窗口 1240×832 三栏，右侧那栏要塞速度表 + 车身图 + 四个灯开关，
 *   车身图只能压到 220px 高，车模糊成一条。拆出来之后两个窗口各占一块屏，
 *   主窗口专心开车（方向盘/油门/挡位），这块专心看车。
 *
 * 为什么要用非模态（show 而不是 exec）：
 *   需求就是"一边打方向盘一边看车灯"。exec() 会起一个局部事件循环把父窗口锁死，
 *   鼠标点不到主窗口，方向盘就拖不动了。show() 只是把窗口显示出来，
 *   两个窗口各自处理自己的事件，互不阻塞。
 *
 * 灯状态存在哪：
 *   四个 QCheckBox 是这个窗口的成员，但【状态是全局唯一的一份】——
 *   窗口即使关掉（hide）对象也还在，复选框的 isChecked() 照样能读。
 *   所以主窗口的 readState() 直接问它要，不需要再做一份成员变量去同步。
 */
class VehicleStatusDialog : public QDialog
{
    Q_OBJECT

public:
    explicit VehicleStatusDialog(QWidget *parent = nullptr);
    ~VehicleStatusDialog() override;

    // ---- 给主窗口 readState() 用的取值接口 ----
    bool leftTurn()  const;
    bool rightTurn() const;
    bool lowBeam()   const;
    bool highBeam()  const;

    /**
     * 把"这一帧真正生效"的灯态画到车身上。
     *
     * 注意传进来的不是复选框的值，而是 readState() 里被板子数据覆盖之后的 f：
     * 板子在线时灯是板子说了算的，车身图必须跟着板子走，不能跟着复选框走，
     * 否则会出现"复选框勾着、车身不亮"的错位。
     *
     * @param fromBoard 这一帧的灯态是不是来自板子。是的话把复选框也刷成板子的值，
     *                  免得用户看到"复选框没勾但灯亮着"。
     */
    void applyLightState(bool lt, bool rt, bool low, bool high,
                         bool brake, bool fromBoard);

private:
    Ui::VehicleStatusDialog *ui;
    bool m_brake = false;   // 刹车灯是踏板驱动的，没有复选框，单独存一份
};

#endif // VEHICLESTATUSDIALOG_H
