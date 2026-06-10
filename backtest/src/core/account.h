#pragma once
// ===================================================================
// account.h — 账户管理模块（资金、持仓、保证金、手续费）
// ===================================================================
//
// 模拟真实期货账户的资金管理：
//   - 可用资金 = 账户余额 - 总保证金占用
//   - 总权益   = 账户余额 + 浮动盈亏
//   - 保证金按合约面值 × 保证金率计算（默认 10%，即 10 倍杠杆）
//   - 手续费按成交金额 × 手续费率计算（默认万分之一）
//
// 持仓模式：净额制 (netting)
//   同一合约的同一方向合并为一笔净持仓，开仓时成交量加权平均价合并。
//   反方向开仓视为平仓（先平已有反向持仓 > 再开新仓）。
//
// 合约乘数：默认 10 吨/手（燃料油 FU 规格），后续支持配置。
//
// ===================================================================

#include "types.h"
#include <string>
#include <unordered_map>
#include <vector>
#include <utility>

namespace backtest {

/// 账户管理类
///
/// 职责：
///   1. 管理账户余额和保证金占用
///   2. 维护各合约的多空双向持仓
///   3. 计算开仓所需的保证金和手续费
///   4. 跟踪所有成交记录
///   5. 计算浮动盈亏和总权益
///
/// 线程安全：当前为单线程设计，不保证多线程安全。
class Account {
public:
    /// 默认构造函数：初始资金 100 万元
    Account();

    /// 指定初始资金的构造函数
    /// @param initialBalance 初始账户余额（元）
    explicit Account(double initialBalance);

    // ── 参数配置 ──────────────────────────────────────────────

    /// 设置保证金率（0.0 ~ 1.0），默认 0.10 表示 10% 即 10 倍杠杆
    void setMarginRate(double rate)   { marginRate_ = rate; }
    /// 设置手续费率（按成交金额比例），默认 0.0001 表示万分之一
    void setCommissionRate(double rate) { commissionRate_ = rate; }

    double marginRate()      const { return marginRate_; }
    double commissionRate()  const { return commissionRate_; }

    // ── 余额查询 ──────────────────────────────────────────────

    /// 当前账户余额（现金，不含浮动盈亏）
    double balance() const { return balance_; }

    /// 调整账户余额（delta 可正可负）
    /// @param delta 余额变动金额（元），正数为入金，负数为出金/扣费
    void adjustBalance(double delta) { balance_ += delta; }

    /// 可用资金 = 账户余额 - 所有持仓的保证金占用之和
    /// 这是开新仓时真正可动用的资金
    double availableBalance() const;

    /// 总权益 = 账户余额 + 所有持仓的浮动盈亏
    /// @param currentPrices 各合约的当前市价（map: symbol → price）
    double totalEquity(const std::unordered_map<std::string, double>& currentPrices) const;

    // ── 持仓管理 ──────────────────────────────────────────────

    /// 更新持仓（开仓 / 加仓）
    ///
    /// 按成交量加权平均价合并到现有持仓中。
    /// 自动从余额中扣除手续费。
    ///
    /// @param symbol    合约代码
    /// @param direction 开仓方向
    /// @param price     成交价格
    /// @param volume    成交手数
    /// @return true 表示操作成功
    bool updatePosition(const std::string& symbol, Direction direction,
                         double price, double volume);

    /// 计算一笔交易所需保证金
    ///
    /// 计算公式：价格 × 手数 × 合约乘数(10吨) × 保证金率
    ///
    /// @param symbol 合约代码（当前未使用，预留做多品种差异化）
    /// @param price  成交价格
    /// @param volume 成交手数
    /// @return 所需保证金金额（元）
    double calcMargin(const std::string& symbol, double price, double volume) const;

    /// 计算一笔交易的手续费
    ///
    /// 计算公式：价格 × 手数 × 合约乘数(10吨) × 手续费率
    ///
    /// @param price  成交价格
    /// @param volume 成交手数
    /// @return 手续费金额（元）
    double calcCommission(double price, double volume) const;

    // ── 持仓查询 ──────────────────────────────────────────────

    /// 获取所有持仓（按合约分组的 {多头, 空头} 对）
    const std::unordered_map<std::string, std::pair<Position, Position>>& positions() const {
        return positions_;
    }

    /// 获取指定合约 + 方向的有量持仓指针，无持仓返回 nullptr
    Position* getPosition(const std::string& symbol, Direction direction);
    const Position* getPosition(const std::string& symbol, Direction direction) const;

    // ── 成交记录 ──────────────────────────────────────────────

    /// 获取全部历史成交记录
    const std::vector<Trade>& trades() const { return trades_; }

    /// 追加一笔成交记录
    void addTrade(const Trade& trade);

    // ── 浮动盈亏 ──────────────────────────────────────────────

    /// 计算所有持仓的浮动盈亏（未实现盈亏）
    ///
    /// 多头浮动盈亏 = (当前价 - 开仓均价) × 手数 × 合约乘数
    /// 空头浮动盈亏 = (开仓均价 - 当前价) × 手数 × 合约乘数
    ///
    /// @param currentPrices 各合约当前市价
    /// @return 总浮动盈亏（元）
    double floatingPnl(const std::unordered_map<std::string, double>& currentPrices) const;

private:
    // ── 账户核心参数 ──────────────────────────────────────────

    double balance_;            ///< 账户余额（现金，元）
    double marginRate_;        ///< 保证金率，默认 0.10（10%）
    double commissionRate_;    ///< 手续费率，默认 0.0001（万分之一）

    // ── 持仓数据 ──────────────────────────────────────────────

    /// 持仓映射：合约代码 → {多头持仓, 空头持仓}
    /// 使用 std::pair 将同一合约的多空持仓绑定在一起，简化反方向查找
    std::unordered_map<std::string, std::pair<Position, Position>> positions_;

    /// 历史成交记录列表（按时间顺序追加）
    std::vector<Trade> trades_;
};

} // namespace backtest
