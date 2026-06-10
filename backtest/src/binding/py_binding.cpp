// ===================================================================
// py_binding.cpp — Python 绑定（pybind11）
// ===================================================================
//
// 将 C++ 回测引擎的核心类型和类导出为 Python 模块 backtest.so。
// 支持：
//   1. 在 Python 中直接使用 C++ 引擎运行回测
//   2. 在 Python 中继承 StrategyBase 实现自定义策略
//   3. 在 Python 中访问所有回测统计指标
//
// 编译产物：
//   build/backtest.so → 可在 Python 中 import backtest 直接使用
//
// 使用示例（Python）：
// @code
//   import backtest as bt
//
//   engine = bt.Engine()
//   engine.set_initial_balance(1000000)
//   engine.set_symbol("FU2605")
//   engine.set_data(bars)  # list of bt.Bar
//
//   class MyStrategy(bt.StrategyBase):
//       def on_bar(self, index, bar, account):
//           return [self.buy("", bar.close, 1.0)]
//
//   strat = MyStrategy()
//   engine.set_strategy(strat)
//   engine.run()
//
//   stats = engine.get_stats()
//   print(f"PnL: {stats.total_pnl()}")
// @endcode
//
// pybind11 版本：3.0.4（从 venv 安装）
//
// ===================================================================

#include <pybind11/pybind11.h>
#include <pybind11/stl.h>         // 自动转换 std::vector, std::map 等
#include <pybind11/functional.h>  // 自动转换 std::function

#include "types.h"
#include "account.h"
#include "matcher.h"
#include "stats.h"
#include "engine.h"
#include "strategy_base.h"

namespace py = pybind11;
using namespace backtest;

// ── Trampoline 类：PyStrategyBase ────────────────────────────
//
// pybind11 的 "trampoline" 模式允许 Python 代码继承 C++ 抽象类。
//
// 工作原理：
//   - 当 Python 端调用 on_bar() 时，pybind11 先查找 Python 子类是否覆盖了该方法
//   - 如果覆盖了 → 通过 PYBIND11_OVERRIDE 调用 Python 实现
//   - 如果没覆盖 → 调用 C++ 基类默认实现（或报 pure virtual 错误）
//
// PYBIND11_OVERRIDE_PURE：用于纯虚函数，Python 必须实现
// PYBIND11_OVERRIDE：     用于普通虚函数，Python 可选覆盖

class PyStrategyBase : public StrategyBase {
public:
    // 继承基类的构造函数
    using StrategyBase::StrategyBase;

    /// onBar — 纯虚函数，Python 子类必须实现（Python 方法名保持 on_bar）
    std::vector<Order> onBar(int index, const Bar& bar,
                              const Account& account) override {
        PYBIND11_OVERRIDE_PURE_NAME(
            std::vector<Order>,  // 返回类型
            StrategyBase,        // 父类
            "on_bar",            // Python 方法名（保持 snake_case，PEP8）
            onBar,               // C++ 函数名
            index, bar, account  // 参数列表
        );
    }

    /// onTrade — 可选覆盖的成交回调（Python 方法名保持 on_trade）
    void onTrade(const Trade& trade) override {
        PYBIND11_OVERRIDE_NAME(
            void,
            StrategyBase,
            "on_trade",          // Python 方法名（保持 snake_case）
            onTrade,             // C++ 函数名
            trade
        );
    }

    /// name — 可选覆盖的策略名称
    std::string name() const override {
        PYBIND11_OVERRIDE(
            std::string,
            StrategyBase,
            name,
        );
    }
};

// ═══════════════════════════════════════════════════════════════
//  Python 模块定义
// ═══════════════════════════════════════════════════════════════

PYBIND11_MODULE(backtest, m) {
    m.doc() = R"pbdoc(
        乘风回测引擎 (Chengfeng Backtesting Engine)

        高性能 C++ 回测引擎的 Python 绑定。
        支持自定义策略、多品种回测、绩效统计分析。

        Modules:
            core    — Bar, Order, Trade, Position 等数据结构
            account — 账户管理（资金、保证金、持仓）
            stats   — 绩效统计（盈亏、胜率、回撤、夏普）
            engine  — 回测引擎（事件循环、撮合、调度）
    )pbdoc";

    // =========================================================
    //  枚举类型
    // =========================================================

    py::enum_<Direction>(m, "Direction", "交易方向")
        .value("BUY",  Direction::BUY,  "买入（做多开仓 / 空头平仓）")
        .value("SELL", Direction::SELL, "卖出（做空开仓 / 多头平仓）")
        .export_values();  // 导出到模块顶层，可用 bt.BUY 直接访问

    py::enum_<OrderType>(m, "OrderType", "订单类型")
        .value("LIMIT",  OrderType::LIMIT,  "限价单 — 指定成交价格")
        .value("MARKET", OrderType::MARKET, "市价单 — 立即以市价成交")
        .export_values();

    py::enum_<OrderStatus>(m, "OrderStatus", "订单状态")
        .value("PENDING",   OrderStatus::PENDING,   "待成交")
        .value("FILLED",    OrderStatus::FILLED,    "已成交")
        .value("CANCELLED", OrderStatus::CANCELLED, "已撤销（预留）")
        .export_values();

    // =========================================================
    //  数据结构
    // =========================================================

    py::class_<Bar>(m, "Bar", "K线数据（OHLCV）")
        .def(py::init<>())  // 默认构造函数
        .def_readwrite("datetime", &Bar::datetime, "时间戳（毫秒，UTC+8 北京时间）")
        .def_readwrite("open",     &Bar::open,     "开盘价")
        .def_readwrite("high",     &Bar::high,     "最高价")
        .def_readwrite("low",      &Bar::low,      "最低价")
        .def_readwrite("close",    &Bar::close,    "收盘价")
        .def_readwrite("volume",   &Bar::volume,   "成交量（手）")
        .def("__repr__", [](const Bar& b) {
            // Python print() 时的友好显示
            return "<Bar dt=" + std::to_string(b.datetime)
                 + " O=" + std::to_string(b.open)
                 + " H=" + std::to_string(b.high)
                 + " L=" + std::to_string(b.low)
                 + " C=" + std::to_string(b.close)
                 + " V=" + std::to_string(b.volume) + ">";
        });

    py::class_<Order>(m, "Order", "交易订单")
        .def(py::init<>())
        .def_readwrite("id",        &Order::id,        "订单唯一ID")
        .def_readwrite("symbol",    &Order::symbol,    "合约代码")
        .def_readwrite("direction", &Order::direction, "买卖方向")
        .def_readwrite("type",      &Order::type,      "订单类型（限价/市价）")
        .def_readwrite("price",     &Order::price,     "委托价格")
        .def_readwrite("volume",    &Order::volume,    "委托手数")
        .def_readwrite("status",    &Order::status,    "订单状态")
        .def("__repr__", [](const Order& o) {
            return "<Order id=" + std::to_string(o.id)
                 + " sym=" + o.symbol
                 + " dir=" + (o.direction == Direction::BUY ? "BUY" : "SELL")
                 + " price=" + std::to_string(o.price)
                 + " vol=" + std::to_string(o.volume) + ">";
        });

    py::class_<Trade>(m, "Trade", "成交记录")
        .def(py::init<>())
        .def_readwrite("order_id",  &Trade::orderId,  "来源订单ID")
        .def_readwrite("bar_time",  &Trade::barTime,  "成交K线时间戳")
        .def_readwrite("symbol",    &Trade::symbol,    "合约代码")
        .def_readwrite("direction", &Trade::direction, "成交方向")
        .def_readwrite("price",     &Trade::price,     "成交价格")
        .def_readwrite("volume",    &Trade::volume,    "成交手数")
        .def("__repr__", [](const Trade& t) {
            return "<Trade oid=" + std::to_string(t.orderId)
                 + " price=" + std::to_string(t.price)
                 + " vol=" + std::to_string(t.volume)
                 + " dir=" + (t.direction == Direction::BUY ? "BUY" : "SELL") + ">";
        });

    py::class_<Position>(m, "Position", "持仓信息")
        .def(py::init<>())
        .def_readwrite("symbol",         &Position::symbol,         "合约代码")
        .def_readwrite("direction",      &Position::direction,      "持仓方向")
        .def_readwrite("volume",         &Position::volume,         "持仓手数")
        .def_readwrite("avg_open_price", &Position::avgOpenPrice, "加权平均开仓价")
        .def_readwrite("margin",         &Position::margin,         "占用保证金")
        .def("__repr__", [](const Position& p) {
            return "<Position sym=" + p.symbol
                 + " dir=" + (p.direction == Direction::BUY ? "BUY" : "SELL")
                 + " vol=" + std::to_string(p.volume)
                 + " avg=" + std::to_string(p.avgOpenPrice) + ">";
        });

    // =========================================================
    //  Account — 账户管理
    // =========================================================

    py::class_<Account>(m, "Account", "账户管理（资金、保证金、持仓）")
        .def(py::init<>(), "创建账户，默认初始资金 100 万元")
        .def(py::init<double>(),
             py::arg("initial_balance"),
             "创建账户并指定初始资金（元）")
        .def("set_margin_rate",      &Account::setMarginRate,
             py::arg("rate"), "设置保证金率（0.0~1.0），默认 0.10")
        .def("set_commission_rate",  &Account::setCommissionRate,
             py::arg("rate"), "设置手续费率，默认 0.0001（万分之一）")
        .def("balance",          &Account::balance,
             "当前账户余额（元）")
        .def("available_balance",&Account::availableBalance,
             "可用资金 = 余额 - 保证金占用")
        .def("total_equity",     &Account::totalEquity,
             py::arg("current_prices"), "总权益 = 余额 + 浮动盈亏")
        .def("calc_margin",      &Account::calcMargin,
             py::arg("symbol"), py::arg("price"), py::arg("volume"),
             "计算开仓所需保证金")
        .def("calc_commission",  &Account::calcCommission,
             py::arg("price"), py::arg("volume"),
             "计算交易手续费")
        .def("update_position",  &Account::updatePosition,
             py::arg("symbol"), py::arg("direction"), py::arg("price"), py::arg("volume"),
             "更新持仓（开仓/加仓），自动扣手续费")
        .def("get_position", [](Account& self, const std::string& sym, Direction dir) -> py::object {
            // 返回 Position 或 None（方便 Python 端判断是否有持仓）
            auto* pos = self.getPosition(sym, dir);
            if (pos) {
                return py::cast(*pos);
            }
            return py::none();
        }, py::arg("symbol"), py::arg("direction"), "查询指定持仓，无持仓返回 None")
        .def("trades",          &Account::trades,
             "获取全部历史成交记录")
        .def("floating_pnl",    &Account::floatingPnl,
             py::arg("current_prices"), "计算浮动盈亏（未实现盈亏）");

    // =========================================================
    //  Stats — 绩效统计
    // =========================================================

    py::class_<Stats>(m, "Stats", "回测绩效统计")
        .def(py::init<>())
        .def("total_pnl",    &Stats::totalPnl,    "总已实现盈亏（元）")
        .def("trade_count",  &Stats::tradeCount,  "总交易笔数")
        .def("win_rate",     &Stats::winRate,     "胜率（0.0~1.0）")
        .def("max_drawdown", &Stats::maxDrawdown, "最大回撤比率（0.0~1.0）")
        .def("sharpe_ratio", &Stats::sharpeRatio,
             py::arg("risk_free_rate") = 0.02,
             "年化夏普比率（默认无风险利率 2%）")
        .def("avg_profit",   &Stats::avgProfit,   "盈利交易平均盈利（元）")
        .def("avg_loss",     &Stats::avgLoss,     "亏损交易平均亏损（元，负数）")
        .def("trade_pnls",   &Stats::tradePnls,   "所有交易的盈亏列表")
        .def("equity_curve", &Stats::equityCurve, "权益曲线 [(timestamp, equity), ...]")
        .def("trades_with_pnl", &Stats::tradesWithPnl, "含盈亏的成交明细");

    // =========================================================
    //  StrategyBase — 策略基类（支持 Python 子类化）
    // =========================================================
    //
    // 注意：绑定到 PyStrategyBase（trampoline），使 Python 可以继承此类。
    // 在 C++ 内部使用 StrategyBase* 指向 PyStrategyBase 实例时，
    // 虚函数调用会正确路由到 Python 子类的实现。

    py::class_<StrategyBase, PyStrategyBase>(m, "StrategyBase",
        "策略基类 — 继承此类实现自定义策略")
        .def(py::init<>())
        .def("on_bar",   &StrategyBase::onBar,
             py::arg("index"), py::arg("bar"), py::arg("account"),
             "每根 K 线触发的信号入口，必须返回订单列表")
        .def("on_trade", &StrategyBase::onTrade,
             py::arg("trade"),
             "成交回调（可选覆盖）")
        .def("name",     &StrategyBase::name,
             "策略名称（用于报告输出）")
        .def("buy",      &StrategyBase::buy,
             py::arg("symbol"), py::arg("price"), py::arg("volume"),
             "创建买单（限价单）")
        .def("sell",     &StrategyBase::sell,
             py::arg("symbol"), py::arg("price"), py::arg("volume"),
             "创建卖单（限价单）")
        .def("close_position", &StrategyBase::closePosition,
             py::arg("symbol"), py::arg("direction"), py::arg("volume"),
             "创建平仓单（市价单）");

    // =========================================================
    //  Engine — 回测引擎
    // =========================================================

    py::class_<Engine>(m, "Engine", "回测引擎 — 核心调度器")
        .def(py::init<>())
        .def("set_initial_balance", &Engine::setInitialBalance,
             py::arg("balance"), "设置初始资金（元）")
        .def("set_data", &Engine::setData,
             py::arg("bars"), "加载 K 线数据（list of Bar）")
        .def("set_symbol", &Engine::setSymbol,
             py::arg("symbol"), "设置回测合约代码")
        .def("set_strategy", &Engine::setStrategy,
             py::arg("strategy"), "设置交易策略")
        .def("run", &Engine::run, "启动回测（阻塞直到完成）")
        .def("get_account", py::overload_cast<>(&Engine::getAccount),
             py::return_value_policy::reference,
             "获取账户对象（引用）")
        .def("get_stats", py::overload_cast<>(&Engine::getStats),
             py::return_value_policy::reference,
             "获取统计对象（引用）");
}
