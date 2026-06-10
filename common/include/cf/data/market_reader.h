// ===================================================================
// cf/data/market_reader.h — 合约 SQLite 行情读取器
// ===================================================================
//
// server 与 backtest 共用的只读行情访问层（此前各持一份 DbReader）。
//
// 设计特点：
//   1. RAII：构造打开数据库、析构关闭；移动语义（禁拷贝）
//   2. 只读访问（SQLITE_OPEN_READONLY），不修改生产数据
//   3. 流式读取（逐行回调）与批量读取（vector）两种模式
//   4. datetime 统一为真 UTC epoch 毫秒（经 cf::time 解析）
//
// 表结构（daily / min1 / minN）：
//   datetime TEXT('YYYY-MM-DD HH:MM:SS' 北京时间), open, high, low, close,
//   volume, [open_oi]
//
// ===================================================================

#pragma once

#include <functional>
#include <string>
#include <vector>

#include "cf/data/market_types.h"

struct sqlite3;  // 前向声明，避免在头文件暴露 sqlite3.h

namespace cf::data {

/// 合约 SQLite 数据库只读读取器。
class MarketReader {
public:
    /// @param dbPath SQLite 文件路径
    /// @throws std::runtime_error 文件不存在或无法打开
    explicit MarketReader(const std::string& dbPath);
    ~MarketReader();

    MarketReader(const MarketReader&)            = delete;
    MarketReader& operator=(const MarketReader&) = delete;
    MarketReader(MarketReader&&) noexcept;
    MarketReader& operator=(MarketReader&&) noexcept;

    bool               isOpen() const { return db_ != nullptr; }
    const std::string& path()   const { return path_; }

    /// 表行数（查询失败返回 0）。
    int64_t rowCount(const std::string& table);

    /// 表内最早/最晚交易日（北京当天 00:00，真 UTC epoch 毫秒）。
    int64_t minDatetime(const std::string& table);
    int64_t maxDatetime(const std::string& table);

    /// 流式读取：逐行回调，回调返回 false 可提前终止。返回实际读取行数。
    using BarCallback = std::function<bool(const Bar&)>;
    int readKlines(const std::string& table, const BarCallback& callback, int limit = -1);

    /// 批量读取整表（按 datetime 升序）。
    std::vector<Bar> loadKlines(const std::string& table, int limit = -1);

    /// 统计某列的空值/零值行数（OHLC 中 0 亦视为异常）；查询失败返回 -1。
    int nullCount(const std::string& table, const std::string& column);

private:
    std::string path_;
    sqlite3*    db_ = nullptr;
};

} // namespace cf::data
