#ifndef WIDGET_H
#define WIDGET_H

#include <QWidget>
#include <QTcpSocket>
#include <QTimer>
#include <QStringList>
#include <QPointer>
#include "protocol.h"
#include "boardlink.h"
QT_BEGIN_NAMESPACE
namespace Ui {
class Widget;
}
QT_END_NAMESPACE

class QMessageBox;
class VehicleStatusDialog;
class MusicPlayerDialog;
class ReverseRadarDialog;
class EventLog;
class EventLogDialog;

class Widget : public QWidget
{
    Q_OBJECT

public:
    explicit Widget(QWidget *parent = nullptr);
    ~Widget() override;

protected:
    /**
     * 键盘驾驶（第 2 课事件机制）
     *
     * 为什么不用 QShortcut / QAction 快捷键：
     *   快捷键是"按一下触发一次"，油门刹车需要的是"按住就一直给"，
     *   语义对不上。这里自己维护按键按下状态 + 20ms 定时器扫描，
     *   才是"踏板被踩着"的正确抽象。
     *
     * 为什么不用 isAutoRepeat()：
     *   Windows 的按键重复有约 250ms 首次延迟，按住 W 会先顿一下才开始加速，
     *   手感很差。自己开定时器就没有这个延迟。
     *   （isAutoRepeat 依然要实现 —— 收到长按重复事件时直接吞掉，
     *     否则会被 QWidget 默认实现忽略，也可能误触发别的分支。）
     */
    void keyPressEvent(QKeyEvent *e) override;
    void keyReleaseEvent(QKeyEvent *e) override;

    /**
     * 应用级事件过滤器 —— 把驾驶键从"焦点争夺战"里抢出来。
     *
     * 为什么需要：keyPressEvent 只有在【本窗口收到键盘事件】时才被调用，
     * 而焦点落到谁身上是由 Qt 自己决定的：
     *   · 焦点在 QLineEdit（IP / 端口输入框）→ 字母键被当成文字输入，驾驶全废；
     *   · 焦点在 QPushButton → 空格变成"点击这个按钮"（点过日志按钮之后，
     *     按空格打开的是日志窗口，而不是拉手刹）；
     *   · 焦点在 QComboBox / QScrollBar → 方向键被它们吃掉。
     * 用户看到的现象就是"按键时好时坏，本来有效果，后来再按就没用了"。
     *
     * 装到 qApp 上之后，键盘事件在送达具体控件【之前】先经过这里：
     * 只要是驾驶键、且主窗口是活动窗口，就直接交给驾驶逻辑并吞掉，
     * 谁都抢不走。文本输入框例外（用户真的在输 IP）。
     */
    bool eventFilter(QObject *obj, QEvent *ev) override;

    /// 窗口失去激活时松开所有驾驶键（见 .cpp 里的说明）
    void changeEvent(QEvent *ev) override;

    /// 关窗确认（第 2 课 closeEvent + event->ignore()）
    void closeEvent(QCloseEvent *e) override;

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

    // ---- 行车日志（第6课 SQLite）----
    void on_btn_openLog_clicked();

    // ---- 倒车雷达影像（纯 QPainter 自绘 + R 挡联动）----
    void on_btn_openReverseRadar_clicked();

    // ---- 挡位：自动挡开关（按车速自动升降挡）----
    void on_autoGearCheck_toggled(bool on);

    /// 20ms 扫一次"哪些驾驶键还按着"，把踏板/方向盘推过去
    void onKeyDriveTick();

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

    /**
     * 刷新板载传感器显示（车内温度 / 倒车雷达）。
     *
     * 单独抽出来是因为它有自己的"省电"逻辑：温度只在文本变化时 setText，
     * 雷达颜色只在状态翻转时才重刷 QSS。塞在 onBoardStateReady 里
     * 会让那个函数既管连接状态又管数据显示，职责打架。
     */
    void updateSensorUi(const BoardState &s);

    /// 设置倒车雷达告警态（同时改文字和颜色，颜色走 QSS 动态属性）
    void setRadarAlert(bool on, const QString &text);

    /// 板子离线/断开时把传感器读数清成 "--"（三处掉线路径共用）
    void resetSensorUi();

    QTimer  *scanTimer     = nullptr; // 串口热插拔扫描定时器（1s）
    QStringList m_lastPorts;          // 上次扫到的端口列表，用于判断是否需要刷新 UI
    QString  m_lastPort;              // 上次成功打开的端口名，用于自动重连
    bool     m_autoReconnect = false; // 用户意愿：true=允许自动重连，false=用户主动断开了

    void refreshPortCombo();          // 重新枚举串口填进下拉框
    void syncWheelUi();               // 把 wheel 变量同步到 方向盘/旋钮/文字 三处

    /**
     * 按协议档位值切档：0=空挡，1~5=前进挡，6=倒挡。
     *
     * 7 个 QRadioButton 藏在 gearRadiosHost 里（界面上不可见），
     * 由它们负责"互斥"这件事 —— 同一父控件下的 radio 默认 autoExclusive，
     * setChecked(true) 会自动把别的取消掉，不用自己写循环。
     * 界面上看到的是 gearPlate 挡位底板，所以要额外同步一次 setActive()。
     *
     * 注意：这个函数【不校验】换挡规则，内部（自动挡、程序纠正）用它。
     * 用户发起的换挡一律走 requestGear()。
     */
    void selectGear(int idx);

    /* ================= 换挡规则 / 自动挡 =================
     *
     * 这三条是照老师那份示例的行为对齐的，也是真车的规则：
     *   ① 换挡必须踩离合（目标挡位是空挡时除外，回空挡随时可以）；
     *   ② 手动挡模式下，车还在动的时候只能切空挡或倒挡，
     *      不能从 3 挡直接跳到 5 挡 —— 那是模拟器才会有的操作；
     *   ③ 自动挡模式下挡位由车速决定，挡位牌只显示不接受点击。
     *
     * 为什么要单独一个 requestGear()：
     *   挡位有两条输入路径（点挡位牌 / 键盘 0~R）。如果把校验分别写在
     *   两处，早晚会漏一个。统一收口到一个函数，两条路径都调它，
     *   规则就只有一份。
     */
    void requestGear(int idx);

    /// 自动挡：按车速决定升挡还是降挡（带 8km/h 迟滞，避免来回跳）
    void updateAutoGear();

    /// 当前生效的挡位（0=N,1~5=前进,6=R）。自动挡用它当状态机
    int  m_gearCur = 1;

    /// requestGear 的重入保护：拒绝时要把它改回原挡，会再次触发 gearChanged
    bool m_gearGuard = false;

    /// 挡位下方那行提示（换挡被拒时变红，1.6 秒后自动恢复常态文字）
    void showGearHint(const QString &text, bool warn);
    void refreshGearHint();                 // 按当前模式/挡位还原常态文字
    QTimer *m_hintTimer = nullptr;

    /// 上一帧的手刹状态，用来判"刚拉起"这个动作
    bool m_handbrakePrev = false;

    /* ================= 配置持久化 =================
     *
     * 存的是"下次启动还用得上"的东西：自动挡开关、路面条件、
     * 服务器地址端口、上次连上的串口。全是几行 ini，不值得上数据库。
     *
     * 文件放在 exe 同目录（drv_config.ini），和 drive_events.db、
     * 歌单 dat 一个思路 —— 拷走整个文件夹，配置跟着走。
     */
    void loadConfig();
    void saveConfig();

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

    /* ================= 倒车雷达影像 =================
     *
     * 同样"构造时建好、不 show"：它的画面完全由 syncState() 推数据 + update()
     * 驱动，不需要像车身面板那样被 readState() 反读，所以也可以改成懒加载；
     * 但保持和另外三个子窗口一致的写法，读代码的人不用记两套规则。
     */
    ReverseRadarDialog *m_reverseDlg = nullptr;

    /// 这个窗口是不是"挂 R 挡自动拉起来的"。
    ///
    /// 区分它的原因：用户手动点按钮打开的窗口，在切出 R 挡时不该被强行关掉 ——
    /// 那是在抢用户的操作权。只有我们自己弹出来的，才由我们负责收回去。
    bool m_reverseShownByR = false;

    /// 上一帧挡位是不是 R（判断"进入 R 挡"这个上升沿）
    bool m_gearWasR = false;

    /**
     * 把当前帧同步给倒车雷达影像，并处理 R 挡联动。
     *
     * 放在 sendFrame() 里调用（10Hz），而不是让子窗口自己去轮询主窗口 ——
     * 子窗口因此完全不需要知道挡位存在哪、雷达状态在哪，只接收四个数值。
     */
    void syncReverseRadar(const CarFrame &f);

    // 4-A4：故障注入。点击后 3 秒内强制：
    //   双闪 + 刹车灯 + 刹车到底（速度会掉得很快）+ 帧里 fault = true
    // 3 秒后自动恢复，模拟"突然出故障、驾驶员紧急处置完"的完整过程。
    // 4-F 起也用作"手刹高速事故"的归宿 —— 拉手刹超过 40km/h 直接进这个态。
    bool    m_faultActive = false;
    QTimer *m_faultTimer  = nullptr;

    /**
     * 统一的事故入口：置故障态 + 记原因 + 3 秒计时 + 弹警示框。
     *
     * 为什么抽成一个函数：能触发失控的地方有三处 ——
     * 车身面板的"模拟故障"按钮、高速拉手刹、低附着路面急刹/猛打。
     * 原来三处各写一遍 m_faultActive/m_faultReason/m_faultTimer，
     * 加个弹窗就要改三遍，漏一处就是"有时候弹有时候不弹"。
     */
    void beginFault(const QString &reason);

    /// 弹"车辆失控"警示框（非阻塞，见 .cpp 里 exec 与 open 的区别）
    void showFaultDialog();

    // 用 QPointer 而不是裸指针：QMessageBox 设了 WA_DeleteOnClose，
    // 用户点"知道了"时窗口会自己 deleteLater。裸指针这时就悬空了，
    // 3 秒后 clearVehicleFault 再 close() 一次就是野指针崩溃。
    // QPointer 在对象销毁时自动置空，判断一下就行。
    QPointer<QMessageBox> m_faultBox;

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

    /* ================= 行车日志（第6课 SQLite） ================= */

    EventLog       *m_eventLog = nullptr;  // 数据库封装，本对象拥有
    EventLogDialog *m_logDlg   = nullptr;  // 日志窗口，构造时建好但不 show

    /**
     * 事件边沿检测 —— 决定"什么时候才写一条日志"。
     *
     * 为什么必须做：sendFrame() 是 10Hz，而事故 / 急刹 / 超速这些状态
     * 会【连续好几帧为真】。如果直接 `if (m_faultActive) 写库`，
     * 一次 3 秒的事故能刷进 30 条一模一样的记录，日志就没法看了。
     *
     * 只有"上一帧是假、这一帧是真"才算一次新事件 —— 这就是上升沿检测。
     * 和 readState() 里判急刹的思路一脉相承：看的不是"现在在不在"，
     * 而是"什么时候变成这样的"。
     */
    void checkEvents(const CarFrame &f);

    // 上一帧的各个事件位，checkEvents 用它们判上升沿
    bool m_evAccident  = false;
    bool m_evPanic     = false;
    bool m_evHardSteer = false;
    bool m_evOverSpeed = false;
    bool m_evDoorOpen  = false;
    bool m_evNoBelt    = false;

    /* ================= 键盘驾驶（第2课事件机制） ================= */

    // 50Hz 扫描。比 sendTimer 的 10Hz 细，按键跟手才不黏。
    // 只在有驾驶键按下时运行，全部松开就 stop ——
    // 这样平时完全不占 CPU，也不会跟鼠标拖滑块打架。
    QTimer *m_keyTimer = nullptr;

    bool m_kAcc       = false;   // W / ↑   油门
    bool m_kBrake     = false;   // S / ↓   刹车
    bool m_kLeft      = false;   // A / ←   方向左
    bool m_kRight     = false;   // D / →   方向右
    bool m_kHandbrake = false;   // 空格    手刹（按住=拉起）
    bool m_kHorn      = false;   // H       喇叭（按住=鸣笛）

    /// 设置鸣笛状态：同步给板子（串口 P 帧）+ 顶栏提示
    void setHorn(bool on);

    /**
     * "这个量现在归键盘管"——松开之后要自动回位的那一位。
     *
     * 只靠 m_kAcc 这种"按没按"是不够的：松开 W 之后，油门踏板得自己慢慢
     * 回到 0（真实的油门踏板有回位弹簧，电子油门松脚也是回落到怠速）。
     * 但如果用户是用鼠标把油门拖到 40% 的，就不能替他回位 —— 所以必须
     * 分清楚"这个值是谁写的"。
     *
     * 规则：
     *   · 键盘按下 → 置 true，开始归键盘管；
     *   · 键盘松开 → 保持 true，由 onKeyDriveTick 每 20ms 往回退，退到 0 清掉；
     *   · 鼠标一碰对应控件 → 立刻置 false，键盘交还控制权
     *     （见 eventFilter 里对 MouseButtonPress 的处理）。
     */
    bool m_kbAcc   = false;
    bool m_kbBrake = false;
    bool m_kbWheel = false;

    /// 有任意驾驶键按下、或有踏板正在自动回位，就启动扫描定时器
    void updateKeyTimer();

    /// 键盘是不是一个"驾驶键"（eventFilter 的白名单）
    static bool isDriveKey(int key);

    /// 一次性松开全部驾驶键并让还在踩的踏板自动回位
    void releaseDriveKeys();
};
#endif // WIDGET_H
