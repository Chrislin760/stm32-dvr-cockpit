#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QTcpSocket>
#include <QTimer>
#include <QStringList>
#include "protocol.h"
#include "boardlink.h"
QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

class VehicleStatusDialog;
class MusicPlayerDialog;

class Widget : public QWidget
{
    Q_OBJECT

public:
    explicit Widget(QWidget *parent = nullptr);
    ~Widget() override;

private slots:
    void on_connectBtn_clicked();

    void on_leftBtn_clicked();

    void on_rightBtn_clicked();

    // 4-A4：猛打 —— 一下打 90°（普通"左打/右打"是 30°）
    void on_leftHardBtn_clicked();
    void on_rightHardBtn_clicked();

    void on_resetBtn_clicked();
    void sendFrame();
    void onBoardStateReady(const BoardState &state); // 收到一帧板子数据
    void onBoardDisconnected();                      // 串口被拔/出错
    void onOfflineTimeout();

    void on_portOpenBtn_clicked();

    void onScanTimeout();             // 1s 扫一次串口列表 + 尝试自动重连

    // ---- 方向盘交互（第7课 Dial 驱动旋转那条链路）----
    void onWheelDragged(int deg);     // 鼠标直接拖方向盘
    void onWheelDialMoved(int v);     // 拖右下角的小旋钮

    // ---- 车身状态面板（4-B：拆成独立非模态子窗口）----
    void on_btn_openVehicleStatus_clicked();

    // ---- 车载音乐（4-G：第4课 QMediaPlayer + 第5课多窗体）----
    void on_btn_openMusic_clicked();

    // ---- 4-A4：模拟发生故障 ----
    void onVehicleFaultRequested();   // 子窗口点了"模拟发生故障" / 手刹高速事故复用它
    void clearVehicleFault();         // 3 秒后自动恢复

    // ---- 4-F：路面条件切换 ----
    void onRoadChanged(int idx);

private:
    Ui::Widget *ui;
    QTcpSocket* socket;
    QTimer* sendTimer;
    int wheel=0;

    // 车辆当前速度（km/h）。它不是一个"用户随便设"的值，而是由下面的
    // updateDynamics() 每帧积分算出来的 —— 和现实一样，你只能通过踏板/档位影响它。
    double m_speed = 0.0;

    void readState(CarFrame& f);

    /**
     * 纵向动力学：根据油门/刹车/离合/档位/手刹 更新 m_speed。
     *
     * dt 是这一帧代表的真实时间（秒），从 sendTimer 的间隔算出来。
     * 之所以要传 dt 而不是写死，是为了让"改发送频率"不会导致"车跑得更快"。
     *
     * 模型：发动机驱动力（低速扭矩限制 + 高速功率限制）
     *     − 行驶阻力（滚动 + 风阻 + 发动机制动）
     *     − 制动（脚刹 + 手刹）
     * 详见 .cpp 里的实现说明。
     */
    void updateDynamics(CarFrame& f, double dt);
    BoardLink *board       = nullptr; // 串口封装对象
    BoardState boardState;            // 最近一次收到的板子状态
    bool boardOnline       = false;   // 板子当前是否在线
    QTimer *offlineTimer   = nullptr; // 离线判定定时器（800ms 没收到帧就算离线）

    QTimer  *scanTimer     = nullptr; // 串口热插拔扫描定时器（1s）
    QStringList m_lastPorts;          // 上次扫到的端口列表，用于判断是否需要刷新 UI
    QString  m_lastPort;              // 上次成功打开的端口名，用于自动重连
    bool     m_autoReconnect = false; // 用户意愿：true=允许自动重连，false=用户主动断开了

    void refreshPortCombo();          // 重新枚举串口填进下拉框
    void syncWheelUi();               // 把 wheel 变量同步到 方向盘/旋钮/文字 三处

    // 板子在线时，方向盘这一类输入（拖盘子 / 转角旋钮 / 5 个按钮）必须整体禁用。
    //
    // 之前只靠 readState() 里 `if (boardOnline) f.wheel = boardState.wheel;` 覆盖，
    // 结果是：按一下"左打"，syncWheelUi() 立刻把盘子转过去，下一帧（100ms 后）
    // 又被板子数据覆盖回正 —— 用户看到的是"闪一下然后弹回去"，
    // 既像 bug，又让人以为按钮坏了。
    //
    // 现在的做法：板子一接管就把这些控件 setEnabled(false)，
    // 按钮在 QSS 的 QPushButton:disabled 下会变暗，用户一眼就知道"这块现在不归我管"。
    // 断开/超时/拔线后立刻恢复。
    void setSteerInputEnabled(bool on);

    // 车身状态面板。构造时就把对象建好但【不 show】：
    // 车门/安全带/灯的复选框状态存在这个对象里，主窗口 readState() 随时能读，
    // 不需要在主窗口再养一份 bool 去跟它同步，也不怕窗口没打开时读到空指针。
    VehicleStatusDialog *m_vehicleDlg = nullptr;

    // 4-G：车载音乐播放器。和车身面板一样的模式：构造时建好但不 show，
    // 点按钮才弹出来。非模态，可以一边开车一边听歌。
    MusicPlayerDialog *m_musicDlg = nullptr;

    // 4-A4：故障注入。点击后 3 秒内强制：
    //   双闪 + 刹车灯 + 刹车到底（速度会掉得很快）+ 帧里 fault = true
    // 3 秒后自动恢复，模拟"突然出故障、驾驶员紧急处置完"的完整过程。
    // 4-F 起也用作"手刹高速事故"的归宿 —— 拉手刹超过 40km/h 直接进这个态。
    bool    m_faultActive = false;
    QTimer *m_faultTimer  = nullptr;

    // ---- 4-F：刹车真实化（非线性踏板 + 抓地力 + ABS）+ 路面条件 ----
    // 轮胎附着系数 μ。干燥沥青 0.85 / 湿滑 0.55 / 积雪 0.25 / 结冰 0.10。
    // 直接决定最大减速度（μ·g）和 ABS 何时介入。切换由 onRoadChanged 改。
    double m_mu = 0.85;
    // 上一帧的刹车踏板位置（0~100），用来算"踩踏速率" → 判急刹。
    // 急刹不是看踏板在哪，是看踏板【变化得多快】 —— 一脚跺下去和慢慢推到同一位
    // 置，位置一样但速率天差地别。
    int     m_brakePrev    = 0;
    double  m_brakeRate    = 0;     // %/s
    bool    m_panicBrake   = false; // 踩踏速率 > 120%/s 且踏板 > 70%
    // 方向盘猛打检测：和急刹同理，看帧间变化量而不是绝对位置。
    // 一次"左猛打/右猛打"按钮 = 90°/帧，快速拖动也能到 60°+。
    int     m_wheelPrev    = 0;
    bool    m_hardSteer    = false; // 帧间变化 > 60°
    // ABS 是否正在介入（请求制动力超过轮胎抓地力）。只影响仪表灯 + 减速度上限，
    // 不进协议 —— 它是仿真器内部的诊断量，落库没意义。
    bool    m_absActive    = false;
    // 事故原因（用于界面提示）。空 = 没事故。
    QString m_faultReason;
};
#endif // WIDGET_H
