#pragma once
// ===================================================================
// ma_cross.h — 双均线交叉策略
// ===================================================================
//
// 经典趋势跟踪策略：快线上穿慢线（金叉）做多，快线下穿慢线（死叉）平多。
//
// 策略逻辑：
//   信号         条件                               动作
//   ────────    ────────────────────────────────   ──────
//   金叉 (做多)  快线 MA > 慢线 MA 且 上次快线 ≤ 上次慢线    买入开多
//   死叉 (平多)  快线 MA < 慢线 MA 且 上次快线 ≥ 上次慢线    卖出平多
//   无信号       其他情况                           不操作
//
// 重要设计决策：
//   - 仅在无持仓时开仓（不允许重复开仓），后续可扩展为加仓模式
//   - 均线使用简单移动平均（SMA），不是 EMA
//   - 信号确认使用收盘价（不是盘中突破）
//   - 单方向交易（只做多不做空），简化风险控制
//
// 对标 Python 实现：
//   python/strategies/ma_cross.py
//
// ===================================================================

#include "strategy_base.h"
#include <vector>

namespace backtest {

/// 双均线交叉策略（C++ 实现）
///
/// 参数：
///   fast       — 快线周期（默认 5 根 K 线）
///   slow       — 慢线周期（默认 20 根 K 线）
///   posSize    — 每次开仓手数（默认 1.0 手）
///
/// 使用示例：
/// @code
///   MaCrossStrategy strategy(5, 20, 1.0);
///   // 运行时可通过 setParam("fast", 10) 动态调参
/// @endcode
class MaCrossStrategy : public StrategyBase {
public:
    /// 构造函数
    /// @param fast    快线均线周期，必须 < slow
    /// @param slow    慢线均线周期，必须 > fast
    /// @param posSize 每次开仓委托手数
    /// @throws std::invalid_argument 如果 fast >= slow 或 period < 1
    MaCrossStrategy(int fast = 5, int slow = 20, double posSize = 1.0);

    // ── StrategyBase 接口实现 ─────────────────────────────────

    /// 每根 K 线触发
    ///
    /// 核心逻辑：
    ///   1. 收集收盘价到滑动窗口
    ///   2. 数据量不足 max(fast, slow) 时不产生信号
    ///   3. 计算当前快/慢均线值
    ///   4. 检测金叉/死叉并生成订单
    ///   5. 更新上次均线值（供下次比较用）
    std::vector<Order> onBar(int index, const Bar& bar,
                               const Account& account) override;

    /// 成交回调（当前无特殊处理）
    void onTrade(const Trade& trade) override;

    /// 重置策略：清空滑动窗口和所有状态
    void reset() override;

    /// 策略名称（包含当前参数）
    std::string name() const override;

    // ── 运行时参数设置 ───────────────────────────────────────

    /// 动态修改策略参数（通过 JSON 消息远程设置）
    ///
    /// 支持的 key：
    ///   "fast"          → 快线周期
    ///   "slow"          → 慢线周期
    ///   "position_size" → 每次开仓手数
    ///
    /// @throws std::invalid_argument 如果 key 不合法
    void setParam(const std::string& key, double val);

private:
    // ── 策略参数 ──────────────────────────────────────────────

    int    fastPeriod_;    ///< 快线均线周期
    int    slowPeriod_;    ///< 慢线均线周期
    double positionSize_;  ///< 每次开仓手数

    // ── 运行时状态 ────────────────────────────────────────────

    std::vector<double> prices_;     ///< 收盘价滑动窗口（逐根追加）
    bool   hasPosition_  = false;    ///< 当前是否持有多头仓位
    double lastFastMa_   = 0.0;      ///< 上一根 K 线的快线值（用于交叉判断）
    double lastSlowMa_   = 0.0;      ///< 上一根 K 线的慢线值（用于交叉判断）
    int    tradeCount_   = 0;        ///< 累计交易次数（开+平各算一次）

    // ── 内部工具 ──────────────────────────────────────────────

    /// 计算最近 period 根 K 线收盘价的简单移动平均
    /// @param period 计算周期数
    /// @return 均线值，数据不足时返回 0.0
    double ma(int period) const;
};

} // namespace backtest
