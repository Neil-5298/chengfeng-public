#pragma once
// ================================================================
// 模块: body_metrics.h — K线实体/影线量化指标计算
//
// 参考: 丁圣元《日本蜡烛图技术》第3章 "蜡烛图的绘制方法"
//
// 设计原则:
//   - 纯计算库，所有函数为 inline 避免符号链接问题
//   - 形参均采用 const 引用避免不必要的拷贝
//   - 浮点比较使用 1e-12 容差防止除零异常
//   - 所有比率函数基于总振幅(totalRange)归一化，输出 [0,1]
//
// 核心算法:
//   1. 基础绝对值 — 实体长度、上下影线、总振幅
//   2. 方向判断   — 阴阳线判别
//   3. 比率指标   — 实体占比(bodyRatio)、实体位置(bodyPosition)、影线占比
//   4. 批量统计   — 滑动窗口均值(avgBody/avgClose/avgHigh/avgLow)
//   5. 趋势判断   — priorTrend (综合阴阳计数+价格变化)
//   6. 置信度映射 — mapConfidence(理想值偏差)、thresholdConfidence(阈值)
//   7. 双K线关系   — isEngulfing(吞没)、isHarami(孕线)
//
// 使用方式:
//   引入本头文件即可使用全部指标函数，无需单独编译链接。
//   所有函数位于 csp 命名空间。
// ================================================================
#include <QVector>
#include <algorithm>
#include <cmath>

namespace csp {

// ── 1. 基础绝对值 ─────────────────────────────────────────────

/// @brief 计算 K 线实体长度 (绝对值)
/// @param bar K线数据
/// @return |close - open|，一字板返回 0
/// @note  实体 = |收盘价 - 开盘价|，反映多空力量净结果
///        实体越大，主导方力量越强；实体极小 → 十字星/纺锤线
inline double realBody(const Bar& bar) {
    return std::fabs(bar.close - bar.open);
}

/// @brief 计算上影线长度
/// @param bar K线数据
/// @return high - max(open, close)，无上影返回 0
/// @note  上影 = 最高价 - 实体上边界
///        长上影表示盘中买方曾推高价格但被卖方打压回落
inline double upperShadow(const Bar& bar) {
    return bar.high - std::max(bar.open, bar.close);
}

/// @brief 计算下影线长度
/// @param bar K线数据
/// @return min(open, close) - low，无下影返回 0
/// @note  下影 = 实体下边界 - 最低价
///        长下影表示盘中卖方曾压低价格但被买方拉回
inline double lowerShadow(const Bar& bar) {
    return std::min(bar.open, bar.close) - bar.low;
}

/// @brief 计算总振幅 (K线整体波动范围)
/// @param bar K线数据
/// @return high - low
/// @note  总振幅 = 最高价 - 最低价，用于归一化各指标
inline double totalRange(const Bar& bar) {
    return bar.high - bar.low;
}

// ── 2. 阴阳线方向判断 ─────────────────────────────────────────

/// @brief 判断是否为阳线 (收盘 >= 开盘)
/// @param bar K线数据
/// @return true=阳线(价格上涨或平盘), false=阴线
/// @note  阳线: 收盘 >= 开盘，通常看涨含义
///        传统蜡烛图中阳线为白色/红色实体
inline bool isBullish(const Bar& bar) {
    return bar.close >= bar.open;
}

/// @brief 判断是否为阴线 (收盘 < 开盘)
/// @param bar K线数据
/// @return true=阴线(价格下跌), false=阳线
/// @note  阴线: 收盘 < 开盘，通常看跌含义
///        传统蜡烛图中阴线为黑色/绿色实体
inline bool isBearish(const Bar& bar) {
    return bar.close < bar.open;
}

// ── 3. 比率指标 (基于总振幅归一化) ────────────────────────────

/// @brief 计算实体占总振幅的比例
/// @param bar K线数据
/// @return [0,1]，0=十字星/一字板，1=光头光脚无影线
/// @note  公式: bodyRatio = realBody / totalRange
///        一字板(totalRange≈0) 返回 0
///        用于区分: 十字星(<0.05)、纺锤线(<0.3)、正常(0.3-0.7)、长实体(>0.7)
inline double bodyRatio(const Bar& bar) {
    double range = totalRange(bar);
    if (range < 1e-12) return 0.0;
    return realBody(bar) / range;
}

/// @brief 计算实体在总振幅中的相对位置
/// @param bar K线数据
/// @return [0,1]，0=实体沉底(下影极短)，0.5=居中，1=实体浮顶(上影极短)
/// @note  公式: bodyPosition = (mid - low) / (high - low)
///        其中 mid = (open + close) / 2 是实体中心价
///        用于辅助判断锤子线(pos>=0.67 实体在顶部)和流星线(pos<=0.33 实体在底部)
inline double bodyPosition(const Bar& bar) {
    double range = totalRange(bar);
    if (range < 1e-12) return 0.5;
    double mid = (bar.open + bar.close) / 2.0;
    return (mid - bar.low) / range;
}

/// @brief 计算上影线占总振幅的比例
/// @param bar K线数据
/// @return [0,1]
/// @note  用于辅助判断: 流星线(upperShadowRatio > 0.6)、墓碑十字
inline double upperShadowRatio(const Bar& bar) {
    double range = totalRange(bar);
    if (range < 1e-12) return 0.0;
    return upperShadow(bar) / range;
}

/// @brief 计算下影线占总振幅的比例
/// @param bar K线数据
/// @return [0,1]
/// @note  用于辅助判断: 锤子线(lowerShadowRatio > 0.6)、蜻蜓十字
inline double lowerShadowRatio(const Bar& bar) {
    double range = totalRange(bar);
    if (range < 1e-12) return 0.0;
    return lowerShadow(bar) / range;
}

// ── 4. 批量统计 (滑动窗口均值) ─────────────────────────────────

/// @brief 计算前 n 根 K 线的平均实体长度
/// @param bars    K线序列
/// @param endIndex 结束索引 (不参与计算，从 endIndex-1 开始向前取)
/// @param n      回溯根数
/// @return 平均实体长度，n<=0 或无数据返回 0
/// @note  用于判断当前实体相对于历史是否"显著"偏大/偏小
///        如: 吞没形态要求阳线实体 >= 平均实体的 1.1 倍
inline double avgBody(const QVector<Bar>& bars, int endIndex, int n) {
    if (n <= 0) return 0.0;
    int count = 0;
    double sum = 0.0;
    // 从 endIndex-1 向前迭代取 n 根，防止越界
    for (int i = endIndex - 1; i >= 0 && count < n; --i) {
        sum += realBody(bars[i]);
        ++count;
    }
    if (count == 0) return 0.0;
    return sum / count;
}

/// @brief 计算前 n 根 K 线的收盘价均值
/// @param bars    K线序列
/// @param endIndex 结束索引
/// @param n      回溯根数
/// @return 平均收盘价，n<=0 或无数据返回 0
/// @note  用于参考价格水平，判断当前收盘是否显著偏离历史均值
inline double avgClose(const QVector<Bar>& bars, int endIndex, int n) {
    if (n <= 0) return 0.0;
    int count = 0;
    double sum = 0.0;
    for (int i = endIndex - 1; i >= 0 && count < n; --i) {
        sum += bars[i].close;
        ++count;
    }
    if (count == 0) return 0.0;
    return sum / count;
}

/// @brief 计算前 n 根 K 线的最高价均值 (阻力参考)
/// @param bars    K线序列
/// @param endIndex 结束索引
/// @param n      回溯根数
/// @return 平均最高价
inline double avgHigh(const QVector<Bar>& bars, int endIndex, int n) {
    if (n <= 0) return 0.0;
    int count = 0;
    double sum = 0.0;
    for (int i = endIndex - 1; i >= 0 && count < n; --i) {
        sum += bars[i].high;
        ++count;
    }
    if (count == 0) return 0.0;
    return sum / count;
}

/// @brief 计算前 n 根 K 线的最低价均值 (支撑参考)
/// @param bars    K线序列
/// @param endIndex 结束索引
/// @param n      回溯根数
/// @return 平均最低价
inline double avgLow(const QVector<Bar>& bars, int endIndex, int n) {
    if (n <= 0) return 0.0;
    int count = 0;
    double sum = 0.0;
    for (int i = endIndex - 1; i >= 0 && count < n; --i) {
        sum += bars[i].low;
        ++count;
    }
    if (count == 0) return 0.0;
    return sum / count;
}

// ── 5. 趋势判断 ──────────────────────────────────────────────

/// @brief 判断前序趋势方向 (多指标综合判定)
/// @param bars     K线序列
/// @param endIndex  结束索引 (不参与计算)
/// @param lookback  回溯 K 线数量 (默认 5)
/// @return 1=上涨趋势, -1=下跌趋势, 0=无明显趋势(盘整)
/// @note  判定逻辑:
///   1. 统计回顾窗口内阳线/阴线数量
///   2. 计算窗口首尾收盘价变化: change = lastClose - firstClose
///   3. 若 change>0 且阳线>=阴线 → 上涨趋势
///   4. 若 change<0 且阴线>=阳线 → 下跌趋势
///   5. 若阴阳均衡，按收盘价净变化方向判定
///   6. 变化约为零 → 无趋势
///
///   ⚠ 限制: endIndex < 2 或可回溯数据不足 2 根时返回 0
inline int priorTrend(const QVector<Bar>& bars, int endIndex, int lookback = 5) {
    if (endIndex < 2) return 0;
    int cnt = std::min(lookback, endIndex);
    if (cnt < 2) return 0;

    // 统计窗口内阳线/阴线数量
    int up = 0, down = 0;
    for (int i = endIndex - cnt; i < endIndex; ++i) {
        if (bars[i].close > bars[i].open) ++up;
        else if (bars[i].close < bars[i].open) ++down;
    }

    // 计算窗口首尾收盘价净变化
    double firstClose = bars[endIndex - cnt].close;
    double lastClose  = bars[endIndex - 1].close;
    double change = lastClose - firstClose;

    // 综合判定: 价格方向与阴阳数量方向一致
    if (change > 0 && up >= down) return 1;
    if (change < 0 && down >= up) return -1;

    // 阴阳均衡时退化为纯价格方向判定
    if (change > 0) return 1;
    if (change < 0) return -1;
    return 0;
}

/// @brief 判断前序是否处于下跌趋势 (底部反转前置条件)
/// @param bars     K线序列
/// @param endIndex  结束索引
/// @param lookback  回溯根数 (默认 5)
/// @return true=前序下跌趋势
/// @note  常用于: 锤子线、看涨吞没、启明星、刺透形态等底部反转形态
inline bool isPriorDowntrend(const QVector<Bar>& bars, int endIndex, int lookback = 5) {
    return priorTrend(bars, endIndex, lookback) == -1;
}

/// @brief 判断前序是否处于上涨趋势 (顶部反转前置条件)
/// @param bars     K线序列
/// @param endIndex  结束索引
/// @param lookback  回溯根数 (默认 5)
/// @return true=前序上涨趋势
/// @note  常用于: 上吊线、看跌吞没、黄昏星、乌云盖顶等顶部反转形态
inline bool isPriorUptrend(const QVector<Bar>& bars, int endIndex, int lookback = 5) {
    return priorTrend(bars, endIndex, lookback) == 1;
}

// ── 6. 置信度映射函数 ──────────────────────────────────────────

/// @brief 将实际值与理想值的偏差映射为置信度 [0.5, 1.0]
/// @param actual    实际值
/// @param ideal     理想值 (如标准比例)
/// @param tolerance  最大容忍偏差 (0.0~1.0，默认 0.3)
/// @return 置信度 0.5~1.0
/// @note  映射公式:
///        设 ratio = actual / ideal, dev = |ratio - 1.0|
///        ▪ dev >= tolerance → 0.5 (偏差过大，最低置信度)
///        ▪ dev <  tolerance → 1.0 - (dev / tolerance) * 0.5
///        (线性映射: 偏差越小置信度越高，偏差接近 tolerance 时趋近 0.5)
///
///        示例: ideal=2.0, actual=2.0 → dev=0 → confidence=1.0
///              ideal=2.0, actual=2.6 → dev=0.3=tolerance → confidence=0.5
inline double mapConfidence(double actual, double ideal, double tolerance = 0.3) {
    if (ideal < 1e-12) return (actual < 1e-12) ? 1.0 : 0.5;
    double ratio = actual / ideal;
    double dev = std::fabs(ratio - 1.0);
    if (dev >= tolerance) return 0.5;
    return 1.0 - (dev / tolerance) * 0.5;
}

/// @brief 根据阈值检查实际值并返回置信度 [0.5, 1.0]
/// @param actual       实际比例值
/// @param minThreshold  最低阈值要求
/// @return 置信度 0.5~1.0
/// @note  映射逻辑 (阶梯式):
///        ▪ actual >= minThreshold * 2.0 → 1.0 (远超阈值，满分)
///        ▪ actual <  minThreshold       → 0.5 (未达标，最低)
///        ▪ 居中区间 → 0.5 + (actual - minThreshold)/minThreshold * 0.5
inline double thresholdConfidence(double actual, double minThreshold) {
    if (actual >= minThreshold * 2.0) return 1.0;
    if (actual < minThreshold) return 0.5;
    return 0.5 + (actual - minThreshold) / minThreshold * 0.5;
}

// ── 7. 双K线关系辅助函数 ──────────────────────────────────────

/// @brief 判断后一根K线实体是否完全包裹前一根K线实体 (吞没形态核心)
/// @param prev   前一根K线
/// @param curr   当前K线 (后一根)
/// @param bullish true=看涨吞没方向, false=看跌吞没方向
/// @return true=满足吞没包裹关系
/// @note  看涨吞没 (bullish=true):
///        前提: 前阴线(isBearish) + 后阳线(isBullish)
///        包裹: curr.open <= prev.close 且 curr.close >= prev.open
///        (后阳线开低于前收、后收高于前开，完全覆盖前实体)
///
///        看跌吞没 (bullish=false):
///        前提: 前阳线(isBullish) + 后阴线(isBearish)
///        包裹: curr.open >= prev.close 且 curr.close <= prev.open
///        (后阴线开高于前收、后收低于前开，完全覆盖前实体)
inline bool isEngulfing(const Bar& prev, const Bar& curr, bool bullish) {
    if (bullish) {
        // 看涨吞没：前阴后阳，阳线实体包裹阴线实体
        if (!isBearish(prev) || !isBullish(curr)) return false;
        return curr.open <= prev.close && curr.close >= prev.open;
    } else {
        // 看跌吞没：前阳后阴，阴线实体包裹阳线实体
        if (!isBullish(prev) || !isBearish(curr)) return false;
        return curr.open >= prev.close && curr.close <= prev.open;
    }
}

/// @brief 判断后一根K线实体是否被前一根K线实体完全包裹 (孕线形态核心)
/// @param prev 前一根K线 (母体)
/// @param curr 当前K线 (子体)
/// @return true=子体完全内含于母体实体范围内
/// @note  孕线 (Harami): 后者实体完全在前者实体内部
///        判断: currHighBody <= prevHighBody 且 currLowBody >= prevLowBody
///        即: 子体最高实体 <= 母体最高实体，子体最低实体 >= 母体最低实体
inline bool isHarami(const Bar& prev, const Bar& curr) {
    double prevHighBody = std::max(prev.open, prev.close);
    double prevLowBody  = std::min(prev.open, prev.close);
    double currHighBody = std::max(curr.open, curr.close);
    double currLowBody  = std::min(curr.open, curr.close);
    return currHighBody <= prevHighBody && currLowBody >= prevLowBody;
}

} // namespace csp
