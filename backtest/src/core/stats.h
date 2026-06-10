#pragma once
// ===================================================================
// stats.h — 回测统计模块（绩效指标计算）
// ===================================================================
//
// 计算回测结果的核心绩效指标：
//   - 总盈亏 (Total PnL)
//   - 胜率 (Win Rate)
//   - 最大回撤 (Max Drawdown)
//   - 夏普比率 (Sharpe Ratio)
//   - 平均盈利 / 平均亏损
//   - 权益曲线 (Equity Curve)
//
// 设计要点：
//   1. 每笔成交自动累加盈亏，支持增量更新
//   2. 权益曲线每个 K 线采样一次（用于回撤和夏普计算）
//   3. 年化参数可配置（默认 240 天/年 × 240 根/天 = 57600 bars）
//
// ===================================================================

#include "types.h"
#include <vector>
#include <cmath>
#include <algorithm>

namespace backtest {

/// 绩效统计类
///
/// 收集并汇总回测运行期间的全部统计指标。
///
/// 使用方式：
///   1. 每笔成交后调用 addTrade() 记录盈亏
///   2. 每根 K 线结束时调用 addEquityPoint() 记录权益快照
///   3. 回测结束后调用各项查询方法获取统计指标
class Stats {
public:
    /// 构造函数：初始化总盈亏为 0
    Stats();

    // ── 数据记录接口 ──────────────────────────────────────────

    /// 记录一笔已完成的交易及其实现盈亏
    /// @param trade 成交记录
    /// @param pnl   该笔交易的实际盈亏（元），正数为盈利，负数为亏损
    void addTrade(const Trade& trade, double pnl);

    /// 记录一个权益快照（每根 K 线结束时调用）
    /// 用于后续计算最大回撤和夏普比率
    /// @param timestamp 时间戳（毫秒）
    /// @param equity    当前账户总权益（余额 + 浮动盈亏）
    void addEquityPoint(int64_t timestamp, double equity);

    // ── 聚合统计指标 ──────────────────────────────────────────

    /// 总实现盈亏（所有交易盈亏累加，不含浮动盈亏）
    double totalPnl() const { return totalPnl_; }

    /// 总交易笔数
    int tradeCount() const { return static_cast<int>(tradePnls_.size()); }

    /// 胜率：盈利交易笔数 / 总交易笔数
    /// @return 0.0 ~ 1.0 之间的比率
    double winRate() const;

    /// 最大回撤：权益曲线中最大峰谷跌幅（百分比）
    ///
    /// 计算公式：
    ///   for each equity point:
    ///     peak = max(peak, equity)
    ///     dd = (peak - equity) / peak
    ///     max_dd = max(max_dd, dd)
    ///
    /// @return 0.0 ~ 1.0 之间的最大回撤比率
    double maxDrawdown() const;

    /// 年化夏普比率
    ///
    /// 计算公式：
    ///   年化收益率 = 周期收益率均值 × 年化周期数
    ///   年化波动率 = 周期标准差 × √年化周期数
    ///   夏普比率  = (年化收益率 - 无风险利率) / 年化波动率
    ///
    /// @param riskFreeRate 无风险利率，默认 0.02（2%）
    /// @return 年化夏普比率
    double sharpeRatio(double riskFreeRate = 0.02) const;

    /// 盈利交易的平均盈利金额（只统计 PnL > 0 的交易）
    double avgProfit() const;

    /// 亏损交易的平均亏损金额（只统计 PnL < 0 的交易，返回值为负）
    double avgLoss() const;

    // ── 原始数据访问 ──────────────────────────────────────────

    /// 所有交易的盈亏序列（按成交时间排序）
    const std::vector<double>& tradePnls() const { return tradePnls_; }

    /// 权益曲线数据（时间戳, 权益值）
    const std::vector<std::pair<int64_t, double>>& equityCurve() const { return equityCurve_; }

    /// 含成交记录的盈亏明细列表
    const std::vector<std::pair<Trade, double>>& tradesWithPnl() const { return tradesWithPnl_; }

private:
    double totalPnl_;                                       ///< 累计已实现盈亏
    std::vector<double> tradePnls_;                         ///< 各笔交易盈亏
    std::vector<std::pair<int64_t, double>> equityCurve_;   ///< 权益曲线
    std::vector<std::pair<Trade, double>> tradesWithPnl_;  ///< 成交 + 盈亏明细
};

} // namespace backtest
