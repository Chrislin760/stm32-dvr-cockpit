#ifndef CARTOPWIDGET_H
#define CARTOPWIDGET_H

#include <QPixmap>
#include <QTimer>
#include <QWidget>

/**
 * 车身状态（车灯 / 车门 / 安全带）在俯视图上的状态包。
 *
 * 为什么不直接收 CarFrame：
 *   这个控件放在 common/ 里，将来 GameClient 也要用。让它只依赖自己定义的小结构体，
 *   不跟协议耦合 —— 协议加字段时这里不用跟着改，转换放在调用方做。
 *
 * 为什么不用 18 个 bool 参数：
 *   20 个参数的函数，调用处一眼看不出哪个是哪个，传错顺序编译器也不会报错
 *   （全是 bool，顺序错了照样能编）。结构体还能整体清零、整体拷贝。
 */
struct CarLights {
    // 灯
    bool leftTurn  = false;
    bool rightTurn = false;
    bool hazard    = false;   // 双闪
    bool brake     = false;   // 刹车灯
    bool lowBeam   = false;
    bool highBeam  = false;
    bool drl       = false;   // 日间行车灯
    bool frontPos  = false;   // 前示廓灯
    bool rearPos   = false;   // 后示廓灯
    bool fog       = false;   // 雾灯
    bool handbrake = false;   // 手刹

    /**
     * 倒车灯（挂 R 档时亮）。
     *
     * 为什么这个字段【故意不进 CarFrame 协议】：
     *   它完全由档位推导出来（gear == 6），是"派生状态"而不是"独立状态"。
     *   协议每加一个字段，三端（TestTool / Server / Client）+ 板子都要同步，
     *   而且会多出一个可能不一致的真相源 —— 万一 gear=6 但 reverse=false，
     *   看哪边都"有道理"，排查起来极难受。
     *   能算出来的东西就不要存。调用方各自按 `disp.reverse = (f.gear == 6)` 填。
     */
    bool reverse   = false;

    // 车门
    bool doorFL = false, doorFR = false, doorRL = false, doorRR = false;
    // 安全带（true = 已系）
    bool beltFL = false, beltFR = false, beltRL = false, beltRR = false;

    bool anyBlink() const { return leftTurn || rightTurn || hazard; }
    bool anyDoor()  const { return doorFL || doorFR || doorRL || doorRR; }

    /// 车内顶灯：任意一扇门打开就亮（真车就是这么接的，门框上的门控开关）。
    /// 所以不单独存字段 —— 有门开就一定有顶灯，又是一条"能算就别存"。
    bool cabinLight() const { return anyDoor(); }
};

/**
 * 把「开关的原始意图」归一化成「真车实际会亮成什么样」。
 *
 * 这是全项目【唯一】一份联动规则。两个地方调它：
 *   1. DVRTestTool::readState() —— 发出/落库之前，保证协议里没有"车上不存在的组合"；
 *   2. VehicleStatusDialog::onUiToggled() —— 勾选之后，把归一化结果写回复选框，
 *      免得用户看到"远光勾着、近光没勾，但近光却亮了"。
 *
 * 为什么要有第 2 处（既然第 1 处已经保证了数据正确）：
 *   第 1 处只管数据，管不了界面。板子接管和故障注入会绕过界面直接改数据，
 *   所以第 1 处是必须的兜底；而界面这层是为了"所见即所得"，两者职责不同，
 *   但用的是同一份规则 —— 所以抽成这个函数，不要在两处各写一遍 if。
 */
inline void normalizeCarLights(CarLights &s)
{
    // ① 开远光时近光同时亮。
    //    远光灯丝和近光灯丝是两个灯泡，但能开远光的前提一定是近光已经开着
    //    （法规把近光定义为夜间基础照明）。松远光回到近光而不是回到全黑。
    if (s.highBeam)
        s.lowBeam = true;

    // ② 双闪优先：双闪一开，左右转向开关被接管失效。
    //    双闪是独立继电器，它工作的时候把左右转向灯【同时】接通，
    //    此时拨转向杆没有任何效果。数据上必须把转向位清掉，
    //    否则会出现"双闪 + 左转"这种电路上不存在的组合。
    if (s.hazard)
    {
        s.leftTurn  = false;
        s.rightTurn = false;
    }

    // ③ 雾灯前置条件：必须已有示廓灯或近光（GB 4785 对后雾灯的硬要求）。
    //    不满足就真的不亮 —— 雾灯的作用是"让别的车看见我"，
    //    连示廓灯都没开的车只挂个雾灯，后车会误判车宽。
    if (s.fog && !(s.frontPos || s.rearPos || s.lowBeam))
        s.fog = false;

    // ④ 拉手刹时刹车灯亮（法规要求，提示后车"这车停住了"）。
    //    所以刹车灯是【或】关系：踩踏板 或 拉手刹，任一成立就亮。
    if (s.handbrake)
        s.brake = true;
}

/**
 * 车身俯视状态监控
 *
 * car_top.jpg 是把灯"烘"在图里的：尾灯是亮的红、大灯是亮的蓝白光带。
 * 所以"默认全灭"靠盖色块盖不干净（尾灯是竖条，圆形色块盖不住，还会在
 * 车身上留暗斑）。这里直接改像素：
 *
 *   「相对饱和度」sat = (max-min) / max
 *   实测：银色车漆 sat 0.04~0.065，尾灯芯 0.68，大灯芯 0.27。
 *   所以 sat 小的（车漆）一个像素都不动，sat 大的压成"熄火的暗灯壳"。
 *
 * 车身底色还要单独抠掉（keyOutBackground），不然在独立面板里会露出一块方底。
 *
 * 车头朝下（格栅、车标在下方），所以：
 *   尾灯在画面上方 → 转向 / 刹车 / 示廓 / 雾灯
 *   大灯在画面下方 → 近光 / 远光 / 日行 / 前示廓
 *
 * 灯位坐标是相对"裁紧后的车身图"的归一化值，用 0.1 网格叠图实测过。
 * 换了车图要重新量。
 */
class CarTopWidget : public QWidget
{
    Q_OBJECT
public:
    explicit CarTopWidget(QWidget *parent = nullptr);

    void setState(const CarLights &s);
    const CarLights &state() const { return m_s; }

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *e) override;

private slots:
    void onBlinkTick();

private:
    void drawBlob(QPainter &p, const QPointF &c, qreal rx, qreal ry,
                  const QColor &col, qreal alpha, bool add) const;
    void drawLamp(QPainter &p, const QPointF &c,
                  qreal rx, qreal ry, const QColor &col, qreal power) const;

    /// 一扇车门：绕铰链外摆。
    /// side = -1 左边 / +1 右边；dir = +1 门身往画面下方长 / -1 往上长
    void drawDoor(QPainter &p, double side, double hingeY, double dir,
                  double len, bool open) const;

    /// 一个座位 + 安全带状态点
    void drawSeat(QPainter &p, double nx, double ny, bool belted) const;

    QPixmap m_pm;
    CarLights m_s;

    // 转向灯 / 双闪要闪。1.6Hz，跟真车差不多。
    QTimer m_blink;
    bool   m_blinkOn = true;

    // ---- 灯位（相对裁紧后的车身图，0~1）----
    static constexpr double REAR_L_X = 0.345;
    static constexpr double REAR_R_X = 0.655;
    static constexpr double REAR_Y   = 0.160;

    static constexpr double FRONT_L_X = 0.340;
    static constexpr double FRONT_R_X = 0.660;
    static constexpr double FRONT_Y   = 0.832;

    // ---- 车身轮廓（用来摆车门和座椅）----
    //
    // ★ 车头朝下，所以 y 越大越靠近车头：
    //     车尾 y≈0.11  →  车头 y≈0.93
    //   前门在下面（y 大），后门在上面（y 小）。别搞反，反了车门会跑到车尾去。
    static constexpr double BODY_L = 0.294;   // 车身左边缘
    static constexpr double BODY_R = 0.706;   // 车身右边缘
    // 铰链都在每扇门的【前缘】（靠近车头那一侧），门身朝车尾方向伸出去
    static constexpr double DOOR_F_HINGE_Y = 0.748;  // 前门铰链（靠车头）
    static constexpr double DOOR_F_LEN     = 0.193;
    static constexpr double DOOR_R_HINGE_Y = 0.530;  // 后门铰链
    static constexpr double DOOR_R_LEN     = 0.185;
    static constexpr double DOOR_THICK     = 0.028;
    static constexpr double DOOR_OPEN_DEG  = 50.0;
};

#endif // CARTOPWIDGET_H
