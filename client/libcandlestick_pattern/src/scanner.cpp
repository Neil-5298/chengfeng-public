// ================================================================
// 模块: scanner.cpp — 滑动窗口扫描调度器
//
// 职责:
//   整合单线/双线/三线+三种形态扫描模块，提供统一的公共接口。
//   负责窗口裁剪、索引映射和结果合并。
//
// 公共接口:
//   CandlestickPatterns::scan()        — 全量 O(n) 扫描所有形态
//   CandlestickPatterns::scanRange()   — 区间扫描，用于增量更新场景
//   CandlestickPatterns::scanByType()  — 按形态类型过滤扫描
//   CandlestickPatterns::patternName() — 枚举值→中文显示名称映射
//
// 设计决策:
//   1. 外部接口函数指针前向声明各扫描模块 (extern)
//      每个模块在各自的 .cpp 文件中独立实现和编译
//   2. 静态 QMap 缓存名称映射表 (懒初始化，只生成一次)
//   3. scanRange 构建工作窗口副本:
//      为趋势判断提供 LOOKBACK=10 的前置数据
//      扫描完成后将索引偏移回原始位置
// ================================================================
#include "candlestick_pattern.h"
#include "body_metrics.h"
#include <QMap>

namespace csp {

// ── 前向声明: 各扫描模块的实现入口 ─────────────────────────

// 单线形态扫描 — 实现于 single_patterns.cpp
extern QVector<PatternResult> scanSinglePatterns(const QVector<Bar>& bars);
// 双线形态扫描 — 实现于 double_patterns.cpp
extern QVector<PatternResult> scanDoublePatterns(const QVector<Bar>& bars);
// 三线及以上形态扫描 — 实现于 triple_patterns.cpp
extern QVector<PatternResult> scanTriplePatterns(const QVector<Bar>& bars);

// ── 形态名称映射表 ──────────────────────────────────────────

// 维护 PatternType 枚举值到中文显示名称的静态映射
// 使用函数内静态变量的懒初始化模式 (线程安全 if C++11+)
// 新增形态时在此注册即可
static const QMap<PatternType, QString>& nameMap() {
    static const QMap<PatternType, QString> map = {
        // ── 单线形态 (9种) ──
        {PatternType::HAMMER,              "锤子线"},
        {PatternType::HANGING_MAN,         "上吊线"},
        {PatternType::SHOOTING_STAR,       "流星线"},
        {PatternType::INVERTED_HAMMER,     "倒锤子"},
        {PatternType::SPINNING_TOP,        "纺锤线"},
        {PatternType::DOJI,                "十字星"},
        {PatternType::LONG_LEGGED_DOJI,    "长腿十字星"},
        {PatternType::GRAVESTONE_DOJI,     "墓碑十字"},
        {PatternType::DRAGONFLY_DOJI,      "蜻蜓十字"},
        {PatternType::MARUBOZU,            "光头光脚"},
        {PatternType::HIGH_WAVE,           "风高浪大"},

        // ── 双线形态 (8种) ──
        {PatternType::BULLISH_ENGULFING,   "看涨吞没"},
        {PatternType::BEARISH_ENGULFING,   "看跌吞没"},
        {PatternType::BULLISH_HARAMI,      "看涨孕线"},
        {PatternType::BEARISH_HARAMI,      "看跌孕线"},
        {PatternType::PIERCING_LINE,       "刺透形态"},
        {PatternType::DARK_CLOUD_COVER,    "乌云盖顶"},
        {PatternType::TWEEZER_TOP,         "平头顶"},
        {PatternType::TWEEZER_BOTTOM,      "平头底"},

        // ── 三线及以上形态 (9种) ──
        {PatternType::MORNING_STAR,         "启明星"},
        {PatternType::EVENING_STAR,         "黄昏星"},
        {PatternType::MORNING_DOJI_STAR,    "十字启明星"},
        {PatternType::EVENING_DOJI_STAR,    "十字黄昏星"},
        {PatternType::THREE_WHITE_SOLDIERS, "三白兵"},
        {PatternType::THREE_BLACK_CROWS,    "三黑鸦"},
        {PatternType::THREE_INSIDE_UP,      "三内升"},
        {PatternType::THREE_INSIDE_DOWN,    "三内降"},
        {PatternType::THREE_OUTSIDE_UP,     "三外升"},
        {PatternType::THREE_OUTSIDE_DOWN,   "三外降"},
        {PatternType::RISING_THREE_METHOD,  "上升三法"},
        {PatternType::FALLING_THREE_METHOD, "下降三法"},
        {PatternType::TOWER_TOP,            "塔形顶"},
        {PatternType::TOWER_BOTTOM,         "塔形底"},
    };
    return map;
}

// ── 公共接口实现 ────────────────────────────────────────────

// patternName: 形态枚举 → 中文名称 (查表)
// 未注册类型返回 "未知形态(N)" 便于调试
QString CandlestickPatterns::patternName(PatternType type) {
    const auto& m = nameMap();
    auto it = m.find(type);
    if (it != m.end()) return it.value();
    return QString("未知形态(%1)").arg(static_cast<int>(type));
}

// scan: 全量扫描 — 扫描整个 bars 数组
// 直接委托 scanRange(0, bars.size()) 统一处理
QVector<PatternResult> CandlestickPatterns::scan(const QVector<Bar>& bars) {
    return scanRange(bars, 0, bars.size());
}

// ── scanRange: 区间扫描 — 核心调度函数 ─────────────────

// 算法流程:
//   1. 参数校验与边界 clamp
//   2. 构建工作窗口: 向前扩展 LOOKBACK=10 根K线
//      (为趋势判断和三法形态预留前置数据)
//   3. 分别调用三个扫描模块获取结果
//   4. 将各模块结果的索引从工作窗口坐标映射回原始 bars 坐标
//   5. 过滤: 仅保留原始区间 [from, to) 内的形态
//
// 索引映射:
//   workBars[0] 对应 bars[workFrom]
//   workBars[k] 对应 bars[workFrom + k]
//   → realStart = r.startBar + workFrom
//   → realEnd   = r.endBar   + workFrom
//
// 过滤规则:
//   形态结束索引在 [from, to) 外则丢弃
//   (形态起始可落在前置窗口但结束必须在目标区间)
QVector<PatternResult> CandlestickPatterns::scanRange(const QVector<Bar>& bars,
                                                       int from, int to) {
    QVector<PatternResult> results;
    int n = bars.size();
    if (n < 1 || from >= to) return results;

    // 边界保护: clamp 到合法范围
    from = std::max(0, from);        // 不超出左边界
    to   = std::min(n, to);          // 不超出右边界

    // 构建工作窗口: 向前扩展 LOOKBACK 根K线
    // 原因: 单线形态需要前5根做趋势判断
    //       双线形态需要前一日的K线
    //       三法形态可能需要前4根前置K线
    //       → LOOKBACK=10 覆盖所有场景
    static const int LOOKBACK = 10;
    int workFrom = std::max(0, from - LOOKBACK); // 工作窗口起始 (原始索引)
    int workTo   = to;                            // 工作窗口结束 (原始索引)
    int workSize = workTo - workFrom;             // 工作窗口长度

    if (workSize < 1) return results;

    // 从原数组拷贝到工作数组 (浅拷贝，Bar 是 POD-like 结构体)
    QVector<Bar> workBars(workSize);
    for (int i = 0; i < workSize; ++i) {
        workBars[i] = bars[workFrom + i];
    }

    // 依次扫描三类形态 (在工作窗口坐标系中)
    QVector<PatternResult> singles  = scanSinglePatterns(workBars);
    QVector<PatternResult> doubles  = scanDoublePatterns(workBars);
    QVector<PatternResult> triples  = scanTriplePatterns(workBars);

    // 合并并调整索引偏移: 将工作窗口坐标 → 原始 bars 坐标
    // 同时过滤掉不在目标区间 [from, to) 内的结果
    auto adjustAndMerge = [&](const QVector<PatternResult>& src) {
        for (const auto& r : src) {
            // 坐标变换: workBars 索引 → bars 原始索引
            int realStart = r.startBar + workFrom;
            int realEnd   = r.endBar   + workFrom;

            // 过滤: 形态结束索引必须在 [from, to) 内
            // (结束索引在区间外 = 形态主体不在目标区间 = 丢弃)
            if (realEnd < from || realStart >= to) continue;

            // 保留: 调整索引后加入结果集
            PatternResult adjusted = r;
            adjusted.startBar = realStart;
            adjusted.endBar   = realEnd;
            results.append(adjusted);
        }
    };

    adjustAndMerge(singles);
    adjustAndMerge(doubles);
    adjustAndMerge(triples);

    return results;
}

// scanByType: 按形态类型过滤扫描
// 内部先做全量扫描，再按 type 过滤
// 适合查阅某特定形态在全量数据中的分布
QVector<PatternResult> CandlestickPatterns::scanByType(const QVector<Bar>& bars,
                                                        PatternType type) {
    QVector<PatternResult> all = scan(bars);
    QVector<PatternResult> filtered;
    for (const auto& r : all) {
        if (r.type == type) {
            filtered.append(r);
        }
    }
    return filtered;
}

} // namespace csp
