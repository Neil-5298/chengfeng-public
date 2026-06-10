// ===================================================================
// matcher.cpp — 撮合引擎实现
// ===================================================================
//
// 实现限价单和市价单的撮合逻辑。
// 核心算法参考真实交易所的连续竞价撮合模型（简化版）。
//
// 成交价策略（对交易者有利原则）：
//   买入限价：取委托价和开盘价的较小值 → 买方获得更低价格
//   卖出限价：取委托价和开盘价的较大值 → 卖方获得更高价格
//   市价单：  按开盘价成交（无有利价可优化）
//
// ===================================================================

#include "matcher.h"
#include <algorithm>

namespace backtest {

std::vector<Trade> Matcher::match(const Order& order, const Bar& bar) const {
    // ── 状态检查 ──
    // 只有 PENDING 状态的订单需要撮合
    // FILLED 和 CANCELLED 的订单不应该再被送入
    if (order.status != OrderStatus::PENDING) {
        return {};
    }

    // ── 构建成交记录模板 ──
    // 先填充订单 ID、时间、合约、方向、手数等通用字段
    // 成交价格在下方根据订单类型具体确定
    Trade trade;
    trade.orderId  = order.id;
    trade.barTime  = bar.datetime;    // 记录触发成交的 K 线时间
    trade.symbol    = order.symbol;
    trade.direction = order.direction;
    trade.volume    = order.volume;    // MVP 阶段：全额成交

    // ── 市价单 ──────────────────────────────────────────────
    // 市价单以当前 K 线开盘价立即成交
    // 不需要判断价格条件，无条件成交
    if (order.type == OrderType::MARKET) {
        trade.price = bar.open;
        return {trade};
    }

    // ── 限价单 ──────────────────────────────────────────────

    if (order.direction == Direction::BUY) {
        // ── 买入限价单 ──
        // 成交条件：当根 K 线最低价 ≤ 委托价（说明价格触及了买方价位）
        // 成交价：  min(委托价, 开盘价)，即如果开盘价更低就用开盘价买
        //
        // 例：委托 3000 买入，开盘 2995 → 成交价 2995（拿到更好价格）
        //     委托 3000 买入，开盘 3005 → 未触及最低 2998 且开盘高于委托，
        //       但 bar.low=2998 ≤ 3000 → 成交价 min(3000,3005)=3000
        if (bar.low <= order.price) {
            trade.price = std::min(order.price, bar.open);
            return {trade};
        }
    } else {
        // ── 卖出限价单 ──
        // 成交条件：当根 K 线最高价 ≥ 委托价（说明价格触及了卖方价位）
        // 成交价：  max(委托价, 开盘价)，即如果开盘价更高就用开盘价卖
        //
        // 例：委托 3100 卖出，开盘 3105 → 成交价 3105（卖到更好价格）
        //     委托 3100 卖出，开盘 3095 → bar.high=3102 ≥ 3100
        //       → 成交价 max(3100,3095)=3100
        if (bar.high >= order.price) {
            trade.price = std::max(order.price, bar.open);
            return {trade};
        }
    }

    // ── 未成交 ──
    // 限价单在当前 K 线未触及委托价，返回空列表
    // 该订单将继续留在 pendingOrders_ 中，等待后续 K 线撮合
    return {};
}

} // namespace backtest
