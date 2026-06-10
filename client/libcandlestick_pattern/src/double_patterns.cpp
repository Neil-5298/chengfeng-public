// ================================================================
// 模块: double_patterns.cpp — 双线蜡烛图形态识别 (8种)
//
// 参考: 丁圣元《日本蜡烛图技术》
//   第5章 "吞没形态":      看涨吞没、看跌吞没 (Bullish/Bearish Engulfing)
//   第5章 "孕线形态":      看涨孕线、看跌孕线 (Bullish/Bearish Harami)
//   第5章 "刺透形态":      刺透形态         (Piercing Line)
//   第5章 "乌云盖顶形态":  乌云盖顶         (Dark Cloud Cover)
//   第5章 "平头顶/平头底": 平头顶、平头底   (Tweezer Top/Bottom)
//
// 核心算法:
//   双线形态分析相邻两根K线的实体关系、相对位置和趋势背景。
//   每种形态定义 3-5 个布尔条件，统计命中数判定置信度。
//   核心形态条件 (形状) 为硬约束，趋势条件为软约束。
//
// 置信度计算:
//   baseConf = 0.5 + hitCount * 0.125 (线性递增，最低 0.5)
//   趋势命中有额外加成 (conf += 0.1)
//   最终 clamp 到 [0.5, 1.0]
//
// 扫描入口:
//   scanDoublePatterns() — 从 i=1 开始逐根检查所有 8 种形态
//   一根K线对可匹配多种形态 (如吞没+平头)
// ================================================================
#include "pattern_types.h"
#include "body_metrics.h"
#include "candlestick_pattern.h"
#include <QVector>
#include <cmath>

namespace csp {
namespace {

// ── 工具函数: 构造 PatternResult ──────────────────────────────

// 构造双线形态的 PatternResult (startIdx 为前一根K线索引)
// startIdx: 前一根K线在 bars 中的索引
// endBar 自动设为 startIdx+1 (双线形态跨度=2)
// conf 会被 clamp 到 [0.5, 1.0]
static inline PatternResult makeResult(PatternType type, int startIdx,
                                        double conf, const QString& detail, int dir) {
    PatternResult r;
    r.type       = type;
    r.startBar   = startIdx;
    r.endBar     = startIdx + 1;  // 双线形态: 跨度固定为 2 根K线
    r.confidence = std::clamp(conf, 0.5, 1.0);
    r.detail     = detail;
    r.direction  = dir;
    r.label      = CandlestickPatterns::patternName(type);
    return r;
}

// ================================================================
// 1. 看涨吞没 (Bullish Engulfing)
//
// 形态特征: ┌─ 前根阴线 ┐  ┌─ 后根阳线 ┐
//            │ 实体↓     │  │  实体↑    │ ← 完全包裹前实体
//            └───────────┘  │           │
//                           └───────────┘
//
// 判断条件 (4项):
//   ① 前阴线 isBearish(prev) && 后阳线 isBullish(curr)
//   ② 阳线实体完全包裹阴线实体:
//       curr.close >= prev.open  (后收 >= 前开) 且
//       curr.open  <= prev.close (后开 <= 前收)
//   ③ 前序处于下跌趋势 (回溯5根)
//   ④ 阳线实体至少比阴线大 10% (增强信号可靠性)
//
// 市场心理:
//   空方曾主导市场→买方强力反击收复全部失地并超过前日开盘
//   → 底部反转信号明确。实体越大、趋势越明显，信号越可靠。
// ================================================================
static bool isBullishEngulfing(const QVector<Bar>& bars, int i,
                                PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1]; // 前根 (应为阴线)
    const Bar& curr = bars[i];     // 当前根 (应为阳线)

    // 条件①: 方向 — 前阴后阳 (硬约束)
    bool cond1 = isBearish(prev) && isBullish(curr);
    // 条件②: 包裹关系 — 阳线实体完全覆盖阴线实体 (硬约束)
    //         后收价 ≥ 前开价 (上方覆盖) 且 后开价 ≤ 前收价 (下方覆盖)
    bool cond2 = curr.close >= prev.open && curr.open <= prev.close;
    // 条件③: 趋势背景 — 前序下跌趋势 (软约束)
    bool cond3 = isPriorDowntrend(bars, i, 5);
    // 条件④: 实体强度 — 阳线实体至少比阴线大10% (避免弱吞没)
    double bodyPrev = realBody(prev);
    double bodyCurr = realBody(curr);
    bool cond4 = (bodyCurr >= bodyPrev * 1.1);

    // 命中计数: 至少3项满足，且形状条件①+②缺一不可
    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond1 || !cond2) return false; // 核心形态条件必须满足

    // 置信度: 基础 0.5，每命中一项 +0.125，趋势有额外 +0.1
    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (cond3) conf += 0.1;
    conf = std::min(conf, 1.0);

    out = makeResult(PatternType::BULLISH_ENGULFING, i - 1, conf,
        QString("看涨吞没: 阴线被阳线完全包裹, 前序下跌, 底部反转信号")
            .arg(bodyCurr / std::max(bodyPrev, 1e-12)),
        1); // direction=1 看涨
    return true;
}

// ================================================================
// 2. 看跌吞没 (Bearish Engulfing)
//
// 形态特征: ┌─ 前根阳线 ┐  ┌─ 后根阴线 ┐
//            │           │  │  实体↓    │ ← 完全包裹前实体 (阴包阳)
//            │  实体↑    │  │           │
//            └───────────┘  └───────────┘
//
// 判断条件 (4项):
//   ① 前阳线 isBullish(prev) && 后阴线 isBearish(curr)
//   ② 阴线实体完全包裹阳线实体:
//       curr.open  >= prev.close (后开≥前收，即高开低走完全覆盖)
//       且 curr.close <= prev.open  (后收≤前开)
//   ③ 前序处于上涨趋势
//   ④ 阴线实体至少比阳线大 10%
//
// 市场心理:
//   多方曾主导→空方强力打压，开盘推高后一路下砸，吞噬全部涨幅
//   → 顶部反转信号明确，尤其在高位横盘后出现更危险。
//   (吞没形态是可靠性最高的双线反转信号之一)
// ================================================================
static bool isBearishEngulfing(const QVector<Bar>& bars, int i,
                                PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    bool cond1 = isBullish(prev) && isBearish(curr);
    // 阴线开≥前阳收 AND 阴线收≤前阳开 → 完全包裹
    bool cond2 = curr.open >= prev.close && curr.close <= prev.open;
    bool cond3 = isPriorUptrend(bars, i, 5);
    double bodyPrev = realBody(prev);
    double bodyCurr = realBody(curr);
    bool cond4 = (bodyCurr >= bodyPrev * 1.1);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond1 || !cond2) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (cond3) conf += 0.1;
    conf = std::min(conf, 1.0);

    out = makeResult(PatternType::BEARISH_ENGULFING, i - 1, conf,
        "看跌吞没: 阳线被阴线完全包裹, 前序上涨, 顶部反转信号",
        -1); // direction=-1 看跌
    return true;
}

// ================================================================
// 3. 看涨孕线 (Bullish Harami)
//
// 形态特征: ┌─ 前根长阴线 (母体) ┐
//            │                     │
//            │  ┌─ 后根小阳 ─┐     │ ← 被完全内含
//            │  └────────────┘     │
//            └─────────────────────┘
//
// 判断条件 (4项):
//   ① 前阴线 isBearish(prev) && 后阳线 isBullish(curr)
//   ② 后实体完全内含于前实体 (Harami): currHigh <= prevHigh && currLow >= prevLow
//   ③ 前序下跌趋势
//   ④ 前线实体有一定长度 (≥近5根均值的60%，确保"母体"足够大)
//
// 市场心理:
//   长阴线释放空方力量 → 次日小阳线内含不动，说明卖盘枯竭
//   → 买方开始试探，但尚未完全接管 (需后续确认)
//   → 孕线是早期反转预警，不如吞没信号强烈
// ================================================================
static bool isBullishHarami(const QVector<Bar>& bars, int i,
                             PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    // 条件①: 方向 — 前阴后阳
    bool cond1 = isBearish(prev) && isBullish(curr);
    if (!cond1) return false; // 方向不对直接排除

    // 实体边界计算 (open与close中的较大/较小值)
    double prevHigh = std::max(prev.open, prev.close); // 前实体上边界
    double prevLow  = std::min(prev.open, prev.close); // 前实体下边界
    double currHigh = std::max(curr.open, curr.close); // 后实体上边界
    double currLow  = std::min(curr.open, curr.close); // 后实体下边界

    // 条件②: 内含关系 — 后实体边界全部在前实体边界之内
    bool cond2 = (currHigh <= prevHigh && currLow >= prevLow);
    // 条件③: 趋势背景
    bool cond3 = isPriorDowntrend(bars, i, 5);
    // 条件④: 前实体需有足够长度 (≥近5根K线平均实体的60%)
    double prevBody = realBody(prev);
    double avgB = avgBody(bars, i, 5);
    bool cond4 = (prevBody >= avgB * 0.6);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond2) return false; // 内含关系是硬约束

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (cond3) conf += 0.1;
    conf = std::min(conf, 1.0);

    out = makeResult(PatternType::BULLISH_HARAMI, i - 1, conf,
        "看涨孕线: 长阴内含小阳, 下跌动能衰竭, 底部反转前兆",
        1); // direction=1 看涨
    return true;
}

// ================================================================
// 4. 看跌孕线 (Bearish Harami)
//
// 形态特征: 长阳内含小阴 (与看涨孕线镜像对称)
//
// 判断条件:
//   ① 前阳后阴  ② 内含关系 (Harami)
//   ③ 前序上涨趋势  ④ 前实体足够长
//
// 市场心理: 多方在长阳线中充分释放力量 → 次日小阴线内含
//   → 买盘枯竭，空方试探 → 顶部反转前兆
// ================================================================
static bool isBearishHarami(const QVector<Bar>& bars, int i,
                             PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    bool cond1 = isBullish(prev) && isBearish(curr);
    if (!cond1) return false;

    double prevHigh = std::max(prev.open, prev.close);
    double prevLow  = std::min(prev.open, prev.close);
    double currHigh = std::max(curr.open, curr.close);
    double currLow  = std::min(curr.open, curr.close);

    bool cond2 = (currHigh <= prevHigh && currLow >= prevLow);
    bool cond3 = isPriorUptrend(bars, i, 5);
    double prevBody = realBody(prev);
    double avgB = avgBody(bars, i, 5);
    bool cond4 = (prevBody >= avgB * 0.6);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond2) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (cond3) conf += 0.1;
    conf = std::min(conf, 1.0);

    out = makeResult(PatternType::BEARISH_HARAMI, i - 1, conf,
        "看跌孕线: 长阳内含小阴, 上涨动能衰竭, 顶部反转前兆",
        -1); // direction=-1 看跌
    return true;
}

// ================================================================
// 5. 刺透形态 (Piercing Line) — 底部反转
//
// 形态特征:
//   Day 1: 长阴线 — 空方主导
//   Day 2: 阳线 — 低开(开盘<前低)→高走，收盘穿越阴线实体中点
//
// 判断条件 (5项):
//   ① 前阴后阳 (isBearish+isBullish)
//   ② 阳线开盘低于前最低价 (跳空低开进一步打压)
//   ③ 阳线收盘 > 阴线实体中点: curr.close > (prev.open+prev.close)/2
//      → 这是刺透形态区别于其他反弹的关键！
//      只回到中点以下是"待入线"，此处要求穿越中点
//   ④ 前序下跌趋势
//   ⑤ 阳线收盘 < 阴线开盘 (不是吞没，区分于看涨吞没)
//
// 市场心理:
//   阴线后空方继续压低开盘 → 买方强力反击收复过半失地
//   → 表明底部有强劲买盘支撑，下跌趋势可能逆转
//
// 参考: 丁圣元第5章第3节；注意与"看涨吞没"(完全覆盖)的区分
// ================================================================
static bool isPiercingLine(const QVector<Bar>& bars, int i,
                            PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    bool cond1 = isBearish(prev) && isBullish(curr);
    // 阳线开盘价低于前日最低价 (跳空低开)
    bool cond2 = curr.open < prev.low;
    // 阳线收盘穿越阴线实体中点 (核心条件!)
    // 公式: 阴线实体中点 = (前开 + 前收) / 2
    double prevMid = (prev.open + prev.close) / 2.0;
    bool cond3 = curr.close > prevMid; // 收盘 > 中点 = 刺透成立
    bool cond4 = isPriorDowntrend(bars, i, 5);
    // 收盘不超过阴线开盘 (否则是吞没而非刺透)
    bool cond5 = curr.close < prev.open;

    // 至少4项命中，且方向+中点穿越缺一不可
    int hit = cond1 + cond2 + cond3 + cond4 + cond5;
    if (hit < 4) return false;
    if (!cond1 || !cond3) return false;

    // 置信度采用更陡的梯度: (hit-3)*0.15，精确匹配值更高
    double conf = std::clamp(0.5 + (hit - 3) * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::PIERCING_LINE, i - 1, conf,
        QString("刺透形态: 阴线后阳线低开高走穿越中点, 底部反转")
            .arg((curr.close - prevMid) / std::max(prevMid - prev.low, 1e-12) * 100),
        1);
    return true;
}

// ================================================================
// 6. 乌云盖顶 (Dark Cloud Cover) — 顶部反转
//
// 形态特征 (与刺透形态镜像):
//   Day 1: 长阳线 — 多方主导
//   Day 2: 阴线 — 高开(开盘>前高)→低走，收盘跌破阳线实体中点
//
// 判断条件 (5项):
//   ① 前阳后阴 (isBullish+isBearish)
//   ② 阴线开盘高于前最高价 (跳空高开诱多)
//   ③ 阴线收盘 < 阳线实体中点 (跌回中点以下) — 核心条件!
//   ④ 前序上涨趋势
//   ⑤ 阴线收盘 > 阳线开盘 (不是吞没，区分于看跌吞没)
//
// 市场心理:
//   阳线后高开创出新高 → 空方强力打压至中点以下
//   → 上方抛压沉重，可能是最后的出货机会
//   → 高位出现乌云盖顶是经典的逃顶信号
// ================================================================
static bool isDarkCloudCover(const QVector<Bar>& bars, int i,
                              PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    bool cond1 = isBullish(prev) && isBearish(curr);
    // 阴线开盘高于前日最高价 (跳空高开)
    bool cond2 = curr.open > prev.high;
    // 阴线收盘跌破阳线实体中点 (核心!)
    double prevMid = (prev.open + prev.close) / 2.0;
    bool cond3 = curr.close < prevMid; // 收盘 < 中点 = 乌云盖顶成立
    bool cond4 = isPriorUptrend(bars, i, 5);
    // 收盘不低于阳线开盘 (否则是吞没)
    bool cond5 = curr.close > prev.open;

    int hit = cond1 + cond2 + cond3 + cond4 + cond5;
    if (hit < 4) return false;
    if (!cond1 || !cond3) return false;

    double conf = std::clamp(0.5 + (hit - 3) * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::DARK_CLOUD_COVER, i - 1, conf,
        "乌云盖顶: 阳线后阴线高开低走跌破中点, 顶部反转信号",
        -1);
    return true;
}

// ================================================================
// 7. 平头顶 (Tweezer Top) — 顶部阻力确认
//
// 形态特征:
//   两根K线的最高价几乎相同 (偏差极小)
//   出现在上涨趋势中，表明上行阻力强劲
//
// 判断条件 (3项):
//   ① 两根K线高点之差 ≤ 平均振幅 × 10%，或 ≤ 高点 × 0.2%
//      (允许微小的舍入误差)
//   ② 前序上涨趋势
//   ③ 实体上缘也接近 (差 ≤ 平均振幅 × 15%)
//
// 市场心理:
//   两次上冲到同一价位均被压制，价格无法突破
//   → 顶部阻力位确认，多头力量衰竭
//   → 尤其与吞没/乌云盖顶叠加时信号更可靠
// ================================================================
static bool isTweezerTop(const QVector<Bar>& bars, int i,
                          PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    // 计算两根K线的平均振幅 (用于归一化偏差)
    double avgRange = (totalRange(prev) + totalRange(curr)) / 2.0;
    // 高点偏差: 绝对值 vs 比例值 (两者任一满足即通过)
    double highDiff = std::fabs(prev.high - curr.high);
    bool cond1 = (highDiff <= avgRange * 0.1   // 偏差 ≤ 振幅10%
                  || highDiff <= prev.high * 0.002); // 或偏差 ≤ 价格0.2%
    bool cond2 = isPriorUptrend(bars, i, 5);
    // 实体上缘也需接近 (确保不仅影线齐平)
    double prevBodyHigh = std::max(prev.open, prev.close);
    double currBodyHigh = std::max(curr.open, curr.close);
    bool cond3 = std::fabs(prevBodyHigh - currBodyHigh) <= avgRange * 0.15;

    int hit = cond1 + cond2 + cond3;
    if (hit < 2) return false;
    if (!cond1) return false; // 高点相同是硬约束

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::TWEEZER_TOP, i - 1, conf,
        "平头顶: 两根K线高点相同, 前序上涨, 顶部阻力确认",
        -1);
    return true;
}

// ================================================================
// 8. 平头底 (Tweezer Bottom) — 底部支撑确认
//
// 形态特征: 两根K线最低价几乎相同，出现在下跌趋势中
//
// 判断条件 (同平头顶镜像):
//   ① 低点差 ≤ 振幅×10% 或 ≤ 低点×0.2%
//   ② 前序下跌趋势
//   ③ 实体下缘接近 (差 ≤ 振幅×15%)
//
// 市场心理:
//   两次下探到同一价位均获得支撑反弹
//   → 底部支撑位确认，空头力量衰竭
//   → 尤其与吞没/刺透叠加时信号更可靠
// ================================================================
static bool isTweezerBottom(const QVector<Bar>& bars, int i,
                             PatternResult& out) {
    if (i < 1) return false;
    const Bar& prev = bars[i - 1];
    const Bar& curr = bars[i];

    double avgRange = (totalRange(prev) + totalRange(curr)) / 2.0;
    double lowDiff = std::fabs(prev.low - curr.low);
    bool cond1 = (lowDiff <= avgRange * 0.1 || lowDiff <= prev.low * 0.002);
    bool cond2 = isPriorDowntrend(bars, i, 5);
    double prevBodyLow = std::min(prev.open, prev.close);
    double currBodyLow = std::min(curr.open, curr.close);
    bool cond3 = std::fabs(prevBodyLow - currBodyLow) <= avgRange * 0.15;

    int hit = cond1 + cond2 + cond3;
    if (hit < 2) return false;
    if (!cond1) return false;

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::TWEEZER_BOTTOM, i - 1, conf,
        "平头底: 两根K线低点相同, 前序下跌, 底部支撑确认",
        1);
    return true;
}

} // anonymous namespace

// ── 对外接口: scanDoublePatterns ───────────────────────────────

// 扫描整个 bars 数组中的所有双线形态
// 算法: 从 i=1 开始逐根检查 (双线形态需要当前+前一根K线)
//      每对K线检查全部8种形态 (可同时命中多种)
// 复杂度: O(n * 8), n=bars.size()
// 返回: 按发现顺序排列的 PatternResult 列表
QVector<PatternResult> scanDoublePatterns(const QVector<Bar>& bars) {
    QVector<PatternResult> results;
    int n = bars.size();
    if (n < 2) return results; // 不足2根K线无法判断双线形态

    // 形态检查器函数指针表 (按枚举顺序排列)
    typedef bool (*Checker)(const QVector<Bar>&, int, PatternResult&);
    static const Checker checkers[] = {
        isBullishEngulfing,
        isBearishEngulfing,
        isPiercingLine,
        isDarkCloudCover,
        isBullishHarami,
        isBearishHarami,
        isTweezerTop,
        isTweezerBottom,
    };
    static const int checkerCount = sizeof(checkers) / sizeof(checkers[0]);

    // 主扫描循环: i 从 1 开始，prev=bars[i-1], curr=bars[i]
    for (int i = 1; i < n; ++i) {
        for (int c = 0; c < checkerCount; ++c) {
            PatternResult r;
            if (checkers[c](bars, i, r)) {
                // 注意: 不 break，因为同一对K线可能同时识别为
                // 吞没形态和平头顶/底等重叠形态 (允许共存)
                results.append(r);
            }
        }
    }
    return results;
}

} // namespace csp
