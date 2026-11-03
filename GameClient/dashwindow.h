#ifndef DASHWINDOW_H
#define DASHWINDOW_H

#include <QWidget>
#include <QTcpSocket>
#include <QMap>

#include "cartopwidget.h"     // CarLights（车身图的状态包）
#include "protocol.h"         // CarFrame（协议帧）

class QLabel;

QT_BEGIN_NAMESPACE
namespace Ui {
class DashWindow;
}
QT_END_NAMESPACE

/**
 * 行车记录仪仪表盘（GameClient 主窗口）—— 只读显示端。
 *
 * 角色：模拟器(采集) → 服务器(落库 + 转发) → 这里(显示)。
 * 它不产生任何数据，只是把服务器转发过来的帧画出来。
 *
 * 为什么是"只读"：
 *   DVRTestTool 是可操作座舱（能拖方向盘、踩踏板、点灯），
 *   这里是"看盘的那一端"，所有控件都禁用输入 —— 速度表/挡位牌/方向盘/车身图
 *   全部只接收 set* 调用，不接受鼠标。
 *
 * 跟 DVRTestTool 共用同一套 common/cockpit 控件（SpeedDial / GearPlate /
 * CarTop / SteerWheel），这正是把它们抽到 common/ 里的红利：
 *   同一套绘制代码，一端可写、一端只读，靠调用方决定行为。
 */
class DashWindow : public QWidget
{
    Q_OBJECT

public:
    explicit DashWindow(QTcpSocket* sock, QWidget *parent = nullptr);
    ~DashWindow();

private slots:
    void readyReadSlot();

private:
    Ui::DashWindow *ui;
    QTcpSocket* socket;

    // 接收缓冲区：TCP 是字节流，一次 readyRead 可能只有半帧，也可能好几帧粘一起。
    // 所以不能"读一次当一帧"，必须攒到缓冲区里再按长度前缀切（见 protocol.h 的 takeFrames）。
    QByteArray m_rxBuffer;

    /**
     * 中屏顶部那一排状态灯。
     *
     * 为什么用代码生成而不是在 .ui 里摆十个 QLabel：
     *   十个灯的样式完全一样，只有文字和点亮颜色不同。摆在 .ui 里就是十份
     *   重复的 styleSheet 字符串，加一个灯要改三处；用表驱动生成，
     *   加灯只需在初始化表里加一行。
     *
     * 为什么用"亮/灭两套样式"而不是 setVisible：
     *   真车仪表盘的指示灯是"暗着但看得见轮廓"，熄灭时完全消失会让人
     *   以为这个功能不存在。所以熄灭态保留深色底和灰字，点亮时换主题色。
     */
    struct Lamp {
        QLabel *widget = nullptr;
        QString color;      // 点亮色
        bool    on = false; // 上一次的状态，用来避免每帧重刷样式
    };
    QMap<QString, Lamp> m_lamps;

    void buildLamps();                       // 按初始化表创建灯泡并挂进 indicatorRow
    void setLamp(const QString &key, bool on);
    void refreshLamps(const CarFrame &f, const CarLights &disp);

    void refresh(const CarFrame& f);
};

#endif // DASHWINDOW_H
