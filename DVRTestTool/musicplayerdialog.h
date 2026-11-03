#ifndef MUSICPLAYERDIALOG_H
#define MUSICPLAYERDIALOG_H

#include <QDialog>
#include <QMediaPlayer>
#include <QAudioOutput>
#include <QStringListModel>
#include <QPixmap>

QT_BEGIN_NAMESPACE
namespace Ui { class MusicPlayerDialog; }
QT_END_NAMESPACE

/**
 * 专辑封面（4-G+）
 *
 * 不解析 MP3 的 ID3 内嵌封面（那要引 taglib），而是找同名图片文件：
 *   ① 音频同目录同名：D:/Music/周杰伦 - 七里香.jpg
 *   ② covers 子目录：  D:/Music/covers/周杰伦 - 七里香.jpg
 *   ③ 都没有 → 深灰底 + 音符符号（真实播放器没封面就这样）
 *
 * 图片按短边居中裁成正方形，不拉伸变形。
 *
 * 注意：候选文件必须用 QImageReader::canRead() 验证，不能只看 QFile::exists()。
 * 从网页另存的图经常是「扩展名 .jpg、内容却是 WebP」，而 Qt 的 imageformats
 * 插件默认只带 jpeg/gif/ico/svg，没有 webp 解码器 —— 这种文件 exists() 为真
 * 但 QPixmap 加载失败，会直接把封面显示成空白。
 */
class AlbumCover : public QWidget
{
    Q_OBJECT
public:
    explicit AlbumCover(QWidget *parent = nullptr);
    void setSongFile(const QString &audioPath);   // 传 mp3 路径，自己找同名图

protected:
    void paintEvent(QPaintEvent *e) override;

private:
    QPixmap m_pm;
};

/**
 * 车载音乐播放器（4-G）
 *
 * 独立非模态 Dialog，和车身面板（VehicleStatusDialog）一个模式：
 * 主窗口里有个按钮打开它，show() 不阻塞，可以一边开车一边听歌。
 *
 * 核心就是第 4 课的音乐播放器搬进 Dialog 壳子 + 套 AMG 暗黑主题：
 *   QMediaPlayer + QAudioOutput + QStringListModel 歌单 + 四种播放模式。
 *
 * 歌单管理：
 *   首次启动如果没有保存的歌单文件，自动扫描 D:/Music/ 下所有 .mp3。
 *   之后用户可以手动添加/删除/保存/加载，跟第 4 课完全一致。
 *
 * 播放模式：
 *   LIST_PLAY  顺序播放（放完最后一首停）
 *   LIST_LOOP  列表循环（放完最后一首回到第一首）
 *   SING_LOOP  单曲循环（放完这一首再放这一首）
 *   RAND_PLAY  随机播放（下一首随机选）
 *
 * 自动切歌：当前歌放完（mediaStatus == EndOfMedia）时按模式自动选下一首。
 */
class MusicPlayerDialog : public QDialog
{
    Q_OBJECT
public:
    explicit MusicPlayerDialog(QWidget *parent = nullptr);
    ~MusicPlayerDialog();

    enum PlayMode { LIST_PLAY, LIST_LOOP, SING_LOOP, RAND_PLAY };

private:
    QString getTimeStr(qint64 ms);           // ms → "m:ss" 格式
    void    playSource();                    // 播放 data[pos]
    void    playNext();                      // 按模式选下一首并播放
    void    saveList(const QString &path);   // 歌单存文件
    void    loadList(const QString &path);   // 从文件加载歌单
    void    scanDefaultDir();                // 扫描 D:/Music/*.mp3
    void    refreshListModel();              // data → model 同步显示
    void    syncListSelection();             // 让列表高亮跟随当前播放索引 pos
    void    updateSongInfo();                // 歌手/格式/码率/大小/时长
    QString bitrateStr();                    // 码率估算（文件大小 / 时长）
    QString artistStr();                     // 歌手：元数据 → 文件名 → 未知

private slots:
    // ---- 按钮槽（必须声明在 slots: 下，connectSlotsByName 才能自动连）----
    void on_btn_play_clicked();
    void on_btn_pause_clicked();
    void on_btn_stop_clicked();
    void on_btn_prev_clicked();
    void on_btn_next_clicked();
    void on_btn_add_clicked();
    void on_btn_del_clicked();
    void on_btn_save_clicked();
    void on_btn_load_clicked();
    void on_btn_mute_clicked();
    void on_listView_doubleClicked(const QModelIndex &index);
    void on_slider_volume_valueChanged(int value);
    void on_slider_progress_sliderMoved(int position);
    void on_combo_mode_currentIndexChanged(int idx);

    // ---- player 信号槽 ----
    void onPlaybackStateChanged(QMediaPlayer::PlaybackState state);
    void onMediaStatusChanged(QMediaPlayer::MediaStatus status);
    void onPositionChanged(qint64 pos);
    void onDurationChanged(qint64 dur);

private:
    Ui::MusicPlayerDialog *ui;
    QMediaPlayer   *player;
    QAudioOutput   *audio;
    QStringListModel *model;
    QStringList     data;      // 歌曲文件完整路径
    int             pos = -1;  // 当前播放索引，-1 = 没选
    bool            m_muted = false;
};

#endif // MUSICPLAYERDIALOG_H
