#include "widget.h"
#include "ui_widget.h"
#include "sessionwindow.h"
#include "dbworker.h"
#include "protocol.h"
#include "themehelper.h"

#include <QSqlQuery>
#include <QSqlError>
#include <QDateTime>
#include <QDebug>
#include <QMessageBox>
#include <QStringList>
#include <QLabel>
#include <QStyle>

// ===========================================================================
// 4-C+ 变化触发存储：心跳周期
//
// 概念：不再"来一帧存一帧"，而是【状态变了才存】。
//       但光这样还不够 —— 如果车停在那儿 1 小时状态没变，库里就只有 1 条，
//       事后回放时没法区分"车停了一小时"和"这一小时根本没采到数据"。
//       所以必须补一个心跳：不管变没变，至少每 N 毫秒落一条。
//
// 为什么选 10 秒：
//   车载 T-Box 的实时上报周期普遍在 10~30 秒这一档，10 秒是常见下限；
//   太短（1 秒）就退化成"降频全量存"，起不到压缩作用；
//   太长（60 秒）回放时对"某个状态持续了多久"的还原精度会明显变差。
//
// 想调的话改这一个常量就行，逻辑不用动。
// ===========================================================================
static const int HEARTBEAT_MS = 10000;

Widget::Widget(QWidget *parent)
    : QWidget(parent)
    , ui(new Ui::Widget)
    , db(QSqlDatabase::addDatabase("QSQLITE"))
{
    ui->setupUi(this);

    // ---------- 0. 套项目主题 ----------
    // 必须紧跟在 setupUi 之后：setStyleSheet 只作用于"已经存在的控件"，
    // 在 setupUi 之前调用会连一个控件都匹配不到。
    //
    // 在操作数据库之前套，是为了让后面那些 QMessageBox 关键错误框
    // 也是暗色的 —— 数据库打不开时弹出个白底框，跟整个界面不是一回事。
    applyTheme(this);

    setWindowTitle("GameServer");

    // ---------- 1. 打开（不存在则自动创建）SQLite 数据库 ----------
    db.setDatabaseName("car_data.db");
    if (!db.open()) {
        QMessageBox::critical(this, "数据库",
                              "数据库打开失败：" + db.lastError().text());
        return;
    }

    // ---------- 1.1 让主线程和落库线程能同时读写 ----------
    {
        QSqlQuery pragma(db);

        // WAL（Write-Ahead Logging）：读写不再互相阻塞。
        // 默认的 delete 日志模式下，只要有一个连接在写，其他连接的读就会被挡住
        // （反之亦然）。4-B 之后主线程要读（回填历史、导出 CSV），
        // 工作线程要写，不开 WAL 就会频繁撞 SQLITE_BUSY。
        //
        // 它是【数据库文件】级别的持久设置，设一次就写进文件头，之后所有连接都生效，
        // 所以这里设完，DbWorker 那边就不用重复设了（它只再确认一下实际模式）。
        //
        // 副作用：目录里会多出 car_data.db-wal 和 car_data.db-shm 两个文件，
        // 这是正常的，不是垃圾文件，程序正常关闭时会自动合并回主库。
        pragma.exec("PRAGMA journal_mode=WAL;");

        // 这一条是【每个连接】各自的：撞锁时最多重试 3 秒，而不是立刻报错
        pragma.exec("PRAGMA busy_timeout=3000;");
    }

    // ---------- 2. 建表（表已存在则跳过） ----------
    QSqlQuery query;
    bool ret = query.exec(
        "CREATE TABLE IF NOT EXISTS `car_data`("
        "`id` INTEGER PRIMARY KEY AUTOINCREMENT,"
        "`time` TEXT NOT NULL,"
        "`speed` REAL NOT NULL,"
        "`acc` INTEGER NOT NULL,"
        "`brake` INTEGER NOT NULL,"
        "`clutch` INTEGER NOT NULL,"
        "`gear` INTEGER NOT NULL,"
        "`wheel` INTEGER NOT NULL,"
        "`leftT` INTEGER NOT NULL,"
        "`rightT` INTEGER NOT NULL,"
        "`brakeL` INTEGER NOT NULL,"
        "`lowB` INTEGER NOT NULL,"
        "`highB` INTEGER NOT NULL,"
        // ↓ 4-A4 追加：完整灯组 + 车门 + 安全带 + 故障
        "`hazard` INTEGER NOT NULL DEFAULT 0,"
        "`drl` INTEGER NOT NULL DEFAULT 0,"
        "`frontPos` INTEGER NOT NULL DEFAULT 0,"
        "`rearPos` INTEGER NOT NULL DEFAULT 0,"
        "`fog` INTEGER NOT NULL DEFAULT 0,"
        "`handbrake` INTEGER NOT NULL DEFAULT 0,"
        "`doorFL` INTEGER NOT NULL DEFAULT 0,"
        "`doorFR` INTEGER NOT NULL DEFAULT 0,"
        "`doorRL` INTEGER NOT NULL DEFAULT 0,"
        "`doorRR` INTEGER NOT NULL DEFAULT 0,"
        "`beltFL` INTEGER NOT NULL DEFAULT 0,"
        "`beltFR` INTEGER NOT NULL DEFAULT 0,"
        "`beltRL` INTEGER NOT NULL DEFAULT 0,"
        "`beltRR` INTEGER NOT NULL DEFAULT 0,"
        "`fault` INTEGER NOT NULL DEFAULT 0"
        ");");
    if (!ret) {
        QMessageBox::critical(this, "数据库",
                              "数据表创建失败：" + query.lastError().text());
        return;
    }

    // ---------- 2.1 老库迁移 ----------
    // CREATE TABLE IF NOT EXISTS 对【已经存在】的表是直接跳过的，
    // 也就是说上一版跑出来的 car_data.db 里根本没有上面那 15 列。
    // 所以必须自己查一遍现有列，缺哪个补哪个（ALTER TABLE ADD COLUMN）。
    // 不写 DEFAULT 的话，老数据行会变成 NULL，后面读出来要处理空值，很烦。
    migrateColumns();

    // ---------- 3. 启动落库线程（4-B） ----------
    // 顺序很讲究：必须先建表/补列（上面两步，主线程做），再启动工作线程。
    // 否则工作线程可能在表还不存在的时候就开始 INSERT。
    //
    // 注册 CarFrame 到元类型系统：跨线程的队列连接要把参数【拷贝】进事件队列，
    // Qt 必须知道怎么构造/析构这个类型。不注册的后果是运行时报
    //   QObject::connect: Cannot queue arguments of type 'CarFrame'
    // 而且信号会被静默丢弃 —— 编译期完全看不出来，是典型的运行期坑。
    qRegisterMetaType<CarFrame>("CarFrame");

    m_dbWorker = new DbWorker("car_data.db");
    m_dbWorker->moveToThread(&m_dbThread);       // ← 关键：之后它的槽都在新线程执行

    // 线程启动 → 在工作线程里建数据库连接
    connect(&m_dbThread, &QThread::started,  m_dbWorker, &DbWorker::openDb);
    // 线程结束 → 在工作线程里关连接（finished 是在该线程里发出的，直连，能安全执行）
    connect(&m_dbThread, &QThread::finished, m_dbWorker, &DbWorker::closeDb);

    // 我 → 工作线程：投递要写的帧（跨线程，自动 Queued）
    connect(this, &Widget::requestInsert, m_dbWorker, &DbWorker::insertFrame);
    // 工作线程 → 我：写成功/失败的回执（跨线程，自动 Queued，回到主线程执行）
    connect(m_dbWorker, &DbWorker::frameInserted, this, &Widget::onFrameInserted);
    connect(m_dbWorker, &DbWorker::insertFailed,  this, &Widget::onInsertFailed);

    m_dbThread.setObjectName("dbThread");
    m_dbThread.start();

    // ---------- 4. 启动 TCP 服务 ----------
    server = new QTcpServer(this);
    // listen() 的返回值必须接：端口被占用时它只是返回 false + 设上 errorString，
    // 不抛异常也不打日志。不判断的话，程序会"正常运行但永远收不到数据"，
    // 界面上还写着"等待车辆接入"，看起来像是对端没连，实际上是自己没在听。
    listenOk = server->listen(QHostAddress::Any, GAME_PORT);
    if (!listenOk)
        qWarning() << "监听端口" << GAME_PORT << "失败：" << server->errorString();

    connect(server, &QTcpServer::newConnection,
            this, &Widget::newConnectionSlot);

    // 初始状态显式推一次，不依赖 .ui 里写死的默认文字。
    // 好处是以后改文案只改 refreshServerState 一处，不会出现
    // "启动时和刷新后两套说法"。
    refreshServerState();
}

Widget::~Widget()
{
    // 关线程的顺序（错了会崩或卡死）：
    //   ① quit()  → 让工作线程的事件循环退出（不会立刻返回）
    //   ② wait()  → 阻塞等它真的结束，此时所有已排队的 insertFrame 都执行完了
    //   ③ delete  → 现在才能安全删除 worker 对象
    //
    // 为什么必须先 wait 再 delete：
    //   如果直接 delete，worker 可能正在另一个线程里执行 insertFrame，
    //   对象被拆掉的同时成员被访问 → 段错误。这是多线程最经典的 crash。
    //
    // 为什么 wait() 不会卡很久：
    //   队列里最多也就几帧（4-C2 之后 10 秒才一帧），每帧 6.9ms，最多几十毫秒。
    if (m_dbThread.isRunning()) {
        m_dbThread.quit();
        m_dbThread.wait();          // 等它退出事件循环；closeDb 已由 finished 触发
    }
    delete m_dbWorker;
    m_dbWorker = nullptr;

    if (db.isOpen()) db.close();
    delete ui;
}

void Widget::newConnectionSlot()
{
    QTcpSocket* sock = server->nextPendingConnection();

    // 按启动顺序区分身份：先连上来的是仪表盘(GameClient)，后连上来的是车辆(DVRTestTool)
    if (!dashSocket) {
        dashSocket = sock;
        connect(sock, &QTcpSocket::disconnected, this, [this, sock](){
            if (sock == dashSocket) dashSocket = nullptr;
            syncSessionLinks();     // 仪表盘掉了，窗口上的灯要跟着灭
            sock->deleteLater();
        });
        syncSessionLinks();
        return;
    }

    vehicleSocket = sock;

    // 换了一辆车（或断开后重连）：变化检测的基线必须清掉。
    // 否则会拿"上一辆车最后的状态"当对照，新车上来的第一帧如果碰巧一样，
    // 就会被当成重复帧跳过 —— 那辆车的第一条记录就凭空没了。
    m_hasLast       = false;
    m_skipped       = 0;
    m_lastStoreTime = QDateTime();

    // 底栏计数也跟着清零：它是"这一次连接"的吞吐，不是开机以来的总和。
    // 不清零的话客户第二次连上来，数字从 800 接着往下走，看不出这次通了没有。
    m_received      = 0;
    m_saved         = 0;

    // 接收缓冲区也要清空：上一条连接如果断在半帧上，
    // 残留的半帧字节留着会毒化新连接的解析（第一帧直接被判长度非法）。
    m_rxBuffer.clear();

    session = new SessionWindow(vehicleSocket);
    session->setAttribute(Qt::WA_DeleteOnClose);
    session->show();

    // 车辆一连上，先把数据库里的历史记录回填到表格
    session->loadHistory(db);

    // 建窗口时就把两个灯置成当前真实状态 ——
    // 仪表盘可能在车辆之前就一连上了，那时还没有窗口可显示。
    syncSessionLinks();

    connect(vehicleSocket, &QTcpSocket::readyRead, this, &Widget::readyReadSlot);
    connect(vehicleSocket, &QTcpSocket::disconnected, this, [this](){
        if (session) session->close();
        session = nullptr;
        vehicleSocket = nullptr;

        // 车走了，主窗口要退回"等待接入"，两盏灯里座舱那盏也得灭。
        // 这一步不能漏：漏了的话车辆掉线后主窗口还写着"数据链路已建立"，
        // 而会话窗口已经关了 —— 界面上就剩下一个骗人的绿点。
        refreshServerState();
    });
}

void Widget::syncSessionLinks()
{
    // 为什么不在 SessionWindow 里自己判断：
    //   它只持有车辆那条 socket，看不到仪表盘连没连。
    //   而"谁连着"这件事只有 Widget 知道（它同时拿着两条 socket），
    //   所以由它统一推开，窗口只负责画。
    if (session)
        session->setLinkStatus(vehicleSocket != nullptr, dashSocket != nullptr);

    // 同一个时机顺手刷主窗口：连接/断开的调用点本来就已经都聚在这里了，
    // 再让调用方各自记得多调一次 refreshServerState，迟早会漏一处。
    refreshServerState();
}

/**
 * 把"现在几条连接、各是谁"推给主窗口。
 *
 * 三个状态（顺序有讲究，从强到弱判）：
 *   车辆在线            → 绿点 + 数据链路已建立
 *   只有仪表盘在线      → 黄点 + 等待车辆接入（并说清是谁已经来了）
 *   一个都没有          → 灰点 + 等待车辆接入（给出下一步该点什么）
 *
 * 为什么"只有仪表盘"要单独一档：
 *   这是最容易卡住的现场情况 —— 用户以为什么都连好了，其实只连了看的那头，
 *   数据源根本没起来。文案里点名"仪表盘已接入"，比一句笼统的"等待连接"
 *   省掉一轮排查。
 */
void Widget::refreshServerState()
{
    // QSS 的属性选择器只在样式被重新求值时才重新匹配，改完属性必须走一遍
    // unpolish/polish，否则屏幕上什么都不变（这是最典型的"代码没错但没效果"）。
    const auto restyle = [](QWidget *x) {
        x->style()->unpolish(x);
        x->style()->polish(x);
    };

    // 端口没听上：这是所有状态里最该先说的一条，直接盖掉后面那些。
    if (!listenOk) {
        ui->stateDot->setProperty("state", "error");
        ui->stateTitle->setText(QStringLiteral("端口 %1 被占用").arg(GAME_PORT));
        ui->stateHint->setText(QStringLiteral(
            "已有一个 GameServer 在运行，或该端口被其它程序占用；关掉它再重新启动本程序"));

        ui->serverBadge->setText(QStringLiteral("监听失败"));
        ui->serverBadge->setProperty("state", "error");

        restyle(ui->stateDot);
        restyle(ui->serverBadge);

        setLinkDot(ui->linkCockpitLabel, false, QStringLiteral("座舱"));
        setLinkDot(ui->linkDashLabel,    false, QStringLiteral("仪表盘"));
        updateCounters();
        return;
    }

    ui->serverBadge->setText(QStringLiteral("监听中"));
    ui->serverBadge->setProperty("state", QVariant());
    restyle(ui->serverBadge);

    const bool hasVehicle = (vehicleSocket != nullptr);
    const bool hasDash    = (dashSocket != nullptr);

    if (hasVehicle) {
        ui->stateDot->setProperty("state", "live");
        ui->stateTitle->setText(QStringLiteral("数据链路已建立"));
        ui->stateHint->setText(hasDash
            ? QStringLiteral("座舱正在上报，数据实时落库并同步转发给仪表盘")
            : QStringLiteral("座舱正在上报，数据实时落库；仪表盘尚未接入"));
    } else if (hasDash) {
        ui->stateDot->setProperty("state", "warn");
        ui->stateTitle->setText(QStringLiteral("等待车辆接入"));
        ui->stateHint->setText(QStringLiteral("仪表盘已接入，等待主控台 DVRTestTool 连接 10086 端口"));
    } else {
        ui->stateDot->setProperty("state", "idle");
        ui->stateTitle->setText(QStringLiteral("等待车辆接入"));
        ui->stateHint->setText(QStringLiteral("请启动主控台 DVRTestTool，连接本服务端的 10086 端口"));
    }

    // 属性值改了必须重新求值一次样式，屏幕上才会跟着变色。
    // 少这一句的典型表现：代码逻辑全对，圆点就是不绿。
    restyle(ui->stateDot);

    setLinkDot(ui->linkCockpitLabel, hasVehicle, QStringLiteral("座舱"));
    setLinkDot(ui->linkDashLabel,    hasDash,    QStringLiteral("仪表盘"));

    updateCounters();
}

void Widget::setLinkDot(QLabel* dot, bool online, const QString& name)
{
    if (!dot) return;

    dot->setText(online ? QStringLiteral("● %1 已接入").arg(name)
                        : QStringLiteral("○ %1 未接入").arg(name));
    dot->setProperty("online", online);
    dot->style()->unpolish(dot);
    dot->style()->polish(dot);
}

/** 底栏三个数字。和 refreshServerState 拆开，是因为它 10 Hz 就要刷一次。 */
void Widget::updateCounters()
{
    ui->footerRecv->setText(QStringLiteral("已接收 %1 帧").arg(m_received));
    ui->footerSaved->setText(QStringLiteral("已存 %1 条").arg(m_saved));
    ui->footerSkip->setText(QStringLiteral("跳过 %1 帧").arg(m_skipped));
}

void Widget::readyReadSlot()
{
    if (!vehicleSocket) return;

    // 先全部追加到缓冲区，再按长度前缀切帧（见 protocol.h 的 takeFrames）。
    m_rxBuffer.append(vehicleSocket->readAll());

    QList<CarFrame> frames;
    const int n = takeFrames(m_rxBuffer, frames);

    if (n < 0) {
        // 长度字段非法：字节流已经错位，继续解析只会产出垃圾数据。
        // 断开这条连接，让 DVRTestTool 自己重连（它有自动重连逻辑）。
        qWarning() << "帧同步失败，断开车辆连接";
        vehicleSocket->abort();
        return;
    }

    // ★ 关键：这里必须【循环处理每一帧】。
    //   以前是"一次 readAll 当一帧"，粘包时后面的帧直接被丢掉，
    //   而且不报错 —— 表现就是"偶尔少几条记录"，极难查。
    for (const CarFrame& f : frames)
        handleFrame(f);
}

/**
 * 处理一帧：判断要不要落库、要不要转发。
 *
 * 从 readyReadSlot 拆出来，是因为一次 readyRead 可能送来多帧，
 * 每一帧都要走一遍完整的"变化检测 + 落库 + 转发"流程。
 */
void Widget::handleFrame(const CarFrame& f)
{
    // 收到的帧数在【最前面】就 +1：后面那套变化检测会把大量帧判成"重复"跳过，
    // 但"收到"这件事已经发生了。底栏把"已接收"和"跳过"分开报，
    // 就是为了让压缩效果一眼可见：接收 900、存 6、跳过 894。
    ++m_received;

    const QDateTime now = QDateTime::currentDateTime();
    // 本帧时间戳，精确到毫秒，保证 100ms 一帧也能区分
    const QString time = now.toString("yyyy-MM-dd hh:mm:ss.zzz");

    // ------------------------------------------------------------------
    // 4-C2 变化触发存储：这一帧到底要不要落库？
    //
    //   changed   = 和上一条【存下来的】状态不一样（或者是首帧，还没有基线）
    //   heartbeat = 距上次写库已经超过 HEARTBEAT_MS
    //
    // 两者任一成立就写。都不成立就跳过 —— 这就是 deadband（死区）过滤。
    // ------------------------------------------------------------------
    const bool changed   = !m_hasLast || !sameState(f, m_lastState);
    const bool heartbeat = !m_lastStoreTime.isValid()
                        || m_lastStoreTime.msecsTo(now) >= HEARTBEAT_MS;

    if (changed || heartbeat) {
        // 4-B：这里不再直接 INSERT，而是把帧【投递】给工作线程。
        // emit 一个跨线程信号 = 把参数拷进事件队列，立刻返回（微秒级），
        // 真正那 6.9ms 的 SQLite 写入发生在 DbWorker 所在的线程里。
        emit requestInsert(f, time);

        m_lastState     = f;
        m_hasLast       = true;
        m_lastStoreTime = now;
    } else {
        ++m_skipped;
    }

    // 让界面上那行计数能看到"省了多少"
    if (session) session->setSkippedCount(m_skipped);
    updateCounters();

    // 转发给仪表盘端：这里【不能】跟着跳过。
    // 仪表盘要的是"当前状态"，每帧都有它才能算出指针该停在哪；
    // 而且它是纯内存转发，不做任何持久化，不存在冗余问题。
    if (dashSocket && dashSocket->state() == QAbstractSocket::ConnectedState) {
        dashSocket->write(packFrame(f));   // 转发也要带长度前缀，协议一致
    }
}

/**
 * 工作线程写库成功后的回执（自动排队回到主线程执行）。
 *
 * 为什么表格更新要挂在"写库成功"上，而不是直接跟着 emit 走：
 *   insertFrame 现在是异步的，主线程发完就返回，并不知道有没有写成功。
 *   如果立刻 appendRow，一旦写库失败，表格里就会多出一行数据库里没有的记录，
 *   "表格行数 = 数据库行数"这个不变量就破了（4-C2 的压缩率统计也依赖它）。
 *   所以让 worker 写完再回来说一声，表格才动。
 */
void Widget::onFrameInserted(const CarFrame& f, const QString& time)
{
    // "已存"只认这个回执：worker 真的写成功了才 +1。
    // 如果挂在 emit requestInsert 上，写库失败时数字照样涨 ——
    // 那就是在骗人，"已存"必须等于数据库里真实的行数。
    ++m_saved;
    updateCounters();

    if (session) session->appendRow(f, time);
}

void Widget::onInsertFailed(const QString& error)
{
    // 每 100ms 可能来一条，绝对不能弹窗（会刷屏卡死），只打到应用输出
    qWarning() << "数据库插入失败：" << error;
}

/**
 * 4-C+：两帧是不是同一个状态。
 *
 * 为什么不用 memcmp 直接比结构体：结构体里有 bool 和填充字节，
 * 填充字节的值是未定义的，memcmp 可能把"两个一模一样的逻辑状态"判成不同。
 * 所以老老实实一个字段一个字段比 —— 这也不是啰嗦，是把判据写明。
 *
 * 为什么 speed 用阈值而不是 ==：
 *   speed 是 float，来自对面序列化的单精度浮点。同一个"180.0"经过
 *   TCP、QDataStream 一趟回来，末位可能差 1e-6。用 == 会一直判"变了"，
 *   结果就是每帧都存，压缩完全失效 —— 这种 bug 还很隐蔽，因为数值看着一样。
 *
 *   阈值的选法：跟【界面显示精度】对齐。表格里 speed 是
 *   QString::number(speed,'f',1)，1 位小数。所以只要差值小于半个最小刻度
 *   （0.05），用户在屏幕上就看不出区别，那就该算"没变"。
 *
 *   这条原则值得记住：**存储判据要和展示精度一致**，
 *   否则会出现"界面上一模一样但数据库里疯狂增长"的诡异现象。
 */
bool Widget::sameState(const CarFrame &a, const CarFrame &b)
{
    if (qAbs(a.speed - b.speed) >= 0.05f)
        return false;                            // 速度变了

    return a.acc        == b.acc
        && a.brake      == b.brake
        && a.clutch     == b.clutch
        && a.gear       == b.gear
        && a.wheel      == b.wheel
        && a.leftTurn   == b.leftTurn
        && a.rightTurn  == b.rightTurn
        && a.brakeLight == b.brakeLight
        && a.lowBeam    == b.lowBeam
        && a.highBeam   == b.highBeam
        // ↓ 4-A4 追加的 15 项，一个都不能漏。
        //   漏一个的后果：那个字段变了却不触发存储，回放时看不到它变化
        && a.hazard     == b.hazard
        && a.drl        == b.drl
        && a.frontPos   == b.frontPos
        && a.rearPos    == b.rearPos
        && a.fogLight   == b.fogLight
        && a.handbrake  == b.handbrake
        && a.doorFL     == b.doorFL
        && a.doorFR     == b.doorFR
        && a.doorRL     == b.doorRL
        && a.doorRR     == b.doorRR
        && a.beltFL     == b.beltFL
        && a.beltFR     == b.beltFR
        && a.beltRL     == b.beltRL
        && a.beltRR     == b.beltRR
        && a.fault      == b.fault;
}

void Widget::migrateColumns()
{
    // 表里已有的列名
    QStringList have;
    QSqlQuery q(db);
    if (!q.exec("PRAGMA table_info(`car_data`)"))
        return;
    while (q.next())
        have << q.value(1).toString();      // 第 1 列是 name

    // 4-A4 新加的 15 列。老库缺哪列出补哪列。
    // 每列都给 DEFAULT 0：老数据行补出来的值是 0（= 关/未系），
    // 不会变成 NULL，后面统计、CSV 导出都省事。
    struct Col { const char *name; };
    static const Col cols[] = {
        {"hazard"}, {"drl"}, {"frontPos"}, {"rearPos"}, {"fog"}, {"handbrake"},
        {"doorFL"}, {"doorFR"}, {"doorRL"}, {"doorRR"},
        {"beltFL"}, {"beltFR"}, {"beltRL"}, {"beltRR"},
        {"fault"}
    };

    for (const Col &c : cols)
    {
        const QString name = QString::fromLatin1(c.name);
        if (have.contains(name))
            continue;

        QSqlQuery alt(db);
        const QString sql = QStringLiteral(
            "ALTER TABLE `car_data` ADD COLUMN `%1` INTEGER NOT NULL DEFAULT 0").arg(name);
        if (!alt.exec(sql))
            qWarning() << "补列失败" << name << ":" << alt.lastError().text();
        else
            qDebug() << "老库已补列:" << name;
    }
}
