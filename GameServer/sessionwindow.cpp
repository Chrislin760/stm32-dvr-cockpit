#include "sessionwindow.h"
#include "ui_sessionwindow.h"
#include "themehelper.h"
#include <QHeaderView>
#include <QTableWidgetItem>
#include <QSqlQuery>
#include <QSqlError>
#include <QFile>
#include <QFileDialog>
#include <QDateTime>
#include <QMessageBox>
#include <QLabel>

// ---------------------------------------------------------------------------
// 4-C：CSV 三个小工具
// ---------------------------------------------------------------------------

/**
 * CSV 字段转义（RFC 4180）。
 *
 * 什么时候必须加引号：字段里出现 , 或 " 或 回车 或 换行。
 *   例：备注写成 "左前门, 卡住了" → 不加引号会被逗号劈成两列，整行往后错位。
 * 加了引号之后，字段内部原本的双引号要翻倍，否则 Excel 会以为引号提前结束。
 *   例：他说"好" → "他说""好"""
 *
 * 我们的数据（时间戳、数字、0/1）其实不会触发转义，
 * 但这个函数必须写——表结构以后加个"备注"字段，忘了转义就是一堆错行。
 */
static QString csvQuote(const QString& s)
{
    bool needQuote = false;
    for (const QChar c : s) {
        if (c == ',' || c == '"' || c == '\r' || c == '\n') {
            needQuote = true;
            break;
        }
    }
    if (!needQuote)
        return s;

    QString out = s;
    out.replace("\"", "\"\"");
    return "\"" + out + "\"";
}

/** 把一个字段列表拼成一行 CSV（不含行尾换行） */
static QString csvRow(const QStringList& fields)
{
    QStringList quoted;
    quoted.reserve(fields.size());
    for (const QString& f : fields)
        quoted << csvQuote(f);
    return quoted.join(',');
}

/**
 * 表头：中文，给 Excel 里的人看。
 * 顺序必须和下面 SQL 的 SELECT 列顺序【一一对应】，改一处就要改另一处。
 */
static QStringList csvHeaders()
{
    return {
        "序号",            // 0  id
        "时间",            // 1  time
        "速度(km/h)",      // 2  speed
        "油门",            // 3  acc
        "刹车",            // 4  brake
        "离合",            // 5  clutch
        "档位",            // 6  gear
        "方向盘",          // 7  wheel
        "左转向灯",        // 8  leftT
        "右转向灯",        // 9  rightT
        "刹车灯",          // 10 brakeL
        "近光灯",          // 11 lowB
        "远光灯",          // 12 highB
        "双闪",            // 13 hazard
        "日行灯",          // 14 drl
        "前示廓灯",        // 15 frontPos
        "后示廓灯",        // 16 rearPos
        "雾灯",            // 17 fog
        "手刹",            // 18 handbrake
        "左前门",          // 19 doorFL
        "右前门",          // 20 doorFR
        "左后门",          // 21 doorRL
        "右后门",          // 22 doorRR
        "左前安全带",      // 23 beltFL
        "右前安全带",      // 24 beltFR
        "左后安全带",      // 25 beltRL
        "右后安全带",      // 26 beltRR
        "故障标志"         // 27 fault
    };
}

// ---------------------------------------------------------------------------

SessionWindow::SessionWindow(QTcpSocket* sock, QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::SessionWindow)
    , m_sock(sock)
{
    ui->setupUi(this);

    // 这个窗口的 parent 是 nullptr（构造参数默认值），它是个独立的顶层窗口，
    // 所以【不会】继承主窗口的样式表 —— 主窗口套了主题它还是系统默认的白底。
    // QSS 是逐窗口生效的，独立窗口必须自己再套一次。
    applyTheme(this);

    setWindowTitle("车辆数据 - " + sock->peerAddress().toString());

    // 12 列：第 0 列时间戳，后面 11 列车辆状态。
    //
    // 表头用中文而不是数据库里的列名（acc / leftT / lowB…）：
    // 这张表是演示时给别人看的，不是给写 SQL 的人看的。带单位的表头
    // 还能省掉"这个 87 是 87% 还是 87 km/h"的追问 —— 面试现场没时间解释。
    ui->tableWidget->setColumnCount(12);
    ui->tableWidget->setHorizontalHeaderLabels(
        {
            "时间",
            "车速(km/h)", "油门(%)", "刹车(%)", "离合(%)",
            "挡位", "方向盘(°)",
            "左转灯", "右转灯", "刹车灯", "近光灯", "远光灯"
        });
    // 列宽策略：12 列全部 Stretch 会把窗口宽度平分，940px / 12 ≈ 78px，
    // 时间列 "2026-10-29 22:11:55.123" 根本装不下，显示成 "2026-1..."。
    // 时间又是唯一"无法从别处推断"的列，截断了整张表就失去时序意义。
    //
    // ⚠ 这里踩过一个坑，记下来：
    //   一开始想用 QHeaderView::ResizeToContents 让时间列"按内容自适应"，结果窗口直接卡死。
    //   原因是 ResizeToContents 在【每次插入行】时都要去测量内容宽度
    //   （内部调 sizeHintForColumn，会采样多行文字），复杂度是 O(行数)。
    //   1 万多行的表每追加一行就扫一遍 → O(n²)，主线程彻底堵死，窗口变"未响应"。
    //
    //   正确做法：列宽只在初始化时【算一次】，之后用固定像素 + 允许用户自己拖。
    //   时间字符串是定宽的（"yyyy-MM-dd hh:mm:ss.zzz" 恒定 23 字符），
    //   所以 178px 一次到位，永远不用重算。
    //
    //   改成中文表头之后，"车速(km/h)" 这类宽字头比原来的 "speed" 占地方，
    //   所以不再用 Stretch 平分，而是逐列给固定宽度：时间列保持 196px，
    //   其余列按"表头文字放得下 + 数值居中"给 56~92px，最后一列 Stretch 填满余量。
    //
    //   为什么时间列从 160 加到 196：
    //     "yyyy-MM-dd hh:mm:ss.zzz" 是 23 个字符，13px 字号下实测要 180px 左右，
    //     160px 会把尾巴吃掉，显示成 "2026-10-31 ..."。而这一列恰恰是整张表里
    //     唯一没法从别的列推回去的信息，截断之后"哪条在前哪条在后"就看不出来了。
    QHeaderView *hdr = ui->tableWidget->horizontalHeader();
    hdr->setSectionResizeMode(QHeaderView::Interactive);
    hdr->setStretchLastSection(true);
    const int kWidths[12] = {196, 84, 68, 68, 68, 52, 84, 60, 60, 60, 60, 60};
    for (int c = 0; c < 12; ++c)
        hdr->resizeSection(c, kWidths[c]);

    // 槽名 exportCsv 不带 on_xxx_clicked 前缀，所以 uic 的自动连接抓不到，
    // 必须自己 connect（写成 on_btn_exportCsv_clicked() 才能自动连）。
    connect(ui->btn_exportCsv, &QPushButton::clicked,
            this, &SessionWindow::exportCsv);

    updateCountLabel();
}

SessionWindow::~SessionWindow()
{
    delete ui;
}

void SessionWindow::fillRow(int row, const CarFrame& f, const QString& time)
{
    ui->tableWidget->setItem(row, 0, new QTableWidgetItem(time));
    ui->tableWidget->setItem(row, 1, new QTableWidgetItem(QString::number(f.speed,'f',1)));
    ui->tableWidget->setItem(row, 2, new QTableWidgetItem(QString::number(f.acc)));
    ui->tableWidget->setItem(row, 3, new QTableWidgetItem(QString::number(f.brake)));
    ui->tableWidget->setItem(row, 4, new QTableWidgetItem(QString::number(f.clutch)));
    ui->tableWidget->setItem(row, 5, new QTableWidgetItem(QString::number(f.gear)));
    ui->tableWidget->setItem(row, 6, new QTableWidgetItem(QString::number(f.wheel)));
    ui->tableWidget->setItem(row, 7, new QTableWidgetItem(f.leftTurn?"1":"0"));
    ui->tableWidget->setItem(row, 8, new QTableWidgetItem(f.rightTurn?"1":"0"));
    ui->tableWidget->setItem(row, 9, new QTableWidgetItem(f.brakeLight?"1":"0"));
    ui->tableWidget->setItem(row,10, new QTableWidgetItem(f.lowBeam?"1":"0"));
    ui->tableWidget->setItem(row,11, new QTableWidgetItem(f.highBeam?"1":"0"));
}

void SessionWindow::appendRow(const CarFrame& f, const QString& time)
{
    const int row = ui->tableWidget->rowCount();
    ui->tableWidget->insertRow(row);
    fillRow(row, f, time);

    // 批量回填阶段正在由 loadHistory() 统一处理末尾的滚动和刷新，
    // 这里要是每行都做，1 万多行就是 1 万多次 scrollToBottom —— 正是卡死的另一大来源。
    if (m_bulkLoading)
        return;

    ui->tableWidget->scrollToBottom();
    updateCountLabel();
}

void SessionWindow::loadHistory(QSqlDatabase& db)
{
    // QSqlDatabase 是值语义：这里保存的是一份"连接句柄的副本"，
    // 它和 Widget::db 指向同一个 SQLite 连接，不会新开一个，
    // 也不会因为 Widget 那边析构就先失效（连接由 Qt 的连接表管理）。
    m_db = db;

    QSqlQuery query(db);
    bool ret = query.exec(
        "SELECT time, speed, acc, brake, clutch, gear, wheel,"
        "       leftT, rightT, brakeL, lowB, highB "
        "FROM `car_data` ORDER BY id ASC;");
    if (!ret) {
        qWarning() << "历史记录查询失败：" << query.lastError().text();
        return;
    }

    // ---------- 第一步：把整个结果集读进内存 ----------
    // 为什么不边查边填：填表比查库慢得多，混在一起会让"查一帧填一帧"卡在填上，
    // 而且填的过程中数据库游标一直开着。先读干净再填，逻辑更清楚，
    // 也方便在填之前就知道总行数（一次性 setRowCount，而不是每行 insertRow 扩容）。
    QList<CarFrame> frames;
    QStringList     times;
    while (query.next()) {
        CarFrame f;
        times  << query.value(0).toString();
        f.speed     = query.value(1).toFloat();
        f.acc       = query.value(2).toInt();
        f.brake     = query.value(3).toInt();
        f.clutch    = query.value(4).toInt();
        f.gear      = query.value(5).toInt();
        f.wheel     = query.value(6).toInt();
        f.leftTurn  = query.value(7).toInt()  != 0;
        f.rightTurn = query.value(8).toInt()  != 0;
        f.brakeLight= query.value(9).toInt()  != 0;
        f.lowBeam   = query.value(10).toInt() != 0;
        f.highBeam  = query.value(11).toInt() != 0;
        frames << f;
    }

    // ---------- 第二步：批量填表 ----------
    // 三个关键手段，缺一个都明显慢：
    //   ① setUpdatesEnabled(false) —— 整批填完只重绘一次，而不是每插一行重绘一次
    //   ② setRowCount(n) 一次性分配 —— 而不是 insertRow 循环扩容
    //   ③ m_bulkLoading 标志 —— 让 appendRow 跳过逐行的 scrollToBottom / setText
    m_bulkLoading = true;
    ui->tableWidget->setUpdatesEnabled(false);

    ui->tableWidget->setRowCount(frames.size());
    for (int r = 0; r < frames.size(); ++r)
        fillRow(r, frames.at(r), times.at(r));

    ui->tableWidget->setUpdatesEnabled(true);
    m_bulkLoading = false;

    // 填完只滚动一次
    if (!frames.isEmpty())
        ui->tableWidget->scrollToBottom();

    // 回填结束，记下"起点行数"。
    // 之后新存一条，行数就涨 1，涨出来的这部分才是本次连接的真实产出。
    m_rowsAtLoad = ui->tableWidget->rowCount();
    updateCountLabel();
}

void SessionWindow::setSkippedCount(quint64 skipped)
{
    m_skipped = skipped;
    updateCountLabel();
}

void SessionWindow::setLinkStatus(bool cockpit, bool dash)
{
    setDot(ui->dotCockpitLabel, cockpit, QStringLiteral("座舱"));
    setDot(ui->dotDashLabel,    dash,    QStringLiteral("仪表盘"));
}

/** 状态灯的两套样式：接入 = 绿点，未接入 = 灰点。 */
void SessionWindow::setDot(QLabel *lb, bool online, const QString &name)
{
    if (!lb)
        return;

    lb->setText(QStringLiteral("%1 %2%3")
                    .arg(online ? QStringLiteral("●") : QStringLiteral("○"))
                    .arg(name)
                    .arg(online ? QStringLiteral("已接入") : QStringLiteral("未接入")));

    if (online) {
        lb->setStyleSheet(QStringLiteral(
            "color:#33D17A;background-color:#152A20;border:1px solid #2A5540;"
            "border-radius:11px;padding:3px 10px;font-size:12px;font-weight:600;"
            "letter-spacing:1px;"));
    } else {
        lb->setStyleSheet(QStringLiteral(
            "color:#6B7280;background-color:#15161A;border:1px solid #2A2C32;"
            "border-radius:11px;padding:3px 10px;font-size:12px;font-weight:600;"
            "letter-spacing:1px;"));
    }
}

void SessionWindow::updateCountLabel()
{
    const int rows = ui->tableWidget->rowCount();

    // 还没开始跳过（回填历史数据阶段、或者状态真的一直在变）→ 只显示总数，
    // 别把 100% / 0% 这种没意义的东西糊到界面上
    if (m_skipped == 0) {
        ui->countLabel->setText(QString("共 %1 条记录").arg(rows));
        return;
    }

    // 本次连接新存了几条 = 当前行数 - 回填完成时的行数。
    // 用 delta 而不是总行数，是因为总行数里混着以前会话留下的历史数据，
    // 拿它当分母算压缩率会严重偏低。
    const int storedNow = rows - m_rowsAtLoad;
    const quint64 total = quint64(storedNow) + m_skipped;
    const double  saved = total > 0 ? 100.0 * double(m_skipped) / double(total) : 0.0;

    ui->countLabel->setText(
        QString("共 %1 条 · 本次新存 %2 条，跳过 %3 帧重复（省 %4%）")
            .arg(rows)
            .arg(storedNow)
            .arg(m_skipped)
            .arg(saved, 0, 'f', 0));
}

void SessionWindow::exportCsv()
{
    if (!m_db.isOpen()) {
        QMessageBox::warning(this, "导出失败", "数据库连接不可用，无法导出。");
        return;
    }

    // 默认文件名带时间戳，避免第二次导出直接覆盖上一次的文件
    const QString defName =
        QString("car_data_%1.csv")
            .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));

    QString path = QFileDialog::getSaveFileName(
        this, "导出 CSV", defName, "CSV 文件 (*.csv)");
    if (path.isEmpty())          // 用户点了取消
        return;
    if (!path.endsWith(".csv", Qt::CaseInsensitive))
        path += ".csv";          // 用户自己删掉了后缀就补回来

    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, "导出失败",
                             "无法写入文件：\n" + file.errorString());
        return;
    }

    // ---- ① UTF-8 BOM ----
    // 不加这三字节，Excel 会按系统本地编码(GBK)去解 UTF-8 字节，
    // 中文表头直接变乱码"鏃堕棿"这种。BOM 就是告诉 Excel"我是 UTF-8"。
    // 注意必须用 write 写裸字节，别用 QTextStream——QTextStream 默认不写 BOM。
    file.write("\xEF\xBB\xBF", 3);

    // ---- ② 表头 ----
    const QStringList head = csvHeaders();
    file.write(csvRow(head).toUtf8());
    file.write("\r\n");          // ③ CRLF 换行

    // ---- ④ 数据：全量 26 个状态字段 + id + time = 28 列 ----
    // 表格里只显示了 12 列（实时监视用，28 列横着摆看不清），
    // 但导出要的是完整行车数据，所以这里按数据库的实际列全给。
    QSqlQuery q(m_db);
    const QString sql =
        "SELECT id, time, speed, acc, brake, clutch, gear, wheel,"
        "       leftT, rightT, brakeL, lowB, highB,"
        "       hazard, drl, frontPos, rearPos, fog, handbrake,"
        "       doorFL, doorFR, doorRL, doorRR,"
        "       beltFL, beltFR, beltRL, beltRR, fault "
        "FROM `car_data` ORDER BY id ASC;";

    if (!q.exec(sql)) {
        file.close();
        QMessageBox::warning(this, "导出失败",
                             "查询数据库失败：\n" + q.lastError().text());
        return;
    }

    int count = 0;
    while (q.next()) {
        QStringList row;
        row.reserve(head.size());
        for (int i = 0; i < head.size(); ++i) {
            // speed 是 REAL，直接 toString() 会带一堆小数尾巴（如 12.5000），
            // 固定按 1 位小数输出，和表格里看到的一致。
            if (i == 2)
                row << QString::number(q.value(i).toDouble(), 'f', 1);
            else
                row << q.value(i).toString();
        }
        file.write(csvRow(row).toUtf8());
        file.write("\r\n");
        ++count;
    }

    file.close();

    if (file.error() != QFileDevice::NoError) {
        QMessageBox::warning(this, "导出失败",
                             "写入过程中出错：\n" + file.errorString());
        return;
    }

    QMessageBox::information(
        this, "导出完成",
        QString("已导出 %1 条记录（28 列）到：\n%2").arg(count).arg(path));
}
