#ifndef VEHICLESTATUSDIALOG_H
#define VEHICLESTATUSDIALOG_H

#include <QDialog>

#include "cartopwidget.h"     // CarLights

QT_BEGIN_NAMESPACE
namespace Ui {
class VehicleStatusDialog;
}
QT_END_NAMESPACE

/**
 * 车身状态监控（独立子窗口）
 *
 * 为什么不塞在主窗口里：
 *   主窗口 1240×832 三栏，右侧那栏要塞速度表 + 车身图 + 一堆开关，
 *   车身图只能压到 220px 高，车糊成一条。拆出来之后两个窗口各占一块屏。
 *
 * 为什么用非模态（show 而不是 exec）：
 *   需求就是"一边打方向盘一边看车灯"。exec() 会起一个局部事件循环把父窗口锁死，
 *   鼠标点不到主窗口，方向盘就拖不动了。
 *
 * 灯 / 门 / 安全带状态存在哪：
 *   全部存在这个窗口的 QCheckBox 里，但【状态是全局唯一的一份】——
 *   窗口即使关掉（hide）对象也还在，复选框的 isChecked() 照样能读。
 *   所以主窗口的 readState() 直接问它要，不需要再做一份成员变量去同步。
 */
class VehicleStatusDialog : public QDialog
{
    Q_OBJECT

public:
    explicit VehicleStatusDialog(QWidget *parent = nullptr);
    ~VehicleStatusDialog() override;

    /// 从界面上的复选框读出一整套车身状态
    CarLights readUi() const;

    /**
     * 把"这一帧真正生效"的状态画到车身上。
     *
     * 注意传进来的不是复选框的值，而是 readState() 里被板子数据覆盖之后的 f：
     * 板子在线时灯是板子说了算的，车身图必须跟着板子走，不能跟着复选框走。
     *
     * @param fault      是否处于故障/事故状态
     * @param fromBoard  这一帧是不是来自板子。是的话把复选框也刷成板子的值，
     *                   免得用户看到"复选框没勾但灯亮着"。
     */
    void applyState(const CarLights &s, bool fault, bool fromBoard);

signals:
    /// 点了"模拟发生故障"
    void faultRequested();

private slots:
    void onUiToggled();          // 任意复选框/单选框变了
    void onOneSideChanged();     // "只开一侧" 勾上/取消，或左/右换了

private:
    /**
     * 转向灯这一组输入的可用性开关。
     *
     * 板子在线时 leftTurn / rightTurn 由板子上的物理按键（K1 / 编码器键）决定，
     * readState() 里会被 boardState 覆盖。如果复选框还能点，用户点一下会看到
     * 车身亮 100ms 然后被板子数据刷回去 —— 和方向盘按钮那个"闪一下弹回"一样。
     * 所以板子在线时把这一组整体禁用，只留"显示"。
     *
     * 不受影响的部分：双闪 / 近光 / 远光 / 示廓 / 雾灯 / 手刹 / 车门 / 安全带
     * —— 板子上没有对应传感器，仍然归面板管。
     */
    void setTurnInputsEnabled(bool on);

    Ui::VehicleStatusDialog *ui;
    bool m_fromBoard = false;    // 上一帧是不是板子说了算
};

#endif // VEHICLESTATUSDIALOG_H
