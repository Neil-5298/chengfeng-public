// =============================================================================
// libklinechart/include/period_synthesizer.h
// =============================================================================
// 模块: libklinechart — 周期合成器 (头文件)
//
// 职责:
//   将 1 分钟线聚合成任意目标周期的大周期 K 线。
//   支持分钟级周期 (MIN3～HOUR4) 和日→周转换。
//   作为静态工具类，无状态、无实例化。
//
// 设计原则:
//   1. 纯函数设计 — 所有方法均为 static, 输入 source + targetPeriod，
//      输出合成后的 QVector<Bar>。不依赖成员状态，天然线程安全。
//   2. 1分钟线为统一基础 — 所有非日线周期都从 1min 线合成。
//      这简化了数据管道：数据库只存 1min 线，上层按需合成。
//   3. 日/周特殊处理 — 日线通常由交易所直接提供，不从 1min 合成。
//      周线从日线按日历周聚合 (而非 10080 分钟边界)，
//      因为全球市场有交易时段中断，跨日分钟边界不可靠。
//
// 核心算法:
//   - synthesize(): 顺序扫描 1min 线，以第一根的时间为区间起点，
//     按 targetPeriod 分钟数累加。属于同一区间的分钟线调用 aggregate()
//     合并。时间复杂度 O(n)，空间复杂度 O(n/m)（m=目标周期分钟数）。
//   - aggregate(): 区间聚合 — open=第一根开盘, high=区间最高,
//     low=区间最低, close=最后一根收盘, volume=区间总成交量。
//
// 边界条件:
//   - 空输入 → 返回空列表
//   - 单根 1min 线 → 返回单根合成 Bar (区间长度不足时仍可产出)
//   - 跨日/跨周分钟线 → 按分钟数聚合 (不按自然日/周边界)
//   - WEEKLY 目标 → 路由到 weeklyFromDaily() (不按分钟聚合)
//
// 使用方式:
//   QVector<Bar> min1Bars = db->fetchMin1Bars(symbol, from, to);
//   QVector<Bar> min5Bars  = PeriodSynthesizer::synthesize(min1Bars, Period::MIN5);
//   QVector<Bar> weekly    = PeriodSynthesizer::weeklyFromDaily(dailyBars);
//
#pragma once

#include "klinechart_global.h"

namespace klc {

// ── PeriodSynthesizer 类 ───────────────────────────────────
/// @brief 周期合成器 — 从细粒度 K 线合成大周期 K 线
///
/// 纯静态工具类，不允许实例化。所有方法接收输入数据并返回新合成的数据，
/// 不修改输入、不持有状态。
///
class PeriodSynthesizer {
public:
    /// @brief 从 1 分钟线合成任意目标周期 (3min/5min/15min/30min/1h/4h)
    ///
    /// 算法流程:
    ///   1. 空输入检查 (source.isEmpty() → 提前返回)
    ///   2. 若 targetPeriod == WEEKLY → 路由到 weeklyFromDaily()
    ///      (因为周线按日历周聚合, 非分钟聚合)
    ///   3. span = periodMinutes(targetPeriod) 取得聚合区间分钟数
    ///   4. 顺序遍历: 以 source[i].datetime 为区间起点,
    ///      向后扫描直到 source[j].datetime 与起点差 ≥ span×60 秒
    ///   5. 对区间 [i, j) 调用 aggregate() 生成一根合成 Bar
    ///   6. i = j 跳到下一区间起点
    ///
    /// @param source       1 分钟 K 线数据 (必须按时间升序排列)
    /// @param targetPeriod 目标合成周期
    /// @return 合成后的大周期 K 线列表
    ///
    /// 复杂度: O(n), n = source.size()
    /// 空间:   O(n/m), m = targetPeriod 分钟数
    ///
    static QVector<Bar> synthesize(const QVector<Bar>& source,
                                    Period targetPeriod);

    /// @brief 从日线合成周线
    ///
    /// 与 synthesize() 的关键区别:
    ///   - 按自然周 (周一～周日) 聚合, 而非固定分钟数
    ///   - 支持数据中断 (如周一到周五有数据, 周六日无数据, 下周从周一新开始)
    ///
    /// 算法流程:
    ///   1. 遍历日线, 以每根日线为起点计算其所在周的周一日期
    ///      weekStart = datetime.addDays(1 - dayOfWeek)
    ///   2. 向后收集所有 datetime < weekStart+7天 的日线
    ///   3. 对该周区间调用 aggregate() 合并
    ///
    /// @param dailyBars 日线 K 线数据 (按时间升序排列)
    /// @return 周线 K 线列表
    ///
    static QVector<Bar> weeklyFromDaily(const QVector<Bar>& dailyBars);

private:
    /// @brief 聚合区间 [start, end) 内的分钟线为单根 K 线
    ///
    /// 聚合规则:
    ///   - datetime  = bars[start].datetime    (区间起始时间)
    ///   - open      = bars[start].open        (第一根开盘价)
    ///   - high      = max(bars[i].high)        (区间最高价)
    ///   - low       = min(bars[i].low)         (区间最低价)
    ///   - close     = bars[end-1].close       (最后一根收盘价)
    ///   - volume    = sum(bars[i].volume)      (区间总成交量)
    ///   - openOi    = bars[start].openOi      (区间起始持仓量)
    ///
    /// @param bars  数据源 (分钟线或日线)
    /// @param start 区间起始索引 (含)
    /// @param end   区间结束索引 (不含)
    /// @return 聚合后的单根 Bar; 若区间无效 (start>=end) 返回空 Bar
    ///
    static Bar aggregate(const QVector<Bar>& bars, int start, int end);
};

} // namespace klc
