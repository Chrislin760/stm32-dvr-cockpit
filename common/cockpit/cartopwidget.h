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
    // 车门
    bool doorFL = false, doorFR = false, doorRL = false, doorRR = false;
    // 安全带（true = 已系）
    bool beltFL = false, beltFR = false, beltRL = false, beltRR = false;

    bool anyBlink() const { return leftTurn || rightTurn || hazard; }
    bool anyDoor()  const { return doorFL || doorFR || doorRL || doorRR; }
};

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
