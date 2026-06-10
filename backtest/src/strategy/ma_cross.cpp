// ===================================================================
// ma_cross.cpp — 双均线交叉策略实现
// ===================================================================
//
// 核心算法：SMA（简单移动平均）金叉/死叉信号检测
//
// 金叉判定（做多信号）：
//   current_fast > current_slow  且  last_fast ≤ last_slow
//   → 快线刚刚上穿慢线，趋势由弱转强
//
// 死叉判定（平多信号）：
//   current_fast < current_slow  且  last_fast ≥ last_slow
//   → 快线刚刚下穿慢线，趋势由强转弱
//
// 避免假信号：
//   使用"上一次"和"当前"的对比判断交叉，而不是简单的大小比较。
//   这样可以捕捉到交叉发生的精确时刻，避免在均线持续大于/小于时
//   重复触发信号。
//
// ===================================================================

#include "ma_cross.h"
#include <algorithm>
#include <stdexcept>

namespace backtest {

// ── 构造 ─────────────────────────────────────────────────────

MaCrossStrategy::MaCrossStrategy(int fast, int slow, double posSize)
    : fastPeriod_(fast)
    , slowPeriod_(slow)
    , positionSize_(posSize)
{
    // 参数合法性校验
    if (fast >= slow) {
        throw std::invalid_argument(
            "MaCrossStrategy: fast period must be less than slow period"
            " (fast=" + std::to_string(fast) + ", slow=" + std::to_string(slow) + ")");
    }
    if (fast < 1 || slow < 2) {
        throw std::invalid_argument(
            "MaCrossStrategy: periods must be >= 1 (fast="
            + std::to_string(fast) + ", slow=" + std::to_string(slow) + ")");
    }
}

// ── 主信号入口 ─────────────────────────────────────────────────

std::vector<Order> MaCrossStrategy::onBar(int index, const Bar& bar,
                                            const Account& /*account*/) {
    (void)index;  // 当前未使用 K 线序号

    // ── Step 1: 更新滑动窗口 ──
    prices_.push_back(bar.close);

    // ── Step 2: 检查数据是否足够 ──
    // 需要至少 max(fast, slow) 根 K 线才能开始计算均线
    int maxPeriod = std::max(fastPeriod_, slowPeriod_);
    if (static_cast<int>(prices_.size()) < maxPeriod) {
        return {};  // 数据不足，不产生信号
    }

    // ── Step 3: 计算当前均线值 ──
    double fastMa = ma(fastPeriod_);
    double slowMa = ma(slowPeriod_);

    std::vector<Order> orders;

    // ── Step 4: 信号检测 ──

    // 金叉做多：快线上穿慢线
    //   条件 1：当前快线 > 慢线（"快线在上"的格局已经形成）
    //   条件 2：上次快线 ≤ 慢线（"交叉点"发生在当前这根 K 线）
    //   条件 3：当前无持仓（不重复开仓）
    if (!hasPosition_ && fastMa > slowMa && lastFastMa_ <= lastSlowMa_) {
        Order o = buy("", bar.close, positionSize_);
        // 以当前收盘价挂限价单 → 在下根 K 线撮合时如果触及该价则成交
        o.symbol = "";  // 空字符串由 Engine 自动填充默认合约
        orders.push_back(o);
        hasPosition_ = true;
        tradeCount_++;
    }
    // 死叉平多：快线下穿慢线
    //   条件 1：当前快线 < 慢线
    //   条件 2：上次快线 ≥ 慢线（交叉发生）
    //   条件 3：当前有持仓（需要平仓）
    else if (hasPosition_ && fastMa < slowMa && lastFastMa_ >= lastSlowMa_) {
        Order o = sell("", bar.close, positionSize_);
        orders.push_back(o);
        hasPosition_ = false;
        tradeCount_++;
    }

    // ── Step 5: 更新"上次"均线值 ──
    // 必须在信号检测之后更新，确保本轮使用的是上一轮的比较值
    lastFastMa_ = fastMa;
    lastSlowMa_ = slowMa;

    return orders;
}

// ── 成交回调 ─────────────────────────────────────────────────

void MaCrossStrategy::onTrade(const Trade& /*trade*/) {
    // 当前实现无需在成交时做额外处理
    // 后续可在此添加：止损追踪、移动止盈、仓位记录等
}

// ── 重置 ─────────────────────────────────────────────────────

void MaCrossStrategy::reset() {
    prices_.clear();
    hasPosition_ = false;
    lastFastMa_  = 0.0;
    lastSlowMa_  = 0.0;
    tradeCount_  = 0;
}

// ── 名称 ─────────────────────────────────────────────────────

std::string MaCrossStrategy::name() const {
    return "MACross(fast=" + std::to_string(fastPeriod_)
         + ",slow=" + std::to_string(slowPeriod_) + ")";
}

// ── 动态参数设置 ─────────────────────────────────────────────

void MaCrossStrategy::setParam(const std::string& key, double val) {
    if (key == "fast") {
        fastPeriod_ = static_cast<int>(val);
    } else if (key == "slow") {
        slowPeriod_ = static_cast<int>(val);
    } else if (key == "position_size") {
        positionSize_ = val;
    } else {
        throw std::invalid_argument(
            "MaCrossStrategy: unknown parameter '" + key
            + "'. Supported: fast, slow, position_size");
    }
}

// ── 均线计算 ─────────────────────────────────────────────────

double MaCrossStrategy::ma(int period) const {
    // 数据不足时返回 0
    if (static_cast<int>(prices_.size()) < period) {
        return 0.0;
    }

    // 简单移动平均：从窗口末尾往前取 period 个收盘价的算术平均
    double sum = 0.0;
    for (int i = static_cast<int>(prices_.size()) - period;
         i < static_cast<int>(prices_.size()); i++) {
        sum += prices_[i];
    }
    return sum / period;
}

} // namespace backtest
