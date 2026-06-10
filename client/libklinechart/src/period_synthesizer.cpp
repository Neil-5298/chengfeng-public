// =============================================================================
// libklinechart/src/period_synthesizer.cpp
// =============================================================================
// 模块: libklinechart — 周期合成器实现
//
// 职责:
//   实现 PeriodSynthesizer 静态方法: synthesize()、weeklyFromDaily()、aggregate()。
//   将细粒度 K 线数据聚合为大周期 K 线。
//
// 设计原则:
//   1. 纯函数、无副作用 — 输入 const 引用，输出新构造的 QVector<Bar>。
//      不修改输入数据，不依赖全局状态。
//   2. 顺序扫描、O(n) 复杂度 — 单遍遍历输入数据，无回溯/无预扫描。
//      利用输入已按时间排序的前提 (由数据库查询保证)。
//   3. 日历感知 — 周线合成使用 QDate 的 dayOfWeek() 进行自然周分组，
//      而非简单的 10080 分钟区间聚合。正确处理跨周末数据中断。
//
// 核心算法:
//   synthesize():
//     输入: min1Bars[] (按 datetime 升序), targetPeriod (分钟数)
//     输出: 聚合后的大周期 K 线列表
//
//     伪代码:
//       for i in 0..n-1:
//         intervalStart = source[i].datetime
//         j = i
//         while j < n AND source[j].datetime < intervalStart + span_minutes:
//           j++
//         if j > i:
//           result.append(aggregate(source, i, j))
//         i = j
//
//     关键: 区间判定使用 secsTo() 比较，而非日期边界。
//           这使得合成对跨小时/跨分钟边界透明。
//
//   weeklyFromDaily():
//     输入: dailyBars[] (按 datetime 升序)
//     输出: 周线 K 线列表
//
//     伪代码:
//       for i in 0..n-1:
//         weekStart = dailyBars[i].date.addDays(1 - dayOfWeek)  // 回到周一
//         j = i
//         while j < n AND dailyBars[j].date < weekStart + 7:
//           j++
//         result.append(aggregate(dailyBars, i, j))
//         i = j
//
//   aggregate(source, start, end):
//     取区间 [start, end) 内的 K 线:
//       open   = source[start].open       (第一根开盘价)
//       close  = source[end-1].close      (最后一根收盘价)
//       high   = max(source[i].high)      (区间最高)
//       low    = min(source[i].low)       (区间最低)
//       volume = sum(source[i].volume)    (总成交量)
//
// 边界条件:
//   - 空输入 → synthesize/aggregate 返回空 QVector / 空 Bar
//   - 单根数据 → 聚合为单根 Bar (open=close=该根OHLC, 范围退化为单点)
//   - 区间只有一根 K 线 → aggregate 返回该根 K 线的数据 (不做额外计算)
//   - WEEKLY 目标传入 synthesize → 自动路由到 weeklyFromDaily
//
#include "../include/period_synthesizer.h"
#include <QtMath>

namespace klc {

// ── aggregate: 区间聚合 (核心原子操作) ──────────────────────
//
// 将索引 [start, end) 区间的 K 线聚合为一根合成 Bar。
// 这是构成 synthesize() 和 weeklyFromDaily() 的基本操作单元。
//
// 聚合规则 (标准 K 线合成协议):
//   - 开盘价 = 第一根 K 线的开盘价 (反映区间初始状态)
//   - 收盘价 = 最后一根 K 线的收盘价 (反映区间最终状态)
//   - 最高价 = 区间内所有 K 线最高价的最大值
//   - 最低价 = 区间内所有 K 线最低价的最小值
//   - 成交量 = 区间内所有 K 线成交量的总和
//   - 时间   = 区间第一根 K 线的时间 (区间起始时间)
//
// 参数:
//   bars: K 线数据源 (分钟线或日线)
//   start: 区间起始索引 (包含)
//   end:   区间结束索引 (不包含)
//
// 返回:
//   聚合后的单根 Bar; 若 start >= end 或 start >= bars.size() → 空 Bar
//
Bar PeriodSynthesizer::aggregate(const QVector<Bar>& bars, int start, int end) {
    // 边界检查: 无效区间返回空 Bar
    if (start >= end || start >= bars.size()) return {};

    // 裁剪 end 到有效范围 (防止越界访问)
    end = qMin(end, bars.size());

    Bar result;

    // ── 设置初始值 (来自区间第一根 K 线) ──
    // datetime: 区间起始时间 (第一根 K 线的时间戳)
    // open:     区间第一根 K 线的开盘价
    // close:    区间最后一根 K 线的收盘价 (先放第一根, 后面覆盖)
    // openOi:   区间第一根的持仓量 (后续不累加)
    //
    result.datetime = bars[start].datetime;
    result.open     = bars[start].open;
    result.high     = bars[start].high;    // 初始为第一根的最高价
    result.low      = bars[start].low;     // 初始为第一根的最低价
    result.close    = bars[end - 1].close; // 直接取区间最后一根的收盘价
    result.openOi   = bars[start].openOi;

    // ── 遍历区间, 收集极值和累加量 ──
    for (int i = start; i < end; i++) {
        const auto& b = bars[i];

        // high: 求区间内所有最高价的最大值
        if (b.high > result.high) result.high = b.high;

        // low:  求区间内所有最低价的最小值
        if (b.low  < result.low)  result.low  = b.low;

        // volume: 区间总成交量 = 各分钟成交量之和
        result.volume += b.volume;
    }

    return result;
}

// ── synthesize: 从 1min 线合成大周期 ────────────────────────
//
// 主合成入口: 将 1 分钟 K 线按目标周期分钟数分组聚合。
// 适用于 MIN3/MIN5/MIN15/MIN30/HOUR1/HOUR4 目标周期。
//
// 简化示例 (1min → 5min):
//   输入: [09:30, 09:31, 09:32, 09:33, 09:34, | 09:35, 09:36, 09:37, 09:38, 09:39]
//         ───────── 第 1 区间 (5根) ────────  ───────── 第 2 区间 (5根) ─────────
//   输出: [Bar(09:30, OHLC of first 5),    Bar(09:35, OHLC of last 5)]
//
// 参数:
//   source: 1 分钟 K 线数据 (必须按 datetime 升序排列)
//   targetPeriod: 目标合成周期
//
// 返回:
//   合成后的大周期 K 线列表; 空输入返回空列表
//
QVector<Bar> PeriodSynthesizer::synthesize(const QVector<Bar>& source,
                                            Period targetPeriod)
{
    QVector<Bar> result;

    // 空输入 → 返回空列表
    if (source.isEmpty()) return result;

    // ── 周线路由 ──
    // 周线需要按日历周聚合 (周一～周日), 而非按 10080 分钟聚合。
    // 原因: 交易时段中断导致分钟级周边界不可靠。
    // 例如周一 09:30 到周日 09:30+10080min 会跨越非交易时段，
    // 而 calendar week 从周一日线到周五日线更符合交易周概念。
    //
    if (targetPeriod == Period::WEEKLY) {
        return weeklyFromDaily(source);
    }

    // span: 目标周期的分钟数 (如 Period::MIN5 → 5 分钟)
    int span = periodMinutes(targetPeriod);

    // ── 顺序扫描聚合 ──
    // i: 当前区间起始索引
    // 循环不变量: 每次迭代处理一个完整的目标周期区间
    //
    for (int i = 0; i < source.size(); ) {
        // intervalStart: 当前区间的起始时间 (第一根分钟线的时间)
        QDateTime intervalStart = source[i].datetime;
        int intervalEnd = i;

        // ── 找到区间结束边界 ──
        // 扫描后续分钟线，只要它们与 intervalStart 的时间差
        // 小于 span 分钟 (span * 60 秒)，就属于当前区间。
        //
        // 使用 secsTo() 而非日期比较:
        //   优点: 精确到秒，对跨小时/跨分钟边界透明
        //   示例: span=5, intervalStart=09:58 → 区间覆盖 09:58~10:02 (含5根)
        //
        while (intervalEnd < source.size() &&
               intervalStart.secsTo(source[intervalEnd].datetime) < span * 60) {
            intervalEnd++;
        }

        // 聚合区间 [i, intervalEnd) (至少有一根 K 线)
        if (intervalEnd > i) {
            result.append(aggregate(source, i, intervalEnd));
        }

        // 跳转到下一区间
        i = intervalEnd;
    }

    return result;
}

// ── weeklyFromDaily: 日线 → 周线 ────────────────────────────
//
// 按自然周 (周一～周日) 将日线聚合成周线 K 线。
// 正确处理数据中断 (如某周只有周一～周三有数据, 周四/五缺失)。
//
// 简化示例:
//   输入: [Mon, Tue, Wed, | Thu, Fri, | Mon, Tue, Wed, Thu, Fri]
//                        ↑ 前半周      ↑ 完整周
//   输出: [Bar(Mon, OHLC of first 3),  Bar(Mon, OHLC of 完整周)]
//
//   注意: 第一根周线只有 Mon～Wed (4天), 第二根完整 Mon～Fri (5天)。
//         周线合成不要求每天都有数据。
//
// 参数:
//   dailyBars: 日线 K 线数据 (按 datetime 升序排列)
//
// 返回:
//   周线 K 线列表
//
QVector<Bar> PeriodSynthesizer::weeklyFromDaily(const QVector<Bar>& dailyBars) {
    QVector<Bar> result;

    // 空输入 → 返回空列表
    if (dailyBars.isEmpty()) return result;

    // ── 按自然周聚合 ──
    // i: 当前周起始索引
    //
    for (int i = 0; i < dailyBars.size(); ) {
        // ── 计算本周起始日期 (周一) ──
        // dayOfWeek(): 1=Monday, 2=Tuesday, ..., 7=Sunday
        //
        // 公式: weekStart = date.addDays(1 - dayOfWeek)
        //
        //   例: 若 date=周三 (dayOfWeek=3)
        //       weekStart = date.addDays(1-3) = date.addDays(-2) = 周一 ✓
        //
        //   例: 若 date=周日 (dayOfWeek=7)
        //       weekStart = date.addDays(1-7) = date.addDays(-6) = 周一 ✓
        //
        QDate weekStart = dailyBars[i].datetime.date();
        int dow = weekStart.dayOfWeek();
        weekStart = weekStart.addDays(1 - dow);  // 回到所在周的周一

        // ── 收集本周所有日线 ──
        // j 向后扫描直到日期 >= weekStart + 7天 (即进入下一周)
        //
        // 判断条件: datetime.date() < weekStart.addDays(7)
        //   即 datetime 的日期严格小于下周一的日期
        //
        int j = i;
        while (j < dailyBars.size() &&
               dailyBars[j].datetime.date() < weekStart.addDays(7)) {
            j++;
        }

        // 聚合本周区间 [i, j)
        // j > i 保证至少有一根日线 (不会产出空 Bar)
        result.append(aggregate(dailyBars, i, j));

        // 跳转到下一周
        i = j;
    }

    return result;
}

} // namespace klc
