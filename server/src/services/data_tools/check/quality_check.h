// ===================================================================
// quality_check.h — 数据质量检查模块
// ===================================================================
//
// 对合约数据库执行完整性检查，识别数据质量问题。
//
// 检查项（6 种）：
//   ┌──────────────────┬──────────────────────────────────────────┐
//   │ 检查项            │ 检测逻辑                                 │
//   ├──────────────────┼──────────────────────────────────────────┤
//   │ NULL_VALUE       │ OHLC 任意字段为 NULL 或 0                 │
//   │ PRICE_ANOMALY    │ high < low 或 OHLC 逻辑不一致             │
//   │ DATE_GAP         │ 相邻 K 线间隔超过阈值（节假日除外）        │
//   │ VOLUME_SPIKE     │ 成交量超过均值 + 5σ                       │
//   │ DUPLICATE_ROW    │ 同一时间戳出现多行                        │
//   │ MISSING_PERIOD   │ 分钟线在交易时段内缺失（预留）             │
//   └──────────────────┴──────────────────────────────────────────┘
//
// 严重程度分级：
//   INFO  → 正常现象（节假日跳空、低量时段零值）
//   WARN  → 需关注但不影响使用（价格异常、成交量峰值）
//   ERROR → 数据损坏（重复行、缺失时段）
//
// ===================================================================

#pragma once

#include "../core/types.h"
#include "cf/data/market_reader.h"
#include <memory>

namespace dt {

/// 数据质量检查器
///
/// 对合约 SQLite 数据库执行多项检查，生成 QualityReport。
/// 支持单文件检查和目录批量检查。
class QualityChecker {
public:
    /// 构造函数
    /// @param config 质检任务配置（输入目录、线程数、阈值等）
    explicit QualityChecker(const TaskConfig& config);

    ~QualityChecker() = default;

    /// 检查单个数据库文件
    /// @param dbPath SQLite 数据库文件路径
    /// @return 完整的质检报告
    QualityReport check(const std::string& dbPath);

    /// 检查整个目录（递归所有 .db 文件）
    /// @param dirPath 目录路径
    /// @return 所有数据库的质检报告列表
    std::vector<QualityReport> checkDirectory(const std::string& dirPath);

private:
    // ── 各项检查方法 ─────────────────────────────────────────

    /// 检查空值（open/high/low/close/volume 为 0）
    void checkNullValues(cf::data::MarketReader& reader, const std::string& table,
                           QualityReport& report);

    /// 检查价格异常（high<low, open/close 不在 [low,high] 范围）
    void checkPriceAnomalies(cf::data::MarketReader& reader, const std::string& table,
                               QualityReport& report);

    /// 检查日期跳空（相邻 K 线间隔超过阈值）
    void checkDateGaps(cf::data::MarketReader& reader, const std::string& table,
                         QualityReport& report);

    /// 检查重复行（同一时间戳多行数据）
    void checkDuplicates(cf::data::MarketReader& reader, const std::string& table,
                          QualityReport& report);

    /// 检查成交量异常峰值（超过均值 + 5 倍标准差）
    void checkVolumeSpikes(cf::data::MarketReader& reader, const std::string& table,
                             QualityReport& report);

    // ── 工具方法 ─────────────────────────────────────────────

    /// 判断时间戳是否为周末（周六或周日）
    bool isWeekend(int64_t ts) const;

    /// 交易日日内分钟线数量（约 5.75 小时 × 60 = 345 分钟）
    static constexpr int TRADING_MINUTES_PER_DAY = 345;

    TaskConfig config_;  ///< 质检任务配置
};

} // namespace dt
