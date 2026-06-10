// ==== data_reader.cpp - SQLite K线数据读取器（实现） ==========================================
//
// 实现 DataReader 类，封装 sqlite3 的只读操作。
//
// PIMPL 结构:
//   对外暴露 DataReader 接口，内部通过 Impl 持有 sqlite3* 句柄。
//   ~Impl() 负责关闭数据库连接。
//
// SQL 安全:
//   - 表名通过 QString 拼接（来源为调用方常量，非用户输入）
//   - 时间参数使用 sqlite3_bind_text 参数化绑定
//   - 以只读模式打开数据库，防止误修改
//
// 查询模式:
//   readKlines()      — 通用读取，按时间升序 + 可选 LIMIT
//   readKlineSince()  — 增量读取，WHERE datetime > ? + 参数化绑定
//   rowCount()        — SELECT COUNT(*) 快速统计
//
// ========================================================================================

#include "data_reader.h"
#include "sqlite3.h"
#include "spdlog/spdlog.h"

// ── PIMPL 内部实现 ──────────────────────────────────────────────────

struct DataReader::Impl {
    sqlite3* db = nullptr;  ///< SQLite 数据库句柄
    QString  path;           ///< 数据库文件路径（用于日志）

    ~Impl() { if (db) sqlite3_close(db); }
};

// ── 构造与析构 ──────────────────────────────────────────────────────

// 以只读模式打开 SQLite 数据库
// 使用 SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX 保证线程安全读取
// 打开失败时记录警告并置 db 为 nullptr
DataReader::DataReader(const QString& dbPath) : d(new Impl) {
    d->path = dbPath;
    int rc = sqlite3_open_v2(
        dbPath.toUtf8().constData(), &d->db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        spdlog::warn("DataReader: 无法打开 {}", dbPath.toStdString());
        sqlite3_close(d->db);
        d->db = nullptr;
    }
}

DataReader::~DataReader() { delete d; }

// ── 状态查询 ────────────────────────────────────────────────────────

// 数据库是否成功打开
bool DataReader::isOpen() const { return d->db != nullptr; }

// ── 统计查询 ────────────────────────────────────────────────────────

// 获取表行数 — 使用 SELECT COUNT(*) 快速统计
// 数据库未打开时返回 0
int DataReader::rowCount(const QString& table) {
    if (!d->db) return 0;
    // 注意: 表名直接拼接来自调用方可信字符串，非外部输入
    auto sql = "SELECT COUNT(*) FROM " + table.toUtf8();
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql.constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return 0;
    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

// ── K线数据通用读取（静态辅助函数）─────────────────────────────────

// 从指定表中读取 K线数据，按时间升序排列，支持 LIMIT 限制
// 列顺序固定为: datetime, open, high, low, close, volume, open_oi
static QVector<KLineData> readKlines(sqlite3* db, const QString& table, int limit) {
    QVector<KLineData> result;
    if (!db) return result;

    QString sql = "SELECT datetime,open,high,low,close,volume,open_oi FROM "
                  + table + " ORDER BY datetime";
    if (limit > 0) sql += " LIMIT " + QString::number(limit);

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.toUtf8().constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return result;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        KLineData k;
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) k.datetime = QDateTime::fromString(QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
        k.open   = sqlite3_column_double(stmt, 1);
        k.high   = sqlite3_column_double(stmt, 2);
        k.low    = sqlite3_column_double(stmt, 3);
        k.close  = sqlite3_column_double(stmt, 4);
        k.volume = sqlite3_column_double(stmt, 5);
        k.openOi = sqlite3_column_double(stmt, 6);
        result.append(k);
    }
    sqlite3_finalize(stmt);
    return result;
}

// ── 公开读取接口 ────────────────────────────────────────────────────

// 读取日线数据
QVector<KLineData> DataReader::readDaily(int limit) {
    return readKlines(d->db, "daily", limit);
}

// 读取1分钟线数据
QVector<KLineData> DataReader::readMin1(int limit) {
    return readKlines(d->db, "min1", limit);
}

// 读取任意表 K线
QVector<KLineData> DataReader::readKline(const QString& table, int limit) {
    return readKlines(d->db, table, limit);
}

// ── 增量读取（按时间过滤）──────────────────────────────────────────

// 读取指定时间点之后的数据 — 用于增量更新场景
// 使用参数化查询（sqlite3_bind_text）绑定时间参数，
// 避免字符串拼接带来的潜在问题。
QVector<KLineData> DataReader::readKlineSince(const QString& table, const QDateTime& since, int limit) {
    if (!d->db) return {};

    // ? 占位符为 since 时间参数
    QString sql = "SELECT datetime,open,high,low,close,volume,open_oi FROM "
                  + table + " WHERE datetime > ? ORDER BY datetime";
    if (limit > 0) sql += " LIMIT " + QString::number(limit);

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql.toUtf8().constData(), -1, &stmt, nullptr) != SQLITE_OK)
        return {};

    // 绑定时间参数（格式统一为 "yyyy-MM-dd HH:mm:ss"）
    QString sinceStr = since.toString("yyyy-MM-dd HH:mm:ss");
    sqlite3_bind_text(stmt, 1, sinceStr.toUtf8().constData(), -1, SQLITE_TRANSIENT);

    QVector<KLineData> result;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        KLineData k;
        const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (dt) k.datetime = QDateTime::fromString(QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
        k.open   = sqlite3_column_double(stmt, 1);
        k.high   = sqlite3_column_double(stmt, 2);
        k.low    = sqlite3_column_double(stmt, 3);
        k.close  = sqlite3_column_double(stmt, 4);
        k.volume = sqlite3_column_double(stmt, 5);
        k.openOi = sqlite3_column_double(stmt, 6);
        result.append(k);
    }
    sqlite3_finalize(stmt);
    return result;
}

// ── 合约元信息读取 ─────────────────────────────────────────────────

// 读取 contract_info 表中的所有键值对，填充 ContractInfo 结构体
// contract_info 表结构: key TEXT, value TEXT
// 字段映射: 使用 if-else 链将 key 映射到对应成员
ContractInfo DataReader::readContractInfo() {
    ContractInfo info;
    if (!d->db) return info;  // 数据库未打开，返回空结构体

    const char* sql = "SELECT key, value FROM contract_info";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(d->db, sql, -1, &stmt, nullptr) != SQLITE_OK)
        return info;

    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QString key = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
        QString val = QString::fromUtf8(
            reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));

        // 字段映射 — 将 SQL key-value 展开到 C++ 结构体成员
        if (key == "ts_code")        info.tsCode = val;
        else if (key == "symbol")    info.symbol = val;
        else if (key == "exchange")  info.exchange = val;
        else if (key == "name")      info.name = val;
        else if (key == "list_date") info.listDate = val;
        else if (key == "delist_date") info.delistDate = val;
        else if (key == "multiplier") info.multiplier = val.toInt();
        else if (key == "price_tick") info.priceTick = val.toDouble();
        else if (key == "daily_count")  info.dailyCount = val.toInt();
        else if (key == "min1_count")   info.min1Count = val.toInt();
        else if (key == "daily_start")  info.dailyStart = val;
        else if (key == "daily_end")    info.dailyEnd = val;
        else if (key == "min1_start")   info.min1Start = val;
        else if (key == "min1_end")     info.min1End = val;
    }
    sqlite3_finalize(stmt);
    return info;
}
