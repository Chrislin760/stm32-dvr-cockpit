#ifndef REVERSERADARDIALOG_H
#define REVERSERADARDIALOG_H

#include <QDialog>
#include <QColor>
#include <QRectF>

class QCheckBox;
class QTimer;

/**
 * 倒车雷达影像（Reverse Radar & Camera）
 *
 * 整块画面由 paintEvent 用 QPainter 现画，没有一张图片素材：
 *   · 左侧主视区 —— 模拟车尾广角摄像头：地面透视网格 + 三段距离标尺
 *     + 随方向盘转角实时弯曲的倒车辅助轨迹线；
 *   · 右侧副视区 —— 车尾声呐雷达：车尾轮廓 + 3 层扇形波纹，
 *     红外检测到障碍时最内层转红并呼吸闪烁。
 *
 * 【为什么不用 .ui 文件】
 *   这里的图形全是"随数值变形"的东西 —— 轨迹线要按转角画贝塞尔曲线，
 *   声呐扇要按状态改颜色和透明度。放进 .ui 只能摆一堆 QLabel，真正的
 *   形状还得重写 paintEvent，等于两套坐标系统互相打架。纯自绘反而更短。
 *
 * 【为什么不用定时器驱动画面】
 *   数值每 100ms 由主窗口 syncState() 推进来。只有在"告警呼吸/闪烁"这种
 *   【数值没变但画面要动】的场景才开一个 30fps 的动画定时器，
 *   告警解除立刻 stop —— 平时完全不占 CPU。
 */
class ReverseRadarDialog : public QDialog
{
    Q_OBJECT

public:
    explicit ReverseRadarDialog(QWidget *parent = nullptr);

    /**
     * 主窗口每 100ms 调一次，把四路实时状态推进来。
     *
     * @param gear          挡位：0=空挡，1~5=前进挡，6=倒挡
     * @param speedKmh      实时车速（倒车时是负向前进，这里取绝对值显示）
     * @param wheelDeg      方向盘转角 -180 ~ +180（正=右打）
     * @param radarNear     红外是否检测到障碍（板子上报的 irNear）
     * @param sensorOnline  板子是否在线 —— 离线时红外读数不可信，界面显示 "--"
     */
    void syncState(int gear, double speedKmh, int wheelDeg,
                   bool radarNear, bool sensorOnline);

    /// 勾选框状态：挂入 R 挡时是否自动弹出 / 离开 R 挡自动关闭
    bool autoShowOnR() const;

signals:
    /// 窗口被隐藏（用户点 × 或自动关闭）。主窗口据此清掉"是 R 挡拉起来的"标记。
    void dialogHidden();

protected:
    void paintEvent(QPaintEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;

private slots:
    void onAnimTick();

private:
    // ---- 分区绘制 ----
    void drawHeader(QPainter &p);
    void drawCamera(QPainter &p, const QRectF &r);
    void drawPerspectiveGrid(QPainter &p, const QRectF &r, qreal horizon);
    void drawDistanceScale(QPainter &p, const QRectF &r, qreal horizon);
    void drawGuideLines(QPainter &p, const QRectF &r, qreal horizon);
    void drawRadar(QPainter &p, const QRectF &r);
    void drawRadarCar(QPainter &p, const QRectF &carRect);
    void drawSonarFan(QPainter &p, const QPointF &origin, qreal radius);

    /// 挡位数字 → 显示文字（0=N，1~5 原样，6=R）
    static QString gearText(int gear);
    /// 挡位数值 → 强调色（倒挡用红色，其余走常规白）
    static QColor  gearColor(int gear);

    /// 距离标尺各段在画面里的纵向位置（归一化 0=地平线 1=画面底）
    static constexpr qreal ZONE_T[3] = { 0.34, 0.62, 0.88 };

    QCheckBox *m_autoCheck  = nullptr;   // 「挂 R 挡自动弹出」
    QTimer    *m_animTimer  = nullptr;   // 只在告警时运行的呼吸动画

    int    m_gear         = 0;
    double m_speed        = 0.0;
    int    m_wheel        = 0;
    bool   m_near         = false;       // 红外检测到障碍
    bool   m_sensorOnline = false;       // 板子在线（离线时读数不可信）
    qreal  m_phase        = 0.0;         // 呼吸动画相位
};

#endif // REVERSERADARDIALOG_H
