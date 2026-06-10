// ==== kline_data_loader.cpp - K线数据后台加载器（实现） =======================================
//
// 实现 K线数据的异步后台加载，核心两段式加载策略和周期合成回退机制。
//
// 两段式加载策略（分钟线特有）:
//   这是为了提升用户体验的关键设计。分钟线数据量可能很大
//   （数月的数据可达数万条），全量加载需要较长时间。
//
//   第1段（秒出）: 只读取尾部最近200~5000条数据，合成/直接显示
//      → 用户几乎立即看到最近一段时间的 K线走势
//
//   第2段（补全）: 读取全量数据，合成后再次 emit dataReady()
//      → 图表自动更新为完整数据集
//
//   两段式仅在预合成分钟表（min3/min5/min15/min30/min60）
//   和从 min1 合成时实施；日线/周线因数据量小，直接一次加载。
//
// 周期合成优先顺序:
//   1. 日线 → DAILY（直接读 "daily" 表）
//   2. 周线 → WEEKLY = weeklyFromDaily(daily_data)
//   3. 分钟线 → 检查预合成表存在 → 读预合成表
//   4. 分钟线 → 预合成表不存在 → 从 min1 表合成
//
// SQLite 性能调优（只读场景）:
//   - PRAGMA synchronous=OFF: 不等待 fsync，显著提升读速度
//   - PRAGMA journal_mode=OFF: 跳过热日志，减少磁盘 I/O
//   - PRAGMA mmap_size=67108864: 64MB 内存映射，避免 read() 系统调用
//
// ========================================================================================

#include "kline_data_loader.h"
#include <period_synthesizer.h>
#include <QFileInfo>
#include <algorithm>

namespace chengfeng {

// ── KlineDataLoader 构造与析构 ──────────────────────────────────────

KlineDataLoader::KlineDataLoader(QObject* parent) : QObject(parent) {}

KlineDataLoader::~KlineDataLoader() = default;

// ── 缓存查询 ────────────────────────────────────────────────────────

// 检查指定周期数据是否已加载到缓存中
// mutex_ 保护 cache_ 的并发访问
bool KlineDataLoader::hasData(klc::Period period) const {
    QMutexLocker lock(&mutex_);
    return cache_.contains(period);
}

// ── 合约切换 ────────────────────────────────────────────────────────

// 切换合约并触发异步加载流程
//
// 清空旧缓存，设置新的数据库路径，通过 QueuedConnection 将在
// 工作线程中执行 doLoad()。如果已有加載任务正在执行，则
// 忽略本次请求（防止覆盖）。
void KlineDataLoader::loadContract(const QString& dbPath) {
    {
        QMutexLocker lock(&mutex_);
        if (loading_) return; // 正在加载中，等当前任务完成
        pendingDbPath_ = dbPath;  // 设置新目标数据库
        cache_.clear();           // 清空旧合约缓存
        loading_ = true;          // 标记加载中
    }
    // 通过事件队列在工作线程上下文中异步执行
    QMetaObject::invokeMethod(this, "doLoad", Qt::QueuedConnection);
}

// ── 按需加载 ────────────────────────────────────────────────────────

// 按需请求加载指定周期
//
// 如果周期已缓存 → 直接跳过
// 如果没有设置的合约 → 跳过
// 否则标记为优先周期并入队，异步触发加载
void KlineDataLoader::loadPeriod(klc::Period period) {
    {
        QMutexLocker lock(&mutex_);
        if (cache_.contains(period)) return;       // 已有缓存
        if (pendingDbPath_.isEmpty()) return;       // 无合约
        queuedPeriods_.insert(period);              // 标记为优先
    }
    // 触发加载
    QMetaObject::invokeMethod(this, "doLoad", Qt::QueuedConnection);
}

// ── 加载执行（在工作线程上下文运行）────────────────────────────────

// doLoad — 实际加载逻辑
//
// 执行顺序:
//   1. 从 mutex_ 下读取 dbPath 和优先级队列
//   2. 验证数据库文件存在
//   3. 若无优先级 → 默认加载日线（DAILY）
//   4. 逐一调用 loadPeriodInternal() 加载每个周期
//   5. 完成后设置 loading_ = false
void KlineDataLoader::doLoad() {
    QString dbPath;
    QSet<klc::Period> priorities;
    {
        QMutexLocker lock(&mutex_);
        dbPath = pendingDbPath_;
        priorities = queuedPeriods_;
        queuedPeriods_.clear();
    }
    if (dbPath.isEmpty() || !QFileInfo::exists(dbPath)) {
        QMutexLocker lock(&mutex_);
        loading_ = false;
        return;
    }

    // 只加载请求的周期，不预加载其他
    if (priorities.isEmpty()) {
        priorities.insert(klc::Period::DAILY);  // 首次打开默认日线
    }

    for (auto p : priorities) {
        loadPeriodInternal(p);
    }

    QMutexLocker lock(&mutex_);
    loading_ = false;
}

// ── SQLite 数据读取辅助函数 ────────────────────────────────────────

// 从指定表中读取全部 K线，按时间升序排列
// 返回 klc::Bar 向量（klc 库定义的数据结构）
static QVector<klc::Bar> readSqliteBars(sqlite3* db, const QString& table) {
    QVector<klc::Bar> result;
    if (!db) return result;

    QByteArray fullSql = QByteArray("SELECT datetime,open,high,low,close,volume,open_oi FROM ")
                       + table.toUtf8() + " ORDER BY datetime";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, fullSql.constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return result;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        klc::Bar b;
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) b.datetime = QDateTime::fromString(QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
        b.open   = sqlite3_column_double(stmt, 1);
        b.high   = sqlite3_column_double(stmt, 2);
        b.low    = sqlite3_column_double(stmt, 3);
        b.close  = sqlite3_column_double(stmt, 4);
        b.volume = sqlite3_column_double(stmt, 5);
        b.openOi = sqlite3_column_double(stmt, 6);
        result.append(b);
    }
    sqlite3_finalize(stmt);
    return result;
}

// 快速读取表尾最近 N 条数据（DESC + LIMIT 后反转）
//
// 使用 ORDER BY datetime DESC 配合 LIMIT 快速获取表尾部数据，
// 避免全表扫描。读取后通过 std::reverse 恢复为时间升序。
// 用于两段式加载的第1段 — 快速返回最近数据。
static QVector<klc::Bar> readSqliteBarsTail(sqlite3* db, const QString& table, int limit) {
    QVector<klc::Bar> result;
    if (!db) return result;

    QByteArray sql = QByteArray("SELECT datetime,open,high,low,close,volume,open_oi FROM ")
                   + table.toUtf8() + " ORDER BY datetime DESC LIMIT " + QByteArray::number(limit);

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return result;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        klc::Bar b;
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) b.datetime = QDateTime::fromString(QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
        b.open   = sqlite3_column_double(stmt, 1);
        b.high   = sqlite3_column_double(stmt, 2);
        b.low    = sqlite3_column_double(stmt, 3);
        b.close  = sqlite3_column_double(stmt, 4);
        b.volume = sqlite3_column_double(stmt, 5);
        b.openOi = sqlite3_column_double(stmt, 6);
        result.append(b);  // DESC 顺序
    }
    sqlite3_finalize(stmt);

    // 反转为时间升序（前端期望升序数据）
    std::reverse(result.begin(), result.end());
    return result;
}

// ── 周期加载核心 ────────────────────────────────────────────────────

// 加载指定周期的 K线数据
//
// 策略树:
//   DAILY → 读 "daily" 表 → 直接返回
//   WEEKLY → 读 "daily" 表 → weeklyFromDaily(daily) 合成周线
//   分钟周期:
//     ├── 预合成表存在 → 读预合成表（两段式: tail 200 → 全量）
//     └── 预合成表不存在 → 从 min1 合成（两段式: tail 5000 → 全量）
//
// 两段式加载: 先 emit dataReady(快速版) 再 emit dataReady(完整版)
// 前端收到两次信号后自动更新为更完整的数据
void KlineDataLoader::loadPeriodInternal(klc::Period period) {
    QString dbPath;
    {
        QMutexLocker lock(&mutex_);
        if (cache_.contains(period)) return;  // 已缓存，跳过
        dbPath = pendingDbPath_;
    }
    if (dbPath.isEmpty()) return;

    // 以只读模式打开数据库
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return;
    }

    // 只读性能优化 PRAGMAs
    sqlite3_exec(db, "PRAGMA synchronous=OFF", nullptr, nullptr, nullptr);
    sqlite3_exec(db, "PRAGMA journal_mode=OFF", nullptr, nullptr, nullptr);
    sqlite3_exec(db, "PRAGMA mmap_size=67108864", nullptr, nullptr, nullptr); // 64MB mmap

    QVector<klc::Bar> bars;

    // ── 日线及以上周期 ──
    if (period >= klc::Period::DAILY) {
        bars = readSqliteBars(db, "daily");
        if (period == klc::Period::WEEKLY) {
            // 周线由日线合成：通过 PeriodSynthesizer 从日线聚合
            bars = klc::PeriodSynthesizer::weeklyFromDaily(bars);
        }
        sqlite3_close(db);
        {
            QMutexLocker lock(&mutex_);
            cache_[period] = bars;  // 缓存结果
        }
        emit dataReady(period, bars);
        return;
    }

    // ── 分钟线：优先读预合成表，其次从 min1 合成 ──

    // 预合成表映射（klc::Period 枚举 → SQLite 表名）
    // 这些表由数据采集阶段的 precompute 步骤生成
    static const QMap<klc::Period, QString> synthTables = {
        {klc::Period::MIN3,  "min3"},
        {klc::Period::MIN5,  "min5"},
        {klc::Period::MIN15, "min15"},
        {klc::Period::MIN30, "min30"},
        {klc::Period::HOUR1, "min60"},
    };

    QString tableName = synthTables.value(period);
    if (!tableName.isEmpty()) {
        // 检查预合成表是否存在（通过 sqlite_master 查询）
        sqlite3_stmt* checkStmt = nullptr;
        QByteArray checkSql = QByteArray("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name='")
                            + tableName.toUtf8() + "'";
        if (sqlite3_prepare_v2(db, checkSql.constData(), -1, &checkStmt, nullptr) == SQLITE_OK
            && sqlite3_step(checkStmt) == SQLITE_ROW && sqlite3_column_int(checkStmt, 0) > 0) {
            sqlite3_finalize(checkStmt);

            // 第1段：秒出 — 只加载尾部 200 条（约3-6小时数据）
            //        用户几乎立即看到最近的走势
            QVector<klc::Bar> quick = readSqliteBarsTail(db, tableName, 200);
            if (!quick.isEmpty()) {
                QMutexLocker lock(&mutex_);
                cache_[period] = quick;
                emit dataReady(period, quick);
            }

            // 第2段：补齐全量数据，第二次 emit 更新图表
            bars = readSqliteBars(db, tableName);
            sqlite3_close(db);
            {
                QMutexLocker lock(&mutex_);
                cache_[period] = bars;
            }
            emit dataReady(period, bars);
            return;
        }
        sqlite3_finalize(checkStmt);
    }

    // ── 回退：从 min1 合成（预合成表不存在时的兜底策略）──

    // 第1段：快速读取尾部 5000 条 min1，合成后立即显示
    //        5000条×1分钟≈3.5个交易日，足够用户看到最近走势
    {
        QVector<klc::Bar> quickMin1 = readSqliteBarsTail(db, "min1", 5000);
        if (!quickMin1.isEmpty()) {
            QVector<klc::Bar> quickBars;
            if (period == klc::Period::MIN1) {
                quickBars = quickMin1;  // MIN1 无需合成
            } else {
                // 通过 PeriodSynthesizer 将 1分钟线合成为目标周期
                quickBars = klc::PeriodSynthesizer::synthesize(quickMin1, period);
            }
            if (!quickBars.isEmpty()) {
                QMutexLocker lock(&mutex_);
                cache_[period] = quickBars;
                emit dataReady(period, quickBars);  // 第1次发送
            }
        }
    }

    // 第2段：读取全部 min1，完整合成
    {
        QVector<klc::Bar> fullMin1 = readSqliteBars(db, "min1");
        sqlite3_close(db);

        QVector<klc::Bar> fullBars;
        if (period == klc::Period::MIN1) {
            fullBars = fullMin1;
        } else {
            fullBars = klc::PeriodSynthesizer::synthesize(fullMin1, period);
        }

        QMutexLocker lock(&mutex_);
        cache_[period] = fullBars;
        emit dataReady(period, fullBars);  // 第2次发送（完整数据）
    }
}

// ── KlineLoaderThread 线程管理 ─────────────────────────────────────

// 构造工作线程并将 KlineDataLoader 移入线程上下文
//
// 关键步骤:
//   1. 创建 QThread（不继承，使用 moveToThread 模式）
//   2. 创建 KlineDataLoader，调用 moveToThread 移入工作线程
//   3. 连接 QThread::finished → loader deleteLater，保证线程退出时清理
//   4. 启动线程 (start())
//
// 线程安全:
//   - 加载器对象的所有槽函数在工作线程中执行
//   - 信号从工作线程发出，主线程通过 Qt::AutoConnection 队列接收
KlineLoaderThread::KlineLoaderThread() {
    thread_ = new QThread();
    loader_ = new KlineDataLoader();
    loader_->moveToThread(thread_);
    connect(thread_, &QThread::finished, loader_, &QObject::deleteLater);
    thread_->start();
}

// 析构 — 等待线程安全退出
// quit() → 事件循环退出 → wait(3000) 最多等3秒
KlineLoaderThread::~KlineLoaderThread() {
    thread_->quit();
    thread_->wait(3000);
}

} // namespace chengfeng
