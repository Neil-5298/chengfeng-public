#pragma once
// ===================================================================
// strategy_base.h — 策略基类（抽象接口）
// ===================================================================
//
// 定义回测策略的标准接口。所有交易策略必须继承此类并实现 onBar()。
//
// 策略与引擎的交互协议：
//   1. 引擎每根 K 线调用 onBar() → 策略返回订单列表
//   2. 引擎撮合成交后调用 onTrade() → 策略更新内部状态
//   3. 引擎重新运行时调用 reset() → 策略恢复初始状态
//
// 便捷方法（buy / sell / closePosition）：
//   这些是辅助工厂方法，简化策略代码中的订单创建。
//
// Python 绑定：
//   通过 PyStrategyBase（trampoline 类）支持 Python 子类化，
//   见 src/binding/py_binding.cpp。
//
// ===================================================================

#include "types.h"
#include "account.h"
#include <vector>
#include <string>

namespace backtest {

/// 策略基类（抽象类）
///
/// 子类必须实现 onBar() 方法，在该方法中根据当前行情和账户状态
/// 生成交易信号（返回订单列表）。
///
/// @note 策略对象不管理资金和持仓 — 这些由 Account 和 Engine 统一处理。
///       onBar() 收到的 Account 参数是 const 引用，策略只能读取不能修改。
class StrategyBase {
public:
    StrategyBase()          = default;
    virtual ~StrategyBase() = default;

    // ── 核心回调（子类必须 / 可选实现）───────────────────────

    /// 每根 K 线触发的主信号入口
    ///
    /// 策略在此分析当前行情和账户状态，决定是否下单。
    /// 返回的订单列表加入引擎的待撮合队列，在下一根 K 线进行撮合。
    ///
    /// @param index   K 线序号（从 0 开始计数），可用于判断是否满足最小数据需求
    /// @param bar     当前 K 线的 OHLCV 数据
    /// @param account 当前账户状态（只读），可查询余额和持仓
    /// @return        本周期需要提交的订单列表（可以为空）
    virtual std::vector<Order> onBar(int index, const Bar& bar,
                                       const Account& account) = 0;

    /// 成交回调（可选覆盖）
    ///
    /// 当策略的订单被撮合成交时触发。
    /// 可用于更新策略内部状态（如记录持仓变动、计算止损/止盈目标价）。
    ///
    /// @param trade 成交记录
    virtual void onTrade(const Trade& /*trade*/) {}

    /// 重置策略状态（可选覆盖）
    ///
    /// 回测引擎重新运行时调用，清空所有内部状态（滑动窗口、指标缓存等）。
    virtual void reset() {}

    // ── 便捷方法：订单构建工厂 ─────────────────────────────

    /// 创建买单（限价单）
    /// @param symbol 合约代码
    /// @param price  委托价格
    /// @param volume 委托手数
    Order buy(const std::string& symbol, double price, double volume) {
        Order o;
        o.symbol    = symbol;
        o.direction = Direction::BUY;
        o.type      = OrderType::LIMIT;
        o.price     = price;
        o.volume    = volume;
        return o;
    }

    /// 创建卖单（限价单）
    /// @param symbol 合约代码
    /// @param price  委托价格
    /// @param volume 委托手数
    Order sell(const std::string& symbol, double price, double volume) {
        Order o;
        o.symbol    = symbol;
        o.direction = Direction::SELL;
        o.type      = OrderType::LIMIT;
        o.price     = price;
        o.volume    = volume;
        return o;
    }

    /// 创建平仓单（市价单）
    ///
    /// 用于快速平掉现有持仓，不考虑价格滑点。
    /// direction=BUSY 表示平掉空头持仓，direction=SELL 表示平掉多头持仓。
    ///
    /// @param symbol    合约代码
    /// @param direction 平仓方向（与持仓方向相反）
    /// @param volume    平仓手数
    Order closePosition(const std::string& symbol, Direction direction, double volume) {
        Order o;
        o.symbol    = symbol;
        o.direction = direction;
        o.type      = OrderType::MARKET;
        o.price     = 0.0;    // 市价单忽略价格字段
        o.volume    = volume;
        return o;
    }

    // ── 元信息 ──────────────────────────────────────────────

    /// 策略名称（用于日志输出和回测报告）
    virtual std::string name() const { return "StrategyBase"; }
};

} // namespace backtest
