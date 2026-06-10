// ===================================================================
// cf/data/market_reader.cpp — 合约 SQLite 行情读取器实现
// ===================================================================

#include "cf/data/market_reader.h"

#include <sqlite3.h>

#include <sstream>
#include <stdexcept>

#include "cf/time/bjtime.h"

namespace cf::data {

// ── 构造 / 析构 / 移动 ────────────────────────────────────────

MarketReader::MarketReader(const std::string& dbPath)
    : path_(dbPath)
{
    // 只读 + 无互斥锁（数据不被修改，省去线程同步开销）
    int rc = sqlite3_open_v2(path_.c_str(), &db_,
                             SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        std::ostringstream oss;
        oss << "MarketReader: 无法打开数据库 " << path_
            << " (" << sqlite3_errmsg(db_) << ")";
        sqlite3_close(db_);
        db_ = nullptr;
        throw std::runtime_error(oss.str());
    }
    // 只读场景下的性能优化：8MB 缓存 + 关闭 fsync 等待
    sqlite3_exec(db_, "PRAGMA cache_size = -8000", nullptr, nullptr, nullptr);
    sqlite3_exec(db_, "PRAGMA synchronous = OFF", nullptr, nullptr, nullptr);
}

MarketReader::~MarketReader() {
    if (db_) sqlite3_close(db_);
}

MarketReader::MarketReader(MarketReader&& other) noexcept
    : path_(std::move(other.path_)), db_(other.db_)
{
    other.db_ = nullptr;
}

MarketReader& MarketReader::operator=(MarketReader&& other) noexcept {
    if (this != &other) {
        if (db_) sqlite3_close(db_);
        path_     = std::move(other.path_);
        db_       = other.db_;
        other.db_ = nullptr;
    }
    return *this;
}

// ── 元数据 ────────────────────────────────────────────────────

int64_t MarketReader::rowCount(const std::string& table) {
    if (!db_) return 0;
    const std::string sql = "SELECT COUNT(*) FROM " + table;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        return 0;
    int64_t count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        count = sqlite3_column_int64(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

/// MIN/MAX(datetime) 的公共实现：取日期部分(北京当天 00:00) → 真 UTC 毫秒。
static int64_t aggDate(sqlite3* db, const char* agg, const std::string& table) {
    const std::string sql = std::string("SELECT ") + agg + "(datetime) FROM " + table;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        return 0;
    int64_t val = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
        if (text) val = cf::time::parseBeijingDateMs(text);
    }
    sqlite3_finalize(stmt);
    return val;
}

int64_t MarketReader::minDatetime(const std::string& table) {
    return db_ ? aggDate(db_, "MIN", table) : 0;
}

int64_t MarketReader::maxDatetime(const std::string& table) {
    return db_ ? aggDate(db_, "MAX", table) : 0;
}

// ── K 线读取 ──────────────────────────────────────────────────

/// 从当前行解析 Bar（列顺序固定：datetime,open,high,low,close,volume,open_oi）。
static Bar parseRow(sqlite3_stmt* stmt) {
    Bar b;
    const auto* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
    if (dt) b.datetime = cf::time::parseBeijingMs(dt);
    b.open    = sqlite3_column_double(stmt, 1);
    b.high    = sqlite3_column_double(stmt, 2);
    b.low     = sqlite3_column_double(stmt, 3);
    b.close   = sqlite3_column_double(stmt, 4);
    b.volume  = sqlite3_column_double(stmt, 5);
    b.openOi  = sqlite3_column_double(stmt, 6);
    return b;
}

int MarketReader::readKlines(const std::string& table,
                             const BarCallback& callback, int limit) {
    if (!db_) return 0;
    std::string sql = "SELECT datetime,open,high,low,close,volume,open_oi FROM "
                    + table + " ORDER BY datetime";
    if (limit > 0) sql += " LIMIT " + std::to_string(limit);

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        return 0;

    int count = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        ++count;
        if (!callback(parseRow(stmt))) break;  // 回调 false → 提前终止
    }
    sqlite3_finalize(stmt);
    return count;
}

std::vector<Bar> MarketReader::loadKlines(const std::string& table, int limit) {
    std::vector<Bar> bars;
    readKlines(table, [&](const Bar& b) { bars.push_back(b); return true; }, limit);
    return bars;
}

int MarketReader::nullCount(const std::string& table, const std::string& column) {
    if (!db_) return -1;
    // 统计空值或零值（0 在 OHLC 中也视为异常）
    const std::string sql = "SELECT COUNT(*) FROM " + table + " WHERE "
                          + column + " IS NULL OR " + column + " = 0";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, nullptr) != SQLITE_OK)
        return -1;
    int count = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW)
        count = sqlite3_column_int(stmt, 0);
    sqlite3_finalize(stmt);
    return count;
}

} // namespace cf::data
