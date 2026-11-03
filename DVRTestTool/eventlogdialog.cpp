#include "eventlogdialog.h"
#include "ui_eventlogdialog.h"
#include "themehelper.h"

#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QHeaderView>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QTableWidgetItem>
#include <QTextStream>

namespace {

/// CSV 字段转义：只要出现逗号 / 双引号 / 换行，就整段加引号，
/// 内部的引号翻倍。不转义的话，一条 detail 里带个逗号就会把后面的列全部错开。
QString csvField(const QString &s)
{
    if (s.contains(QLatin1Char(',')) || s.contains(QLatin1Char('"'))
        || s.contains(QLatin1Char('\n')) || s.contains(QLatin1Char('\r')))
    {
        QString t = s;
        t.replace(QLatin1String("\""), QLatin1String("\"\""));
        return QLatin1Char('"') + t + QLatin1Char('"');
    }
    return s;
}

/// 路面 μ → 中文路名（导出和界面都要用，所以放全局）
QString roadName(double mu)
{
    if (mu >= 0.75) return QStringLiteral("干沥青");
    if (mu >= 0.45) return QStringLiteral("湿滑");
    if (mu >= 0.18) return QStringLiteral("积雪");
    return QStringLiteral("结冰");
}

} // namespace

EventLogDialog::EventLogDialog(EventLog *log, QWidget *parent)
    : QDialog(parent)
    , ui(new Ui::EventLogDialog)
    , m_log(log)
{
    ui->setupUi(this);
    applyTheme(this);          // QSS 逐窗口生效，子窗口必须自己套一次

    /* ---------- 表格 ---------- */
    const QStringList headers{
        QStringLiteral("时间"),   QStringLiteral("类型"),   QStringLiteral("车速"),
        QStringLiteral("方向盘"), QStringLiteral("刹车"),   QStringLiteral("路面"),
        QStringLiteral("详情")
    };
    ui->table->setColumnCount(headers.size());
    ui->table->setHorizontalHeaderLabels(headers);
    ui->table->verticalHeader()->setVisible(false);
    ui->table->setWordWrap(false);

    QHeaderView *hh = ui->table->horizontalHeader();
    hh->setSectionResizeMode(0, QHeaderView::ResizeToContents);  // 时间
    hh->setSectionResizeMode(1, QHeaderView::ResizeToContents);  // 类型
    hh->setSectionResizeMode(2, QHeaderView::ResizeToContents);  // 车速
    hh->setSectionResizeMode(3, QHeaderView::ResizeToContents);  // 方向盘
    hh->setSectionResizeMode(4, QHeaderView::ResizeToContents);  // 刹车
    hh->setSectionResizeMode(5, QHeaderView::ResizeToContents);  // 路面
    hh->setSectionResizeMode(6, QHeaderView::Stretch);           // 详情，吃满剩余宽度

    /* ---------- 筛选下拉 ---------- */
    ui->combo_type->addItem(QStringLiteral("全部类型"), QString());
    for (const QString &code : EventLog::typeCodes())
        ui->combo_type->addItem(EventLog::typeName(code), code);

    ui->combo_range->addItem(QStringLiteral("全部时间"), 0);
    ui->combo_range->addItem(QStringLiteral("最近 10 分钟"), 10);
    ui->combo_range->addItem(QStringLiteral("最近 1 小时"), 60);
    ui->combo_range->addItem(QStringLiteral("今天"), -1);

    connect(ui->combo_type,  QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &EventLogDialog::onFilterChanged);
    connect(ui->combo_range, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &EventLogDialog::onFilterChanged);

    reload();
}

EventLogDialog::~EventLogDialog()
{
    delete ui;
}

void EventLogDialog::currentRange(QDateTime &from, QDateTime &to) const
{
    from = QDateTime();
    to   = QDateTime();

    const int minutes = ui->combo_range->currentData().toInt();
    const QDateTime now = QDateTime::currentDateTime();

    if (minutes > 0) {
        from = now.addSecs(-60 * minutes);
    } else if (minutes == -1) {
        // "今天" = 今天 00:00 到现在
        from = QDateTime(now.date(), QTime(0, 0));
    }
    // minutes == 0（全部时间）→ 两个都留无效，query() 里直接跳过这两个条件
}

void EventLogDialog::fillRow(int row, const EventLog::Event &e)
{
    auto set = [this, row](int col, const QString &text,
                           Qt::Alignment align = Qt::Alignment()) {
        auto *item = ui->table->item(row, col);
        if (!item) {
            item = new QTableWidgetItem;
            ui->table->setItem(row, col, item);
        }
        item->setText(text);
        // Qt6 里 setTextAlignment(int) 已经废弃，要用接 Qt::Alignment 的重载
        if (align != Qt::Alignment())
            item->setTextAlignment(align | Qt::AlignVCenter);
    };

    const QDateTime dt = QDateTime::fromSecsSinceEpoch(e.ts);

    set(0, dt.toString(QStringLiteral("MM-dd hh:mm:ss")));
    set(1, EventLog::typeName(e.type));

    // 数值列右对齐 —— 这是表格的常识：数字右对齐才能按位比较大小
    set(2, QString::number(e.speed, 'f', 1), Qt::AlignRight);
    set(3, QString::number(e.wheel) + QStringLiteral("°"), Qt::AlignRight);
    set(4, QString::number(e.brake) + QLatin1Char('%'), Qt::AlignRight);

    set(5, roadName(e.mu));
    set(6, e.detail);

    // 失控事故那一行标红 —— 一屏几十条，一眼要能挑出最要紧的
    if (e.type == QLatin1String("ACCIDENT")) {
        const QColor red(0xE5, 0x35, 0x2B);
        for (int c = 0; c < ui->table->columnCount(); ++c)
            if (auto *it = ui->table->item(row, c))
                it->setForeground(red);
    }
}

void EventLogDialog::reload()
{
    ui->table->setRowCount(0);
    m_rows.clear();

    if (!m_log || !m_log->isOpen()) {
        ui->statsLabel->setText(QStringLiteral("数据库未打开"));
        return;
    }

    QDateTime from, to;
    currentRange(from, to);
    const QString type = ui->combo_type->currentData().toString();

    m_rows = m_log->query(type, from, to, 2000);

    ui->table->setRowCount(m_rows.size());
    for (int i = 0; i < m_rows.size(); ++i)
        fillRow(i, m_rows.at(i));

    // 统计行同时给出"当前筛选结果"和"库里总数"，
    // 不然筛完之后看到数字变小，会以为数据丢了。
    const int all = m_log->total();
    if (m_rows.size() == all)
        ui->statsLabel->setText(QStringLiteral("共 %1 条").arg(all));
    else
        ui->statsLabel->setText(QStringLiteral("筛选出 %1 条 / 库里共 %2 条")
                                    .arg(m_rows.size()).arg(all));
}

void EventLogDialog::onFilterChanged()
{
    reload();
}

void EventLogDialog::on_btn_refresh_clicked()
{
    reload();
}

void EventLogDialog::on_btn_clear_clicked()
{
    if (!m_log || !m_log->isOpen())
        return;

    // 清库是不可逆操作，必须二次确认。
    // 默认按钮给 No（而不是 Yes）—— 手快点回车不该把日志清掉。
    const auto ret = QMessageBox::question(
        this, QStringLiteral("清空行车日志"),
        QStringLiteral("确定要删除全部 %1 条记录吗？\n此操作不可撤销。").arg(m_log->total()),
        QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
    if (ret != QMessageBox::Yes)
        return;

    const int n = m_log->clearAll();
    if (n < 0) {
        QMessageBox::critical(this, QStringLiteral("清空失败"), m_log->lastError());
        return;
    }
    reload();
}

void EventLogDialog::on_btn_export_clicked()
{
    if (m_rows.isEmpty()) {
        QMessageBox::information(this, QStringLiteral("没有数据"),
                                 QStringLiteral("当前筛选结果为空，先跑几个事件再导出。"));
        return;
    }

    // 默认文件名带日期，导多次不会互相覆盖
    const QString def = QStringLiteral("行车日志_%1.csv")
                            .arg(QDateTime::currentDateTime().toString("yyyyMMdd_HHmmss"));
    const QString path = QFileDialog::getSaveFileName(
        this, QStringLiteral("导出 CSV"), def,
        QStringLiteral("CSV 文件 (*.csv);;所有文件 (*.*)"));
    if (path.isEmpty())
        return;

    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::critical(this, QStringLiteral("导出失败"),
                              QStringLiteral("无法写入 ") + path);
        return;
    }

    // ★ 必须带 BOM。
    //   Excel 打开无 BOM 的 UTF-8 CSV 会把中文认成 GBK，整列乱码。
    //   三个字节 EF BB BF 就是给 Excel 看的"这是 UTF-8"。
    f.write("\xEF\xBB\xBF");

    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);

    ts << "时间,类型,车速(km/h),方向盘(度),刹车(%),路面,详情\n";
    for (const auto &e : std::as_const(m_rows)) {
        const QDateTime dt = QDateTime::fromSecsSinceEpoch(e.ts);
        ts << csvField(dt.toString(QStringLiteral("yyyy-MM-dd hh:mm:ss"))) << ','
           << csvField(EventLog::typeName(e.type)) << ','
           << QString::number(e.speed, 'f', 1) << ','
           << e.wheel << ','
           << e.brake << ','
           << csvField(roadName(e.mu)) << ','
           << csvField(e.detail) << '\n';
    }
    ts.flush();
    f.close();

    QMessageBox::information(this, QStringLiteral("导出成功"),
                             QStringLiteral("已导出 %1 条到\n%2")
                                 .arg(m_rows.size()).arg(path));
}
