#pragma once
// ===================================================================
// types.h — 回测引擎核心数据结构定义
// ===================================================================
//
// 定义回测系统中所有基础类型：K线、订单、成交、持仓、枚举等。
// 本文件是纯数据层，不包含任何业务逻辑，被所有模块共享。
//
// 设计原则：
//   1. 所有时间戳统一使用毫秒级 UTC+8（北京时间）
//   2. 结构体使用 default member initializer，零值安全
//   3. 枚举使用 enum class 防止命名空间污染
//
// ===================================================================

#include <cstdint>
#include <string>
#include <vector>

namespace backtest {

// ── 枚举类型 ──────────────────────────────────────────────────

/// 交易方向：买 / 卖
/// 用于订单、成交、持仓的方向标记
enum class Direction : int {
    BUY  = 0,   ///< 买入（做多开仓 / 空头平仓）
    SELL = 1    ///< 卖出（做空开仓 / 多头平仓）
};

/// 订单类型：限价单 / 市价单
/// 限价单只在价格触及指定价位时成交，市价单在下一根 K 线开盘价立即成交
enum class OrderType : int {
    LIMIT  = 0,  ///< 限价单 — 指定成交价格，不保证立即成交
    MARKET = 1   ///< 市价单 — 以当前市场价立即成交
};

/// 订单状态：待成交 / 已成交 / 已撤销
/// 回测中订单的生命周期：PENDING → FILLED / CANCELLED
enum class OrderStatus : int {
    PENDING   = 0,  ///< 待成交 — 订单已提交但尚未被撮合
    FILLED    = 1,  ///< 已成交 — 订单已完全撮合成交
    CANCELLED = 2   ///< 已撤销 — 订单被主动撤销（预留，MVP 阶段未使用）
};

// ── 核心数据结构 ────────────────────────────────────────────

/// 单根 K 线（OHLCV Bar）
///
/// 代表一个时间周期的行情数据，例如 1 分钟 K 线。
/// 数据来源：从 SQLite 数据库的 min1 表加载。
///
/// @note 时间戳使用 UTC+8 北京时间毫秒级，与数据库存储格式一致
struct Bar {
    int64_t datetime;   ///< 时间戳（毫秒），北京时间 UTC+8
    double  open;       ///< 开盘价
    double  high;       ///< 最高价
    double  low;        ///< 最低价
    double  close;      ///< 收盘价
    double  volume;     ///< 成交量（手）
};

/// 交易订单
///
/// 策略通过 onBar() 返回订单列表，引擎负责撮合成交。
/// 每笔订单有一个全局唯一 ID（由引擎自动分配）。
///
/// 限价单 vs 市价单：
///   - LIMIT: 指定 price，当价格触及该价位时成交
///   - MARKET: price 字段忽略，在下根 K 线开盘价立即成交
struct Order {
    int64_t     id;         ///< 订单全局唯一 ID（引擎自动分配）
    std::string symbol;     ///< 合约代码（如 "FU2605"）
    Direction   direction;  ///< 买卖方向
    OrderType   type;       ///< 订单类型（限价/市价）
    double      price;      ///< 限价价格（市价单忽略此字段）
    double      volume;     ///< 委托手数
    OrderStatus status;     ///< 订单当前状态

    /// 默认构造函数：初始化为零值/默认值状态
    Order()
        : id(0)
        , direction(Direction::BUY)
        , type(OrderType::LIMIT)
        , price(0.0)
        , volume(0.0)
        , status(OrderStatus::PENDING)
    {}
};

/// 成交记录
///
/// 每当订单被撮合引擎匹配，产生一笔 Trade。
/// 一笔 Order 在当前撮合模型下只产生一笔 Trade（简化处理）。
///
/// @note 实际交易中一笔大单可能分多次成交，但 MVP 阶段简化为 1:1 映射
struct Trade {
    int64_t     orderId;   ///< 来源订单 ID
    int64_t     barTime;   ///< 触发成交的 K 线时间戳
    std::string symbol;     ///< 合约代码
    Direction   direction;  ///< 成交方向
    double      price;      ///< 实际成交价格
    double      volume;     ///< 成交手数
};

/// 持仓信息
///
/// 每个合约 + 方向维护一个独立的 Position 对象。
/// 采用净额模式（netting）：同一合约同一方向的开仓合并为一笔持仓。
///
/// 关键字段说明：
///   - volume: 当前持仓手数（>0 表示有持仓，≈0 表示无持仓）
///   - avgOpenPrice: 成交量加权平均开仓价，用于计算浮动盈亏
///   - margin: 该笔持仓占用的保证金金额
struct Position {
    std::string symbol;         ///< 合约代码
    Direction   direction;      ///< 持仓方向
    double      volume;         ///< 持仓手数
    double      avgOpenPrice; ///< 加权平均开仓价（VWAP）
    double      margin;         ///< 占用保证金

    /// 默认构造函数：初始化空仓状态
    Position()
        : direction(Direction::BUY)
        , volume(0.0)
        , avgOpenPrice(0.0)
        , margin(0.0)
    {}
};

} // namespace backtest
