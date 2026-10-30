#include "musicplayerdialog.h"
#include "ui_musicplayerdialog.h"
#include "themehelper.h"

#include <QFileDialog>
#include <QDir>
#include <QFileInfo>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QUrl>
#include <QPainter>
#include <QPainterPath>
#include <cstdlib>

// 歌单保存路径：放在 exe 同目录下，跟第 4 课的 setting.dat 一个思路。
// 不用 QStandardPaths 是因为本工程没设 organizationName，
// AppDataLocation 会返回带空路径的怪路径。
// 用 #define 而不是 const char*，因为 QStringLiteral 需要编译期字符串字面量。
#define PLAYLIST_FILE "drv_music_playlist.dat"
// 默认音乐目录：用户把歌放这里，首次启动自动扫描。
#define DEFAULT_MUSIC_DIR "D:/Music"

// ================================================================
//  AlbumCover：专辑封面
// ================================================================

AlbumCover::AlbumCover(QWidget *parent)
    : QWidget(parent)
{
    setMinimumSize(110, 110);
    setMaximumSize(110, 110);
}

void AlbumCover::setSongFile(const QString &audioPath)
{
    m_pm = QPixmap();
    if (!audioPath.isEmpty())
    {
        const QFileInfo fi(audioPath);
        const QString base = fi.completeBaseName();   // 不带扩展名
        const QString dir  = fi.absolutePath();
        const QStringList exts = {"jpg", "jpeg", "png", "webp", "bmp"};

        // ① 同目录同名图（最优先，用户把图放 mp3 旁边）
        for (const QString &e : exts) {
            const QString p = dir + "/" + base + "." + e;
            if (QFile::exists(p)) { m_pm = QPixmap(p); break; }
        }
        // ② covers 子目录（图多时集中放）
        if (m_pm.isNull()) {
            for (const QString &e : exts) {
                const QString p = dir + "/covers/" + base + "." + e;
                if (QFile::exists(p)) { m_pm = QPixmap(p); break; }
            }
        }
    }
    update();
}

void AlbumCover::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);

    // 圆角裁剪（在绘制之前建立）
    QPainterPath clip;
    clip.addRoundedRect(r, 8, 8);
    p.setClipPath(clip);

    if (!m_pm.isNull())
    {
        // 按短边居中裁成正方形，不拉伸变形
        const QSize sz = m_pm.size();
        const int side = qMin(sz.width(), sz.height());
        const QRect src((sz.width() - side) / 2, (sz.height() - side) / 2, side, side);
        p.drawPixmap(r.toRect(), m_pm, src);
    }
    else
    {
        // 兜底：深灰底 + 音符。真实播放器没封面就长这样，不算"假"。
        p.fillRect(r, QColor(0x1A, 0x1C, 0x20));
        QFont f = p.font();
        f.setPointSize(30);
        p.setFont(f);
        p.setPen(QColor(0x3E, 0x42, 0x48));
        p.drawText(r, Qt::AlignCenter, QStringLiteral("♪"));
    }

    // 外框（裁掉之后画，避免被自己裁掉一半）
    p.setClipping(false);
    p.setPen(QPen(QColor(0x33, 0x36, 0x3C), 1));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(r, 8, 8);
}


MusicPlayerDialog::MusicPlayerDialog(QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::MusicPlayerDialog)
    , player(new QMediaPlayer(this))
    , audio(new QAudioOutput(this))
    , model(new QStringListModel(this))
{
    ui->setupUi(this);
    applyTheme(this);

    // 禁止双击编辑歌单项 —— QListView 默认双击进编辑模式，
    // 我们要双击 = 播放，不是改文件名。
    ui->listView->setEditTriggers(QAbstractItemView::NoEditTriggers);

    // 传输按钮：主题 QSS 的 padding:7px 16px 会吃掉 32px，44px 按钮只剩 12px
    // 放字，3 个中文字被裁成乱码。覆盖 padding + 加宽。
    const char *ctrlStyle = "padding:2px 6px;font-size:12px;";
    for (auto *btn : {ui->btn_prev, ui->btn_play, ui->btn_pause,
                      ui->btn_stop, ui->btn_next}) {
        btn->setStyleSheet(QString::fromLatin1(ctrlStyle));
        btn->setMinimumWidth(64);
        btn->setMaximumWidth(84);
    }

    // ---- 信号连接 ----
    connect(audio, &QAudioOutput::mutedChanged, this,
            [this](bool muted) {
        m_muted = muted;
        ui->btn_mute->setText(muted ? QStringLiteral("取消静音") : QStringLiteral("静音"));
    });
    connect(player, &QMediaPlayer::playbackStateChanged,
            this, &MusicPlayerDialog::onPlaybackStateChanged);
    connect(player, &QMediaPlayer::mediaStatusChanged,
            this, &MusicPlayerDialog::onMediaStatusChanged);
    connect(player, &QMediaPlayer::positionChanged,
            this, &MusicPlayerDialog::onPositionChanged);
    connect(player, &QMediaPlayer::durationChanged,
            this, &MusicPlayerDialog::onDurationChanged);

    // 播放出错时把错误显示出来，不然"点了没反应"没法排查。
    connect(player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error, const QString &msg) {
        ui->nowPlayingLabel->setText(QStringLiteral("播放错误: ") + msg);
    });

    // ---- 歌单 ----
    ui->listView->setModel(model);
    ui->combo_mode->addItems({
        QStringLiteral(" 顺序播放 "),
        QStringLiteral(" 列表循环 "),
        QStringLiteral(" 单曲循环 "),
        QStringLiteral(" 随机播放 ")
    });

    player->setAudioOutput(audio);
    m_userVolume = 0.80;      // 和 .ui 里滑块默认值一致
    applyVolume();            // 统一入口：算 SDVC 补偿后设给 audio

    // 首次启动：如果有保存的歌单就加载，没有就扫描默认目录
    if (QFile::exists(PLAYLIST_FILE))
        loadList(PLAYLIST_FILE);
    else
        scanDefaultDir();
    refreshListModel();
    updateSongInfo();         // 初始显示占位信息

    // 进度条初始不可拖（没加载歌之前不能 seek）
    ui->slider_progress->setEnabled(false);
}

MusicPlayerDialog::~MusicPlayerDialog()
{
    // 关窗时如果还在放，停掉。不然 player 还在后台跑，
    // 直到析构才释放 —— 这段时间音频还在响。
    player->stop();
    delete ui;
}

// ================================================================
//  工具函数
// ================================================================

QString MusicPlayerDialog::getTimeStr(qint64 ms)
{
    // ms → "m:ss" 格式。超过一小时才显示 "h:mm:ss"。
    const qint64 totalSec = ms / 1000;
    const int h = static_cast<int>(totalSec / 3600);
    const int m = static_cast<int>((totalSec % 3600) / 60);
    const int s = static_cast<int>(totalSec % 60);
    if (h > 0)
        return QString("%1:%2:%3").arg(h).arg(m, 2, 10, QChar('0')).arg(s, 2, 10, QChar('0'));
    return QString("%1:%2").arg(m).arg(s, 2, 10, QChar('0'));
}

void MusicPlayerDialog::refreshListModel()
{
    // data 里存的是完整路径，ListView 显示文件名（不带目录）。
    QStringList display;
    display.reserve(data.size());
    for (const QString &path : std::as_const(data))
        display << QFileInfo(path).fileName();
    model->setStringList(display);

    // 增删歌之后总数变了，统计行要跟着刷
    if (ui->statsLabel) {
        if (pos < 0 || pos >= data.size())
            ui->statsLabel->setText(QStringLiteral("歌单共 %1 首").arg(data.size()));
        else
            ui->statsLabel->setText(QStringLiteral("第 %1 / %2 首")
                .arg(pos + 1).arg(data.size()));
    }
}

QString MusicPlayerDialog::bitrateStr()
{
    // Qt 不直接给码率，用「文件大小 × 8 ÷ 时长」估算。
    // 对 CBR（固定码率）MP3 很准，VBR 会有几 kbps 误差，够显示用。
    const qint64 dur = player->duration();
    if (dur <= 0 || pos < 0 || pos >= data.size())
        return QStringLiteral("-- kbps");
    const qint64 bytes = QFileInfo(data[pos]).size();
    const double kbps = bytes * 8.0 / (dur / 1000.0) / 1000.0;
    return QString::number(kbps, 'f', 0) + " kbps";
}

void MusicPlayerDialog::updateSongInfo()
{
    if (pos < 0 || pos >= data.size())
    {
        ui->albumCover->setSongFile(QString());
        ui->artistLabel->setText(QStringLiteral("未选择歌曲"));
        ui->formatLabel->setText(QStringLiteral("双击左侧列表开始播放"));
        ui->sizeLabel->clear();
        ui->statsLabel->setText(QStringLiteral("歌单共 %1 首").arg(data.size()));
        return;
    }

    const QFileInfo fi(data[pos]);
    const QString base = fi.completeBaseName();   // 不带扩展名

    // 文件名格式是「歌手 - 歌名」，按 " - " 切开取歌手。
    // 切不开（比如只有 龙卷风.mp3）就当未知歌手。
    QString artist = QStringLiteral("未知歌手");
    const int sep = base.indexOf(QStringLiteral(" - "));
    if (sep > 0)
        artist = base.left(sep).trimmed();

    ui->albumCover->setSongFile(data[pos]);
    ui->artistLabel->setText(artist);
    ui->formatLabel->setText(QString("%1 · %2")
        .arg(fi.suffix().toUpper())
        .arg(bitrateStr()));
    ui->sizeLabel->setText(QString("%1 MB · %2")
        .arg(fi.size() / 1024.0 / 1024.0, 0, 'f', 1)
        .arg(getTimeStr(player->duration())));
    ui->statsLabel->setText(QStringLiteral("第 %1 / %2 首")
        .arg(pos + 1).arg(data.size()));
}

void MusicPlayerDialog::applyVolume()
{
    // SDVC（Speed-Sensitive Volume Compensation）：车速越高风噪胎噪越大，
    // 音量要跟着补。0 km/h → ×1.00，120 km/h → ×1.30，超过 120 按 1.30。
    const double t = qBound(0.0, m_vehicleSpeed / 120.0, 1.0);
    const double factor = 1.0 + 0.30 * t;
    const double effective = qBound(0.0, m_userVolume * factor, 1.0);
    audio->setVolume(effective);

    // 界面：车速条 + 补偿说明
    ui->speedBar->setValue(static_cast<int>(qBound(0.0, m_vehicleSpeed, 160.0)));
    ui->speedLabel->setText(QString("%1 km/h").arg(m_vehicleSpeed, 0, 'f', 0));
    ui->compLabel->setText(QString("×%1 → %2%")
        .arg(factor, 0, 'f', 2)
        .arg(qRound(effective * 100)));
}

void MusicPlayerDialog::setVehicleSpeed(double kmh)
{
    // 节流：主窗口 100ms 推一次，变化不到 1 km/h 就不重算，
    // 免得每帧都 setVolume + 刷标签。
    if (m_vehicleSpeed > 0.0 && qAbs(kmh - m_vehicleSpeed) < 1.0)
        return;
    m_vehicleSpeed = qMax(0.0, kmh);
    applyVolume();
}

void MusicPlayerDialog::scanDefaultDir()
{
    QDir dir(QStringLiteral(DEFAULT_MUSIC_DIR));
    if (!dir.exists())
        return;
    const QStringList files = dir.entryList(
        QStringList() << "*.mp3" << "*.wav" << "*.flac" << "*.m4a",
        QDir::Files, QDir::Name);
    for (const QString &f : files)
        data << dir.absoluteFilePath(f);
}

void MusicPlayerDialog::playSource()
{
    if (pos < 0 || pos >= data.size())
        return;
    player->setSource(QUrl::fromLocalFile(data[pos]));
    player->play();
    ui->nowPlayingLabel->setText(QFileInfo(data[pos]).fileName());
    ui->slider_progress->setEnabled(true);
    updateSongInfo();      // 封面 + 歌手/格式/大小/码率
}

void MusicPlayerDialog::playNext()
{
    // 按当前模式选下一首。由 mediaStatusChanged(EndOfMedia) 调用。
    if (data.isEmpty())
        return;

    const int mode = ui->combo_mode->currentIndex();
    switch (mode) {
    case LIST_PLAY:    // 顺序播放：放完最后一首就停
        if (pos < data.size() - 1) {
            pos++;
            playSource();
        } else {
            player->stop();   // 列表到底了
        }
        break;
    case LIST_LOOP:    // 列表循环：最后一首 → 第一首
        pos = (pos + 1) % data.size();
        playSource();
        break;
    case SING_LOOP:    // 单曲循环：重放当前这首
        playSource();
        break;
    case RAND_PLAY:    // 随机播放：随机选一首（避免连续选到同一首）
        if (data.size() > 1) {
            int newPos;
            do { newPos = rand() % data.size(); } while (newPos == pos);
            pos = newPos;
        }
        playSource();
        break;
    }
}

// ================================================================
//  播放控制按钮
// ================================================================

void MusicPlayerDialog::on_btn_play_clicked()
{
    if (data.isEmpty())
        return;
    if (pos < 0)
        pos = 0;
    // 如果是暂停后恢复，player 还保留着之前的 source，直接 play 就行；
    // 如果是换歌后第一次播放，需要 playSource 重新加载。
    if (player->playbackState() == QMediaPlayer::PausedState)
        player->play();
    else
        playSource();
}

void MusicPlayerDialog::on_btn_pause_clicked()
{
    player->pause();
}

void MusicPlayerDialog::on_btn_stop_clicked()
{
    player->stop();
    ui->slider_progress->setValue(0);
}

void MusicPlayerDialog::on_btn_prev_clicked()
{
    if (data.isEmpty())
        return;
    if (pos <= 0)
        pos = data.size() - 1;   // 第一首的上一首 = 最后一首（循环）
    else
        pos--;
    playSource();
}

void MusicPlayerDialog::on_btn_next_clicked()
{
    if (data.isEmpty())
        return;
    const int mode = ui->combo_mode->currentIndex();
    if (mode == RAND_PLAY && data.size() > 1) {
        // 随机模式：下一首也随机选（避免连续选到同一首）
        int newPos;
        do { newPos = rand() % data.size(); } while (newPos == pos);
        pos = newPos;
    } else {
        // 其他模式：顺序 +1（循环到头）
        // 单曲循环时点"下一首"也前进，不重放当前 —— 用户手动点了就说明想换歌
        pos = (pos + 1) % data.size();
    }
    playSource();
}

// ================================================================
//  歌单管理
// ================================================================

void MusicPlayerDialog::on_btn_add_clicked()
{
    // 文件对话框默认打开 D:/Music（如果存在），否则用户主目录
    QString startDir = QStringLiteral(DEFAULT_MUSIC_DIR);
    if (!QDir(startDir).exists())
        startDir = QDir::homePath();

    const QStringList files = QFileDialog::getOpenFileNames(
        this, QStringLiteral("选择音乐文件"), startDir,
        QStringLiteral("音频文件 (*.mp3 *.wav *.flac *.m4a);;所有文件 (*.*)"));
    if (files.isEmpty())
        return;

    for (const QString &f : files)
        if (!data.contains(f))
            data << f;
    refreshListModel();
}

void MusicPlayerDialog::on_btn_del_clicked()
{
    const QModelIndex idx = ui->listView->currentIndex();
    if (!idx.isValid())
        return;
    const int row = idx.row();
    if (row < 0 || row >= data.size())
        return;

    // 如果删的正是正在放的，先停
    if (row == pos) {
        player->stop();
        player->setSource(QUrl());
        ui->nowPlayingLabel->setText(QStringLiteral("未在播放"));
        ui->slider_progress->setEnabled(false);
        pos = -1;
    } else if (row < pos) {
        pos--;   // 删了前面的，索引往前挪
    }

    data.removeAt(row);
    refreshListModel();
}

void MusicPlayerDialog::on_btn_save_clicked()
{
    saveList(PLAYLIST_FILE);
    QMessageBox::information(this, QStringLiteral("保存成功"),
        QStringLiteral("歌单已保存（%1 首）· 存到了 exe 同目录的 %2")
            .arg(data.size()).arg(QString::fromUtf8(PLAYLIST_FILE)));
}

void MusicPlayerDialog::on_btn_load_clicked()
{
    if (!QFile::exists(PLAYLIST_FILE)) {
        QMessageBox::information(this, QStringLiteral("没有保存的歌单"),
            QStringLiteral("还没有保存过歌单。点「保存」来创建一个。"));
        return;
    }
    player->stop();
    pos = -1;
    ui->nowPlayingLabel->setText(QStringLiteral("未在播放"));
    loadList(PLAYLIST_FILE);
    refreshListModel();
}

void MusicPlayerDialog::on_listView_doubleClicked(const QModelIndex &index)
{
    if (!index.isValid())
        return;
    pos = index.row();
    playSource();
}

// ================================================================
//  音量 / 进度 / 模式
// ================================================================

void MusicPlayerDialog::on_slider_volume_valueChanged(int value)
{
    // 滑块改的是【基准音量】，实际输出由 applyVolume 乘上 SDVC 补偿后决定。
    m_userVolume = value / 100.0;
    applyVolume();
    ui->volumeLabel->setText(QString::number(value) + "%");
    if (m_muted && value > 0) {
        audio->setMuted(false);   // 调音量自动取消静音
    }
}

void MusicPlayerDialog::on_slider_progress_sliderMoved(int position)
{
    // 进度条单位是 ms（和 player->position 一致）
    player->setPosition(static_cast<qint64>(position));
}

void MusicPlayerDialog::on_combo_mode_currentIndexChanged(int idx)
{
    // 什么也不用额外做。playNext() 会读 combo 的 currentIndex。
    // 这里可以加个 tooltip 提示当前模式，但 combo 本身的文字已经说明了。
    Q_UNUSED(idx)
}

void MusicPlayerDialog::on_btn_mute_clicked()
{
    m_muted = !m_muted;
    audio->setMuted(m_muted);
}

// ================================================================
//  player 信号槽
// ================================================================

void MusicPlayerDialog::onPlaybackStateChanged(QMediaPlayer::PlaybackState state)
{
    // 播放/暂停按钮的显示切换：播放时显示「暂停」，停/暂停时显示「播放」
    const bool playing = (state == QMediaPlayer::PlayingState);
    ui->btn_play->setVisible(!playing);
    ui->btn_pause->setVisible(playing);
}

void MusicPlayerDialog::onMediaStatusChanged(QMediaPlayer::MediaStatus status)
{
    // 当前歌放完 → 按模式自动选下一首
    if (status == QMediaPlayer::EndOfMedia) {
        playNext();
    }
    // 媒体无效 → 提示一下（文件损坏/格式不支持）
    else if (status == QMediaPlayer::InvalidMedia) {
        ui->nowPlayingLabel->setText(QStringLiteral("无法播放此文件"));
    }
}

void MusicPlayerDialog::onPositionChanged(qint64 pos)
{
    // 更新进度条 + 时间标签。
    // 拖动进度条时 sliderMoved 信号会直接 setPosition，
    // 这里只负责显示，不反写（避免循环）。
    // 用 QSignalBlocker 防止 setValue 触发 sliderMoved 回踢。
    QSignalBlocker blocker(ui->slider_progress);
    ui->slider_progress->setValue(static_cast<int>(pos));

    const qint64 dur = player->duration();
    ui->timeLabel->setText(getTimeStr(pos) + " / " + getTimeStr(dur));
}

void MusicPlayerDialog::onDurationChanged(qint64 dur)
{
    // 媒体总时长变了 = 换歌了。把进度条范围设成新歌的长度。
    QSignalBlocker blocker(ui->slider_progress);
    ui->slider_progress->setMaximum(static_cast<int>(dur));
    ui->slider_progress->setValue(0);
    ui->timeLabel->setText("00:00 / " + getTimeStr(dur));

    // duration 是异步拿到的（setSource 之后才有效），所以这里要再刷一次
    // 歌曲信息 —— 否则「大小 · 时长」和码率会停在上一篇的占位值。
    updateSongInfo();
}

// ================================================================
//  歌单存取
// ================================================================

void MusicPlayerDialog::saveList(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
        return;
    // 简单文本格式：每行一个完整路径。UTF-8。
    for (const QString &s : std::as_const(data))
        file.write((s + "\n").toUtf8());
    file.close();
}

void MusicPlayerDialog::loadList(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return;
    data.clear();
    while (!file.atEnd()) {
        const QString line = QString::fromUtf8(file.readLine()).trimmed();
        if (!line.isEmpty() && QFile::exists(line))
            data << line;
    }
    file.close();
}
