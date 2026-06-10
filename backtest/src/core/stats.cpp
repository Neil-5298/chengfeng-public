// ===================================================================
// stats.cpp — 回测统计模块实现
// ===================================================================
//
// 实现各种绩效指标的计算。
// 注重数值稳定性：divide-by-zero 保护，浮点精度阈值处理。
//
// ===================================================================

#include "stats.h"
#include <numeric>
#include <cmath>

namespace backtest {

// ── 构造函数 ──────────────────────────────────────────────────

Stats::Stats() : totalPnl_(0.0) {}

// ── 数据记录 ──────────────────────────────────────────────────

void Stats::addTrade(const Trade& trade, double pnl) {
    totalPnl_ += pnl;                       // 累加实现盈亏
    tradePnls_.push_back(pnl);              // 记录每笔盈亏
    tradesWithPnl_.emplace_back(trade, pnl); // 记录交易明细
}

void Stats::addEquityPoint(int64_t timestamp, double equity) {
    equityCurve_.emplace_back(timestamp, equity);
}

// ── 胜率 ──────────────────────────────────────────────────────

double Stats::winRate() const {
    if (tradePnls_.empty()) return 0.0;

    int wins = 0;
    for (double pnl : tradePnls_) {
        if (pnl > 0) wins++;  // 盈利>0 计为胜，平推(=0)不计胜
    }
    return static_cast<double>(wins) / tradePnls_.size();
}

// ── 最大回撤 ──────────────────────────────────────────────────

double Stats::maxDrawdown() const {
    if (equityCurve_.empty()) return 0.0;

    double peak   = equityCurve_[0].second;  // 初始权益峰值
    double max_dd = 0.0;

    for (const auto& [ts, equity] : equityCurve_) {
        // 更新峰值：如果当前权益超过历史最高
        if (equity > peak) {
            peak = equity;
        }
        // 计算当前回撤：(峰值 - 当前权益) / 峰值
        double dd = (peak - equity) / peak;
        if (dd > max_dd) {
            max_dd = dd;
        }
    }

    return max_dd;
}

// ── 夏普比率 ──────────────────────────────────────────────────

double Stats::sharpeRatio(double riskFreeRate) const {
    // 至少需要 2 个权益点才能计算收益率
    if (equityCurve_.size() < 2) return 0.0;

    // ── 计算各周期的收益率 ──
    // 收益率 = (当期权益 - 上期权益) / 上期权益
    std::vector<double> returns;
    returns.reserve(equityCurve_.size() - 1);

    for (size_t i = 1; i < equityCurve_.size(); i++) {
        double prev = equityCurve_[i - 1].second;
        double curr = equityCurve_[i].second;
        if (prev > 0) {
            returns.push_back((curr - prev) / prev);
        }
    }

    if (returns.empty()) return 0.0;

    // ── 收益率均值 ──
    double mean = std::accumulate(returns.begin(), returns.end(), 0.0) / returns.size();

    // ── 收益率标准差 ──
    double sq_sum = 0.0;
    for (double r : returns) {
        sq_sum += (r - mean) * (r - mean);
    }
    double stddev = std::sqrt(sq_sum / returns.size());

    // 波动率接近零时无法计算夏普（无波动策略，或数据不足）
    if (stddev < 1e-12) return 0.0;

    // ── 年化处理 ──
    //
    // 周期数取决于 K 线频率：
    //   日线：252 个交易日/年
    //   1分钟线：240 根/天 × 240 天/年 ≈ 57600 根/年
    //
    // 当前默认使用 1 分钟线参数，后续可做成可配置项
    //
    // 年化公式：
    //   年化收益率 = 均值收益率 × 年周期数
    //   年化标准差 = 周期标准差 × √年周期数
    double periods_per_year = 57600.0;  // 240 bars/day × 240 days/year
    double annualized_return = mean * periods_per_year;
    double annualized_std    = stddev * std::sqrt(periods_per_year);

    // 夏普比率 = (年化收益率 - 无风险利率) / 年化波动率
    return (annualized_return - riskFreeRate) / annualized_std;
}

// ── 平均盈利 / 平均亏损 ──────────────────────────────────────

double Stats::avgProfit() const {
    double sum   = 0.0;
    int    count = 0;
    for (double pnl : tradePnls_) {
        if (pnl > 0) {   // 只统计盈利的交易
            sum += pnl;
            count++;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

double Stats::avgLoss() const {
    double sum   = 0.0;
    int    count = 0;
    for (double pnl : tradePnls_) {
        if (pnl < 0) {   // 只统计亏损的交易
            sum += pnl;
            count++;
        }
    }
    return count > 0 ? sum / count : 0.0;
}

} // namespace backtest
