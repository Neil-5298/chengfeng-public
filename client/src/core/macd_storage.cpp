// ==== macd_storage.cpp - MACD 计算结果持久化缓存（实现） ======================================
//
// 实现 MacdStorage 类，将 MACD 指标计算结果存储到 SQLite 缓存数据库。
//
// 数据库设计:
//   表名: macd_results
//   UNIQUE(ts_code, timeframe, datetime, fast_period, slow_period, signal_period)
//   → 1根K线 + 1组参数 = 1条记录，INSERT OR REPLACE 保证幂等写入
//
// 日期格式策略:
//   日线/周线: "yyyy-MM-dd"      — 无时分秒，节省存储
//   分钟线:   "yyyy-MM-dd HH:mm" — 保留分钟精度（秒级省略，因数据粒度到分钟）
//
// WAL 模式优势:
//   - 读写不互斥: 读取操作不阻塞写入，写入操作不阻塞读取
//   - 跨连接可见: checkpoint 后其他连接可读取最新写入
//   - 崩溃恢复: WAL 日志在异常退出后自动恢复
//
// 事务批量写入:
//   单条 INSERT 每行触发一次磁盘 fsync → 极慢（~几十行/秒）
//   事务包裹 → 全部写入完成后一次 fsync → 极快（~数万行/秒）
//
// ========================================================================================

#include "macd_storage.h"
#include "sqlite3.h"
#include <QDir>
#include <QFileInfo>
#include "spdlog/spdlog.h"

// ── PIMPL 内部实现 ──────────────────────────────────────────────────

struct MacdStorage::Impl {
    sqlite3* db = nullptr;  ///< SQLite 数据库句柄
    QString  dbPath;         ///< 数据库文件路径

    ~Impl() { if (db) sqlite3_close(db); }
};

// ── 构造与析构 ──────────────────────────────────────────────────────

// 构造 — 记录数据库路径，不立即打开（由 init() 负责）
MacdStorage::MacdStorage(const QString& dbPath) : d(new Impl) {
    d->dbPath = dbPath;
}

MacdStorage::~MacdStorage() { delete d; }

// ── 数据库初始化 ────────────────────────────────────────────────────

// 初始化数据库: 创建目录 → 打开连接 → 建表 → 启用 WAL
//
// 建表 SQL 要点:
//   - macd_results: 主表，含复合 UNIQUE 约束防止重复
//   - idx_macd_code_time: 复合索引加速按合约+周期+时间的查询
//   - SQL 使用原始字符串 R"(...)" 提高可读性
//
// 返回值: false 表示初始化失败（磁盘满、权限不足等），调用方应处理
bool MacdStorage::init() {
    // 确保数据库文件所在目录存在
    QDir dir = QFileInfo(d->dbPath).absoluteDir();
    if (!dir.exists())
        dir.mkpath(".");

    // 以读写+创建模式打开（首次运行自动创建数据库文件）
    int rc = sqlite3_open_v2(
        d->dbPath.toUtf8().constData(), &d->db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);

    if (rc != SQLITE_OK) {
        spdlog::warn("MacdStorage: 无法打开数据库 {}", d->dbPath.toStdString());
        return false;
    }

    // WAL 模式 — Write-Ahead Logging
    // 优势: 允许并发读 + 写，不影响读取性能
    sqlite3_exec(d->db, "PRAGMA journal_mode=WAL", nullptr, nullptr, nullptr);

    // DDL: 建表 + 索引（IF NOT EXISTS 保证幂等）
    const char* createSql = R"(
        CREATE TABLE IF NOT EXISTS macd_results (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            ts_code TEXT NOT NULL,
            variety TEXT NOT NULL,
            timeframe TEXT NOT NULL,
            datetime TEXT NOT NULL,
            close REAL,
            dif REAL,
            dea REAL,
            macd_hist REAL,
            signal INTEGER DEFAULT 0,
            fast_period INTEGER,
            slow_period INTEGER,
            signal_period INTEGER,
            calculated_at TEXT,
            UNIQUE(ts_code, timeframe, datetime, fast_period, slow_period, signal_period)
        );
        CREATE INDEX IF NOT EXISTS idx_macd_code_time
            ON macd_results(ts_code, timeframe, datetime);
    )";

    char* errMsg = nullptr;
    rc = sqlite3_exec(d->db, createSql, nullptr, nullptr, &errMsg);
    if (rc != SQLITE_OK) {
        spdlog::warn("MacdStorage: 创建表失败 {}", errMsg);
        sqlite3_free(errMsg);
        return false;
    }

    return true;
}

// ── 批量保存（事务写入）─────────────────────────────────────────────

// 将 MACD 计算结果向量批量写入 SQLite，使用事务提升性能
//
// 写入流程:
//   1. BEGIN TRANSACTION 开启事务
//   2. 准备 INSERT OR REPLACE 语句（根据 UNIQUE 约束自动覆盖）
//   3. 遍历 rows，逐行绑定参数并执行
//   4. COMMIT 提交事务
//   5. WAL checkpoint 确保跨连接可见
//
// 日期格式: 日线/周线使用 "yyyy-MM-dd"，分钟线使用 "yyyy-MM-dd HH:mm"
bool MacdStorage::saveResults(const QString& tsCode, const QString& variety,
                               const QString& timeframe, int fastPeriod,
                               int slowPeriod, int signalPeriod,
                               const QVector<MacdRow>& rows) {
    if (!d->db || rows.isEmpty()) return false;

    // 开启事务 — 批量写入的性能关键
    sqlite3_exec(d->db, "BEGIN TRANSACTION", nullptr, nullptr, nullptr);

    // INSERT OR REPLACE: 若违反 UNIQUE 约束则替换已有记录（幂等性保证）
    const char* insertSql = R"(
        INSERT OR REPLACE INTO macd_results
        (ts_code, variety, timeframe, datetime, close, dif, dea, macd_hist, signal,
         fast_period, slow_period, signal_period, calculated_at)
        VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, insertSql, -1, &stmt, nullptr) != SQLITE_OK) {
        sqlite3_exec(d->db, "ROLLBACK", nullptr, nullptr, nullptr);
        spdlog::warn("MacdStorage: prepare insert failed");
        return false;
    }

    QString calculatedAt = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss");

    for (const auto& row : rows) {
        sqlite3_reset(stmt);      // 重置语句状态以复用
        sqlite3_clear_bindings(stmt); // 清除上一次的绑定

        // 根据周期选择日期格式
        QString dtStr;
        if (timeframe == QStringLiteral("日线") || timeframe == QStringLiteral("周线"))
            dtStr = row.datetime.toString("yyyy-MM-dd");      // 日线仅保留日期
        else
            dtStr = row.datetime.toString("yyyy-MM-dd HH:mm"); // 分钟线保留到分钟

        // 绑定 13 个参数（按 ? 占位符顺序）
        sqlite3_bind_text(stmt, 1,  tsCode.toUtf8().constData(),    -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2,  variety.toUtf8().constData(),    -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3,  timeframe.toUtf8().constData(),  -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4,  dtStr.toUtf8().constData(),      -1, SQLITE_TRANSIENT);
        sqlite3_bind_double(stmt, 5,  row.close);
        sqlite3_bind_double(stmt, 6,  row.dif);
        sqlite3_bind_double(stmt, 7,  row.dea);
        sqlite3_bind_double(stmt, 8,  row.macd);   // 存储为 macd_hist
        sqlite3_bind_int(stmt,    9,  row.signal);
        sqlite3_bind_int(stmt,    10, fastPeriod);
        sqlite3_bind_int(stmt,    11, slowPeriod);
        sqlite3_bind_int(stmt,    12, signalPeriod);
        sqlite3_bind_text(stmt, 13,  calculatedAt.toUtf8().constData(), -1, SQLITE_TRANSIENT);

        if (sqlite3_step(stmt) != SQLITE_DONE) {
            spdlog::warn("MacdStorage: insert row failed for {} {}", tsCode.toStdString(), dtStr.toStdString());
        }
    }

    sqlite3_finalize(stmt);
    sqlite3_exec(d->db, "COMMIT", nullptr, nullptr, nullptr);

    // WAL checkpoint: 将 WAL 日志同步到主数据库文件
    // SQLITE_CHECKPOINT_PASSIVE = 不阻塞读写，尽力而为
    sqlite3_wal_checkpoint_v2(d->db, nullptr, SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr);

    return true;
}

// ── 数据加载 ────────────────────────────────────────────────────────

// 从缓存加载 MACD 结果 — 按时间升序排列
//
// 日期解析策略:
//   - 日线/周线: 格式 "yyyy-MM-dd" → QDateTime(date, QTime(0,0))
//   - 分钟线:   格式 "yyyy-MM-dd HH:mm" → QDateTime::fromString()
//   通过 timeframe 字符串判断使用哪种解析方式
QVector<MacdRow> MacdStorage::loadResults(const QString& tsCode, const QString& timeframe,
                                           int fastPeriod, int slowPeriod, int signalPeriod) {
    QVector<MacdRow> results;
    if (!d->db) return results;

    const char* sql = R"(
        SELECT datetime, close, dif, dea, macd_hist, signal
        FROM macd_results
        WHERE ts_code = ? AND timeframe = ? AND fast_period = ? AND slow_period = ? AND signal_period = ?
        ORDER BY datetime ASC
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return results;

    sqlite3_bind_text(stmt, 1, tsCode.toUtf8().constData(),   -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt,  3, fastPeriod);
    sqlite3_bind_int(stmt,  4, slowPeriod);
    sqlite3_bind_int(stmt,  5, signalPeriod);

    bool isDaily = (timeframe == QStringLiteral("日线") || timeframe == QStringLiteral("周线"));

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        MacdRow row;
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) {
            QString dtStr = QString::fromUtf8(dt);
            if (isDaily)
                // 日线日期格式: "yyyy-MM-dd" → 构造 QDateTime(date, 00:00:00)
                row.datetime = QDateTime(QDate::fromString(dtStr, "yyyy-MM-dd"), QTime(0, 0));
            else
                // 分钟线日期格式: "yyyy-MM-dd HH:mm"
                row.datetime = QDateTime::fromString(dtStr, "yyyy-MM-dd HH:mm");
        }
        row.close  = sqlite3_column_double(stmt, 1);
        row.dif    = sqlite3_column_double(stmt, 2);
        row.dea    = sqlite3_column_double(stmt, 3);
        row.macd   = sqlite3_column_double(stmt, 4);
        row.signal = sqlite3_column_int(stmt, 5);
        results.append(row);
    }

    sqlite3_finalize(stmt);
    return results;
}

// ── 缓存查询 ────────────────────────────────────────────────────────

// 检查是否已存在指定条件的 MACD 计算结果
// 使用 SELECT COUNT(*) 快速判断，存在任意行即返回 true
bool MacdStorage::hasResults(const QString& tsCode, const QString& timeframe,
                              int fastPeriod, int slowPeriod, int signalPeriod) {
    if (!d->db) return false;

    const char* sql = R"(
        SELECT COUNT(*) FROM macd_results
        WHERE ts_code = ? AND timeframe = ? AND fast_period = ? AND slow_period = ? AND signal_period = ?
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return false;

    sqlite3_bind_text(stmt, 1, tsCode.toUtf8().constData(),   -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt,  3, fastPeriod);
    sqlite3_bind_int(stmt,  4, slowPeriod);
    sqlite3_bind_int(stmt,  5, signalPeriod);

    bool has = false;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        has = sqlite3_column_int(stmt, 0) > 0;

    sqlite3_finalize(stmt);
    return has;
}

// ── 缓存删除 ────────────────────────────────────────────────────────

// 删除指定条件的 MACD 结果缓存
// 用于参数变更或数据源更新后的强制重新计算场景
bool MacdStorage::deleteResults(const QString& tsCode, const QString& timeframe,
                                 int fastPeriod, int slowPeriod, int signalPeriod) {
    if (!d->db) return false;

    const char* sql = R"(
        DELETE FROM macd_results
        WHERE ts_code = ? AND timeframe = ? AND fast_period = ? AND slow_period = ? AND signal_period = ?
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return false;

    sqlite3_bind_text(stmt, 1, tsCode.toUtf8().constData(),   -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt,  3, fastPeriod);
    sqlite3_bind_int(stmt,  4, slowPeriod);
    sqlite3_bind_int(stmt,  5, signalPeriod);

    int rc = sqlite3_step(stmt);
    sqlite3_finalize(stmt);

    return rc == SQLITE_DONE;
}

// ── 最后缓存时间查询 ────────────────────────────────────────────────

// 获取已缓存 MACD 数据的最新时间戳 — 增量计算的关键
//
// 使用 SELECT MAX(datetime) 获取指定条件下的最大时间。
// 返回空 QDateTime 表示无缓存，需全量计算。
//
// 增量计算流程:
//   1. 调用 lastCachedTime() 获取 t_last
//   2. 读取从 t_last 之后的 K线数据
//   3. 计算这些新 K 线的 MACD，追加到缓存结果
//   4. saveResults() 写入新增行（INSERT OR REPLACE 保证幂等）
QDateTime MacdStorage::lastCachedTime(const QString& tsCode, const QString& timeframe,
                                       int fastPeriod, int slowPeriod, int signalPeriod) {
    if (!d->db) return {};

    const char* sql = R"(
        SELECT MAX(datetime) FROM macd_results
        WHERE ts_code = ? AND timeframe = ? AND fast_period = ? AND slow_period = ? AND signal_period = ?
    )";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK) return {};

    sqlite3_bind_text(stmt, 1, tsCode.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, timeframe.toUtf8().constData(), -1, SQLITE_TRANSIENT);
    sqlite3_bind_int(stmt, 3, fastPeriod);
    sqlite3_bind_int(stmt, 4, slowPeriod);
    sqlite3_bind_int(stmt, 5, signalPeriod);

    QDateTime result;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) {
            QString dtStr = QString::fromUtf8(dt);
            bool isDaily = (timeframe == QStringLiteral("日线") || timeframe == QStringLiteral("周线"));
            if (isDaily)
                result = QDateTime(QDate::fromString(dtStr, "yyyy-MM-dd"), QTime(0, 0));
            else
                result = QDateTime::fromString(dtStr, "yyyy-MM-dd HH:mm");
        }
    }
    sqlite3_finalize(stmt);
    return result;
}

// ── WAL Checkpoint ──────────────────────────────────────────────────

// 强制执行 WAL checkpoint（被动模式）
// 用于外部触发同步，确保写入对其他连接可见
void MacdStorage::checkpoint() {
    if (d->db)
        sqlite3_wal_checkpoint_v2(d->db, nullptr, SQLITE_CHECKPOINT_PASSIVE, nullptr, nullptr);
}
