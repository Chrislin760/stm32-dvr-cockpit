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
     * 注意传进来的不是复选框的值，而是 readState() 里被板子数据覆盖、
     * 并且已经过"现实联动归一化"之后的 f：
     * 板子在线时灯是板子说了算的，车身图必须跟着板子走，不能跟着复选框走。
     *
     * @param fault      是否处于故障/事故状态
     * @param fromBoard  这一帧是不是来自板子。是的话把复选框也刷成板子的值，
     *                   免得用户看到"复选框没勾但灯亮着"。
     * @param speedKmh   这一帧的车速。报警判断要用（车门/安全带都跟车速有关）——
     *                   注意这是"整车状态"的一部分，别指望对话框自己去问主窗口。
     */
    void applyState(const CarLights &s, bool fault, bool fromBoard,
                    double speedKmh = 0.0);

    /**
     * 键盘驾驶用：直接拉 / 松手刹。
     *
     * 为什么不让键盘自己去点复选框：
     *   复选框的勾选状态是全局唯一的一份，绕过去改 UI 会漏掉
     *   onUiToggled() 里那套"现实联动归一化"（手刹亮刹车灯、
     *   车身图重画）。所以入口留在这里，键盘只负责喊一声。
     *
     * 用 QSignalBlocker 挡住 toggled 再手动调 onUiToggled()，
     * 是为了保证"状态改完了才触发一次重画"，不会中途画两遍。
     */
    void setHandbrake(bool on);

signals:
    /// 点了"模拟发生故障"
    void faultRequested();

private slots:
    void onUiToggled();          // 任意复选框/单选框变了
    void onOneSideChanged();     // "只开一侧" 勾上/取消，或左/右换了

private:
    /**
     * 按现实规则生成报警文字（空字符串 = 无报警）。
     *
     * 两条规则都跟车速挂钩，这是它们和"灯"最大的区别：
     *   车停着开门、车停着不系安全带，都是完全正常的操作，不该报警；
     *   车跑起来（>5km/h）才叫"行驶中"，才有危险。
     *
     *   车门：>5 km/h 且任意一扇门开着 —— 真车会"叮叮叮"响，仪表盘亮门未关灯
     *   安全带：>20 km/h 且有人没系 —— 法规要求 20km/h 起提醒，
     *          所以低速挪车时一直响是不正常的（很多车 20 以上才叫）
     */
    QString buildWarning(const CarLights &s, double speedKmh) const;

    /**
     * 把一整套状态写回复选框（用 QSignalBlocker 挡住 toggled，不会递归）。
     *
     * 两处用到：
     *   applyState() 里 fromBoard 分支 —— 板子说了算，复选框跟着板子走；
     *   onUiToggled()  —— 归一化（远光带近光、双闪压转向…）的结果写回去，
     *                     免得用户看到"远光勾着、近光没勾，近光却亮着"。
     */
    void setUiFromState(const CarLights &s);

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

    // 上一帧的报警文字。applyState 是 10Hz，报警文字不变时不要每帧
    // 都 setText —— 那会触发无谓的样式重算和重绘。
    QString m_lastWarn;

    // 刹车灯 / 倒车灯这两个"没有对应复选框"的状态，记一份最近值。
    // 原因：用户点任意一个复选框时 onUiToggled() 会拿 readUi() 重画车身，
    // 而 readUi() 读不到刹车灯和倒车灯（它们由踏板和档位决定），
    // 不记这一份的话，画面上的刹车灯会灭 100ms 再亮回来 —— 看起来很脏。
    bool m_liveBrake   = false;
    bool m_liveReverse = false;
};

#endif // VEHICLESTATUSDIALOG_H
