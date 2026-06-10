// ===================================================================
// account.cpp — 账户管理模块实现
// ===================================================================
//
// 实现 Account 类的所有资金管理、持仓管理、盈亏计算逻辑。
//
// 核心公式：
//   保证金   = 价格 × 手数 × 合约乘数 × 保证金率
//   手续费   = 价格 × 手数 × 合约乘数 × 手续费率
//   浮动盈亏 = Σ 各持仓 (当前价 - 开仓均价) × 手数 × 合约乘数 × 方向符号
//
// ===================================================================

#include "account.h"
#include <stdexcept>
#include <algorithm>

namespace backtest {

// ── 构造 / 析构 ────────────────────────────────────────────────

/// 默认初始资金：100 万元（符合大多数回测场景）
Account::Account()
    : balance_(1'000'000.0)
    , marginRate_(0.10)        // 10% 保证金率 = 10 倍杠杆
    , commissionRate_(0.0001)  // 万分之一手续费
{}

Account::Account(double initialBalance)
    : balance_(initialBalance)
    , marginRate_(0.10)
    , commissionRate_(0.0001)
{}

// ── 保证金 & 手续费计算 ───────────────────────────────────────

double Account::calcMargin(const std::string& /*symbol*/, double price, double volume) const {
    // 合约乘数：10 吨/手（燃料油 FU 标准规格）
    // 公式：价格(元/吨) × 手数 × 10(吨/手) × 保证金率
    // 例如：FU 3000元/吨 × 1手 × 10吨 × 10% = 3000元保证金
    return price * volume * 10.0 * marginRate_;
}

double Account::calcCommission(double price, double volume) const {
    // 期货手续费按成交金额比例收取
    // 公式：价格 × 手数 × 合约乘数 × 手续费率
    return price * volume * 10.0 * commissionRate_;
}

// ── 资金查询 ────────────────────────────────────────────────────

double Account::availableBalance() const {
    // 可用资金 = 余额 - 所有持仓保证金总和
    // 遍历所有持仓，累加多头和空头的保证金
    double total_margin = 0.0;
    for (const auto& [key, pair] : positions_) {
        total_margin += pair.first.margin   // 多头保证金
                      + pair.second.margin; // 空头保证金
    }
    return balance_ - total_margin;
}

double Account::totalEquity(const std::unordered_map<std::string, double>& currentPrices) const {
    // 总权益 = 账户余额（已实现盈亏已结算在内）+ 浮动盈亏（未实现）
    return balance_ + floatingPnl(currentPrices);
}

// ── 浮动盈亏计算 ──────────────────────────────────────────────

double Account::floatingPnl(const std::unordered_map<std::string, double>& currentPrices) const {
    double pnl = 0.0;
    for (const auto& [symbol, pair] : positions_) {
        // 查找该合约的当前市价，无市价则跳过
        auto it = currentPrices.find(symbol);
        if (it == currentPrices.end()) continue;
        double price = it->second;

        // ── 多头浮动盈亏 ──
        // (当前价 - 开仓均价) × 手数 × 10吨/手
        // 价格上涨 → 盈利为正
        if (pair.first.volume > 0) {
            pnl += (price - pair.first.avgOpenPrice) * pair.first.volume * 10.0;
        }

        // ── 空头浮动盈亏 ──
        // (开仓均价 - 当前价) × 手数 × 10吨/手
        // 价格下跌 → 盈利为正
        if (pair.second.volume > 0) {
            pnl += (pair.second.avgOpenPrice - price) * pair.second.volume * 10.0;
        }
    }
    return pnl;
}

// ── 持仓更新（开仓 / 加仓） ────────────────────────────────────

bool Account::updatePosition(const std::string& symbol, Direction direction,
                               double price, double volume) {
    // 查找或创建该合约的持仓对
    auto& pair = positions_[symbol];

    // 根据方向选择多头或空头持仓对象
    Position* target = (direction == Direction::BUY) ? &pair.first : &pair.second;

    // 设置持仓基本信息（首次开仓时设置，后续加仓保持一致）
    target->symbol    = symbol;
    target->direction = direction;

    // ── 成交量加权平均价（VWAP）合并 ──
    // 新均价 = (旧持仓市值 + 新成交市值) / 新总手数
    double total_cost = target->avgOpenPrice * target->volume + price * volume;
    target->volume += volume;
    if (target->volume > 0) {
        target->avgOpenPrice = total_cost / target->volume;
    }

    // ── 重新计算保证金占用 ──
    // 开仓/加仓后持仓量变化，保证金需要重新计算
    target->margin = calcMargin(symbol, target->avgOpenPrice, target->volume);

    // ── 扣除手续费 ──
    double commission = calcCommission(price, volume);
    balance_ -= commission;

    return true;
}

// ── 持仓查询 ──────────────────────────────────────────────────

Position* Account::getPosition(const std::string& symbol, Direction direction) {
    auto it = positions_.find(symbol);
    if (it == positions_.end()) return nullptr;

    // 多头：返回 pair.first，但仅在有量时
    if (direction == Direction::BUY && it->second.first.volume > 0)
        return &it->second.first;

    // 空头：返回 pair.second，但仅在有量时
    if (direction == Direction::SELL && it->second.second.volume > 0)
        return &it->second.second;

    return nullptr;
}

const Position* Account::getPosition(const std::string& symbol, Direction direction) const {
    // const 重载版本，逻辑完全一致
    auto it = positions_.find(symbol);
    if (it == positions_.end()) return nullptr;
    if (direction == Direction::BUY && it->second.first.volume > 0)
        return &it->second.first;
    if (direction == Direction::SELL && it->second.second.volume > 0)
        return &it->second.second;
    return nullptr;
}

// ── 成交记录管理 ──────────────────────────────────────────────

void Account::addTrade(const Trade& trade) {
    trades_.push_back(trade);
}

} // namespace backtest
