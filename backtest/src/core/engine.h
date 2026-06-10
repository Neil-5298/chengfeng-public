#pragma once
// ===================================================================
// engine.h — 回测引擎（事件循环核心）
// ===================================================================
//
// 回测系统的总调度器，负责：
//   1. 加载行情数据
//   2. 按 K 线顺序遍历（事件循环）
//   3. 每根 K 线：撮合待成交订单 → 调用策略 → 收集新订单 → 记录权益
//   4. 协调 Account（资金）/ Matcher（撮合）/ Stats（统计）
//
// 执行流程（单根 K 线）：
//   ┌──────────────────────────────────────────┐
//   │ 1. 撮合 match：遍历 pending_orders       │
//   │    → 成交的订单：更新 Account/Stats       │
//   │    → 未成交的：保留到下一个周期           │
//   ├──────────────────────────────────────────┤
//   │ 2. 策略信号 onBar(strategy)             │
//   │    → 返回新订单列表                      │
//   │    → 新订单加入 pending_orders            │
//   ├──────────────────────────────────────────┤
//   │ 3. 权益快照 stats.addEquityPoint()     │
//   └──────────────────────────────────────────┘
//
// ===================================================================

#include "types.h"
#include "account.h"
#include "matcher.h"
#include "stats.h"
#include "strategy_base.h"
#include <vector>
#include <memory>
#include <string>
#include <functional>

namespace backtest {

/// 成交回调类型
/// 每当订单撮合成交时触发，用于通知策略模块更新状态
using TradeCallback = std::function<void(const Trade&)>;

/// 回测引擎
///
/// 回测系统的顶层组件，串联数据加载、订单撮合、资金管理和统计输出。
///
/// 使用示例：
/// @code
///   Engine engine;
///   engine.setInitialBalance(1000000);
///   engine.setSymbol("FU2605");
///   engine.setData(load_bars_from_db());
///   engine.setStrategy(new MaCrossStrategy(5, 20));
///   engine.run();
///   auto* stats = engine.getStats();
///   std::cout << stats->totalPnl() << std::endl;
/// @endcode
class Engine {
public:
    Engine();
    ~Engine();

    // ── 配置接口 ──────────────────────────────────────────────

    /// 设置初始资金（会重新创建 Account 对象）
    void setInitialBalance(double balance);

    /// 加载行情数据（移动语义，避免拷贝）
    void setData(std::vector<Bar> bars);

    /// 设置策略对象（引擎不拥有所有权，调用方负责生命周期）
    void setStrategy(StrategyBase* strategy);

    /// 设置回测合约代码（用于订单填充和匹配查找）
    void setSymbol(const std::string& symbol) { symbol_ = symbol; }

    // ── 执行接口 ──────────────────────────────────────────────

    /// 运行回测：遍历所有 K 线，逐根处理
    /// 必须在 setData() 和 setStrategy() 之后调用
    void run();

    // ── 结果访问 ──────────────────────────────────────────────

    Account*       getAccount()       { return &account_; }
    Stats*         getStats()         { return &stats_; }
    const Account* getAccount() const { return &account_; }
    const Stats*   getStats()   const { return &stats_; }

    // ── 回调注册 ──────────────────────────────────────────────

    /// 设置成交回调（可选），每次订单成交时调用
    void setTradeCallback(TradeCallback cb) { tradeCallback_ = std::move(cb); }

    // ── 订单管理 ──────────────────────────────────────────────

    /// 策略向引擎提交订单
    /// 引擎自动分配全局唯一订单 ID，设置合约代码，加入待撮合队列
    void onOrder(Order order);

    /// 当前处理的 K 线时间戳（策略可通过引擎查询）
    int64_t currentBarTime() const { return currentBarTime_; }

    /// 当前回测合约代码
    const std::string& symbol() const { return symbol_; }

private:
    // ── 回测参数 ──────────────────────────────────────────────

    std::string symbol_ = "default";   ///< 当前回测合约代码
    std::vector<Bar> bars_;            ///< 行情数据序列

    // ── 组件实例 ──────────────────────────────────────────────

    StrategyBase* strategy_ = nullptr; ///< 策略对象（外部管理生命周期）
    Account account_;                  ///< 账户管理
    Matcher matcher_;                  ///< 撮合引擎
    Stats   stats_;                    ///< 统计收集器
    TradeCallback tradeCallback_;     ///< 成交回调

    // ── 运行时状态 ────────────────────────────────────────────

    int64_t nextOrderId_    = 1;     ///< 订单 ID 自增计数器
    int64_t currentBarTime_ = 0;     ///< 当前 K 线时间戳

    /// 待成交订单队列
    /// 每根 K 线处理时：先撮合队列中所有订单 → 加入策略新订单 → 未成交的留到下一周期
    std::vector<Order> pendingOrders_;

    // ── 内部方法 ──────────────────────────────────────────────

    /// 处理单根 K 线：撮合 + 策略信号 + 权益记录
    /// @param index K 线序号（从 0 开始）
    /// @param bar   K 线数据
    void processBar(int index, const Bar& bar);
};

} // namespace backtest
