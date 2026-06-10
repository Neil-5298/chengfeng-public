// ===================================================================
// engine.cpp — 回测引擎实现
// ===================================================================
//
// 回测引擎的事件循环实现。每根 K 线的处理流程：
//
//   step 1: 撮合 pending_orders（遍历所有待成交订单）
//     → 成交的：更新仓位（平仓先于开仓）→ 记录 Trade → 计算实现盈亏
//     → 未成交的：保留到下一周期
//
//   step 2: 调用策略 onBar(index, bar, account)
//     → 策略根据当前行情生成新订单
//     → 新订单加入 pending_orders（在下根 K 线撮合）
//
//   step 3: 记录权益快照
//     → 用于后续计算最大回撤和夏普比率
//
// 平仓逻辑（反方向对冲）：
//   买入操作：先检查空头持仓 → 优先平空（实现盈亏）→ 多余手数开多头
//   卖出操作：先检查多头持仓 → 优先平多（实现盈亏）→ 多余手数开空头
//
// ===================================================================

#include "engine.h"
#include <algorithm>

namespace backtest {

// ── 构造 / 析构 ────────────────────────────────────────────────

Engine::Engine() : strategy_(nullptr) {}

Engine::~Engine() = default;

// ── 配置接口 ────────────────────────────────────────────────────

void Engine::setInitialBalance(double balance) {
    account_ = Account(balance);  // 重新构造，清空所有持仓和成交记录
}

void Engine::setData(std::vector<Bar> bars) {
    bars_ = std::move(bars);  // 移动语义，避免大量 K 线数据拷贝
}

void Engine::setStrategy(StrategyBase* strategy) {
    strategy_ = strategy;
}

// ── 订单提交 ────────────────────────────────────────────────────

void Engine::onOrder(Order order) {
    order.id     = nextOrderId_++;    // 分配全局唯一 ID
    order.status = OrderStatus::PENDING; // 新订单状态为"待成交"
    order.symbol = symbol_;             // 填充合约代码
    pendingOrders_.push_back(order);
}

// ── 主循环 ──────────────────────────────────────────────────────

void Engine::run() {
    if (!strategy_) return;  // 没有策略则跳过（空跑）

    // 逐根 K 线处理
    for (size_t i = 0; i < bars_.size(); i++) {
        processBar(static_cast<int>(i), bars_[i]);
    }
}

// ── 单根 K 线处理 ──────────────────────────────────────────────

void Engine::processBar(int index, const Bar& bar) {
    currentBarTime_ = bar.datetime;

    // =========================================================
    // Step 1: 撮合所有待成交订单
    // =========================================================

    // remaining_orders 保存未成交的订单，留给下一根 K 线
    std::vector<Order> remaining_orders;

    for (auto& order : pendingOrders_) {
        // 送入撮合引擎，获取成交记录
        auto trades = matcher_.match(order, bar);

        for (auto& trade : trades) {
            order.status = OrderStatus::FILLED;  // 标记订单已成交

            // ── 平仓逻辑（先平后开）────────────────────
            //
            // 买入成交时先检查空头持仓 → 平空
            // 卖出成交时先检查多头持仓 → 平多
            // 如果平仓后还有剩余手数 → 开新仓

            Direction opposite_dir = (trade.direction == Direction::BUY)
                                         ? Direction::SELL
                                         : Direction::BUY;

            Position* opposite_pos = account_.getPosition(symbol_, opposite_dir);
            double    realized_pnl = 0.0;

            if (opposite_pos && opposite_pos->volume > 0) {
                // ── 存在反向持仓 → 优先平仓 ──
                double close_vol = std::min(trade.volume, opposite_pos->volume);

                if (trade.direction == Direction::BUY) {
                    // 买入平空：实现盈亏 = (开空均价 - 买入价) × 平仓量 × 合约乘数
                    realized_pnl = (opposite_pos->avgOpenPrice - trade.price)
                                   * close_vol * 10.0;
                } else {
                    // 卖出平多：实现盈亏 = (卖出价 - 开多均价) × 平仓量 × 合约乘数
                    realized_pnl = (trade.price - opposite_pos->avgOpenPrice)
                                   * close_vol * 10.0;
                }

                // ── 减少反向持仓量 ──
                double remaining_vol = opposite_pos->volume - close_vol;
                if (remaining_vol <= 1e-10) {
                    // 完全平仓：清空持仓量，释放保证金
                    opposite_pos->volume = 0;
                    opposite_pos->margin = 0;
                } else {
                    // 部分平仓：按剩余量重新计算保证金
                    opposite_pos->volume = remaining_vol;
                    opposite_pos->margin = account_.calcMargin(
                        symbol_, opposite_pos->avgOpenPrice, remaining_vol);
                }

                // ── 结算实现盈亏 ──
                account_.adjustBalance(realized_pnl);

                // ── 多余手数开新仓 ──
                double excess_vol = trade.volume - close_vol;
                if (excess_vol > 1e-10) {
                    account_.updatePosition(symbol_, trade.direction,
                                             trade.price, excess_vol);
                }
            } else {
                // ── 无反向持仓 → 纯开仓 ──
                account_.updatePosition(symbol_, trade.direction,
                                         trade.price, trade.volume);
            }

            // ── 记录成交 ──
            account_.addTrade(trade);
            stats_.addTrade(trade, realized_pnl);

            // ── 通知策略（成交回调） ──
            if (tradeCallback_) {
                tradeCallback_(trade);
            }
        }

        // 未成交的订单保留到下一周期
        if (order.status == OrderStatus::PENDING) {
            remaining_orders.push_back(order);
        }
    }
    pendingOrders_ = std::move(remaining_orders);

    // =========================================================
    // Step 2: 调用策略，获取新订单
    // =========================================================
    //
    // 注意：策略返回的新订单在下一根 K 线才会被撮合（T+1 模式）。
    // 即当前 K 线的信号产生的订单，在下根 K 线开盘时才生效。
    auto new_orders = strategy_->onBar(index, bar, account_);
    for (auto& order : new_orders) {
        onOrder(order);
    }

    // =========================================================
    // Step 3: 记录权益快照
    // =========================================================
    //
    // 用当前收盘价作为市价计算总权益（余额 + 浮动盈亏）
    std::unordered_map<std::string, double> prices;
    for (const auto& [key, pair] : account_.positions()) {
        prices[key] = bar.close;
    }
    stats_.addEquityPoint(bar.datetime, account_.totalEquity(prices));
}

} // namespace backtest
