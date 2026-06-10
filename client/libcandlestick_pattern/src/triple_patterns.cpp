// ================================================================
// 模块: triple_patterns.cpp — 三线及以上蜡烛图形态识别 (10种)
//
// 参考: 丁圣元《日本蜡烛图技术》
//   第6章 "星线":          启明星、黄昏星、十字启明星、十字黄昏星
//   第7章 "其他反转形态":  三白兵、三黑鸦、三内升/降、三外升/降
//
// 核心算法:
//   对每三根连续K线 (i-2, i-1, i) 分析其关系:
//     - 星线形态: 第1根趋势K线 + 第2根星线(小实体/跳空) + 第3根确认K线
//     - 三兵三鸦: 三根同向K线的实体与排列关系
//     - 内升/降:  孕线+突破或吞没+确认
//
// 每种形态定义 4-6 个布尔条件，至少命中 3-4 项才认定为形态。
// 核心形状条件为硬约束 (缺一不可)，趋势和辅助条件为软约束。
//
// 置信度计算:
//   基础 = 0.5 + (命中数 - 基命中线) * 梯度
//   三线形态比双线形态的梯度更低 (条件更多→更严格→置信度更可靠)
// ================================================================
#include "pattern_types.h"
#include "body_metrics.h"
#include "candlestick_pattern.h"
#include <QVector>
#include <cmath>

namespace csp {
namespace {

// ── 工具函数: 构造三线 PatternResult ────────────────────────

// 构造三线及以上形态的 PatternResult
// startIdx: 首根K线索引, endIdx: 末根K线索引
static inline PatternResult makeResult(PatternType type, int startIdx, int endIdx,
                                        double conf, const QString& detail, int dir) {
    PatternResult r;
    r.type       = type;
    r.startBar   = startIdx;
    r.endBar     = endIdx;
    r.confidence = std::clamp(conf, 0.5, 1.0);
    r.detail     = detail;
    r.direction  = dir;
    r.label      = CandlestickPatterns::patternName(type);
    return r;
}

// ================================================================
// 1. 启明星 (Morning Star) — 经典三线底部反转
//
// K线结构:
//   Day 1: ████ (长阴线，实体占比≥40%，下跌趋势末端)
//   Day 2:  ●   (星线，小实体/十字星，跳空低开于阴线实体下方)
//   Day 3: ████ (长阳线，实体占比≥35%，收盘收回阴线中点以上)
//
// 判断条件 (6项):
//   ① b0 为阴线且实体饱满 (bodyRatio ≥ 0.4)
//   ② b1 星线实体小 (bodyRatio ≤ 0.3，且实体 < b0 实体×50%)
//   ③ b1 实体跳空低开 (b1实体完全在 b0 实体下方)
//      → b1HighBody < b0LowBody，即星线最高实体 < 阴线最低实体
//   ④ b2 为阳线且实体饱满 (bodyRatio ≥ 0.35)
//   ⑤ b2 收盘 > b0 实体中点 (收复过半失地，确认多方接管)
//   ⑥ 前序下跌趋势 (在 i-2 位置向前回溯5根)
//
// 市场心理:
//   第1天: 空方完全主导，大阴线宣泄最后的卖压
//   第2天: 价格继续下滑但振幅缩小，星线代表"犹豫"
//           → 空方力量开始枯竭，首次出现均衡
//   第3天: 长阳线强力反弹，突破阴线中点
//           → 宣告底部形成，多方正式接管
//
// 参考: 丁圣元第6章 第1节; 三日反转是最可靠的底部信号之一
// ================================================================
static bool isMorningStar(const QVector<Bar>& bars, int i,
                           PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2]; // Day 1: 长阴线
    const Bar& b1 = bars[i - 1]; // Day 2: 星线
    const Bar& b2 = bars[i];     // Day 3: 长阳线 (确认)

    // 条件①: Day 1 阴线, 实体占比 ≥ 40% (显著的下跌动能)
    bool cond1 = isBearish(b0) && bodyRatio(b0) >= 0.4;
    // 条件②: Day 2 星线实体小 — bodyRatio ≤ 30% 且实体 < Day1实体的 50%
    double starBody = realBody(b1);
    bool cond2 = bodyRatio(b1) <= 0.3 && starBody < realBody(b0) * 0.5;
    // 条件③: 星线跳空低开 — b1 实体最高 < b0 实体最低
    double b0LowBody = std::min(b0.open, b0.close);    // 阴线实体下边界
    double b1HighBody = std::max(b1.open, b1.close);   // 星线实体上边界
    bool cond3 = b1HighBody < b0LowBody; // 缺口!
    // 条件④: Day 3 阳线实体饱满
    bool cond4 = isBullish(b2) && bodyRatio(b2) >= 0.35;
    // 条件⑤: 阳线收盘 > 阴线实体中点 (收复失地，确认反转)
    //         中点 = (b0.open + b0.close) / 2
    double b0Mid = (b0.open + b0.close) / 2.0;
    bool cond5 = b2.close > b0Mid;
    // 条件⑥: 前序下跌趋势 (在 b0 处向前回溯5根)
    bool cond6 = isPriorDowntrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5 + cond6;
    if (hit < 4) return false;
    // 核心硬约束: 必须有长阴+长阳+穿刺中点
    if (!cond1 || !cond4 || !cond5) return false;

    double conf = std::clamp(0.5 + (hit - 3) * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::MORNING_STAR, i - 2, i, conf,
        "启明星: 长阴+跳空星线+长阳, 底部三线反转, 看涨信号强",
        1); // direction=1 看涨
    return true;
}

// ================================================================
// 2. 黄昏星 (Evening Star) — 经典三线顶部反转
//
// K线结构 (启明星的镜像):
//   Day 1: ████ (长阳线)
//   Day 2:  ●   (星线，跳空高开于阳线实体上方)
//   Day 3: ████ (长阴线，收盘跌破阳线中点)
//
// 判断条件 (6项):
//   ① b0 为阳线 bodyRatio ≥ 0.4  ② b1 星线小实体 (bodyRatio ≤ 0.3)
//   ③ b1 实体跳空高开 (b1LowBody > b0HighBody)
//   ④ b2 为阴线 bodyRatio ≥ 0.35  ⑤ b2 收盘 < b0 中点
//   ⑥ 前序上涨趋势
//
// 市场心理:
//   第1天: 多方最后冲刺，长阳线 — 看似强势实为最后一搏
//   第2天: 高开但振幅缩小 — 追高意愿不足，"黄昏之星"
//   第3天: 长阴线暴跌，收复被全部吃掉 — 顶部确认
//   → 高位出现黄昏星是逃顶的经典信号
// ================================================================
static bool isEveningStar(const QVector<Bar>& bars, int i,
                           PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBullish(b0) && bodyRatio(b0) >= 0.4;
    double starBody = realBody(b1);
    bool cond2 = bodyRatio(b1) <= 0.3 && starBody < realBody(b0) * 0.5;
    // 星线实体在阳线实体上方 (跳空高开)
    double b0HighBody = std::max(b0.open, b0.close);
    double b1LowBody = std::min(b1.open, b1.close);
    bool cond3 = b1LowBody > b0HighBody; // 缺口!
    bool cond4 = isBearish(b2) && bodyRatio(b2) >= 0.35;
    double b0Mid = (b0.open + b0.close) / 2.0;
    bool cond5 = b2.close < b0Mid; // 跌破中点
    bool cond6 = isPriorUptrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5 + cond6;
    if (hit < 4) return false;
    if (!cond1 || !cond4 || !cond5) return false;

    double conf = std::clamp(0.5 + (hit - 3) * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::EVENING_STAR, i - 2, i, conf,
        "黄昏星: 长阳+跳空星线+长阴, 顶部三线反转, 看跌信号强",
        -1);
    return true;
}

// ================================================================
// 3. 十字启明星 (Morning Doji Star) — 启明星增强版
//
// 与启明星唯一区别: Day 2 的星线为严格十字星 (bodyRatio ≤ 0.05)
// → 十字星比普通星线代表更彻底的"不确定"，信号强度翻倍
//
// 判断条件 (6项):
//   ① b0 阴线 bodyRatio ≥ 0.35  ② b1 bodyRatio ≤ 0.05 (十字星!)
//   ③ b1 最低价 < b0 实体最低 (有向下跳空)  ④ b2 阳线 bodyRatio ≥ 0.35
//   ⑤ b2 收盘 > b0 中点  ⑥ 前序下跌趋势
//
// 日文专称: "明けの明星" (曙光的明星)，是最被推崇的看涨信号
// ================================================================
static bool isMorningDojiStar(const QVector<Bar>& bars, int i,
                               PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBearish(b0) && bodyRatio(b0) >= 0.35;
    // 关键区别: bodyRatio ≤ 5% — 标准十字星
    bool cond2 = bodyRatio(b1) <= 0.05; // ⚡ 十字星强化条件
    // 跳空判断: 十字星最低价 < 阴线实体最低 (有向下缺口)
    double b0LowBody = std::min(b0.open, b0.close);
    double b1Low = b1.low;
    bool cond3 = b1Low < b0LowBody;
    bool cond4 = isBullish(b2) && bodyRatio(b2) >= 0.35;
    double b0Mid = (b0.open + b0.close) / 2.0;
    bool cond5 = b2.close > b0Mid;
    bool cond6 = isPriorDowntrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5 + cond6;
    if (hit < 4) return false;
    // 十字星条件也是硬约束 (否则退化为普通启明星)
    if (!cond1 || !cond2 || !cond4 || !cond5) return false;

    // 基础置信度略高于普通启明星 (0.55 vs 0.5)
    double conf = std::clamp(0.55 + (hit - 3) * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::MORNING_DOJI_STAR, i - 2, i, conf,
        "十字启明星: 长阴+十字星+长阳, 启明星增强版, 底部信号极强",
        1);
    return true;
}

// ================================================================
// 4. 十字黄昏星 (Evening Doji Star) — 黄昏星增强版
//
// Day 2 星线为十字星 (bodyRatio ≤ 0.05)，信号强度加倍
// 日文: "宵の明星" (黄昏之星)，最被推崇的看跌信号
// ================================================================
static bool isEveningDojiStar(const QVector<Bar>& bars, int i,
                               PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBullish(b0) && bodyRatio(b0) >= 0.35;
    bool cond2 = bodyRatio(b1) <= 0.05; // 十字星
    // 跳空: 十字星最高 > 阳线实体最高
    double b0HighBody = std::max(b0.open, b0.close);
    bool cond3 = b1.high > b0HighBody;
    bool cond4 = isBearish(b2) && bodyRatio(b2) >= 0.35;
    double b0Mid = (b0.open + b0.close) / 2.0;
    bool cond5 = b2.close < b0Mid;
    bool cond6 = isPriorUptrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5 + cond6;
    if (hit < 4) return false;
    if (!cond1 || !cond2 || !cond4 || !cond5) return false;

    double conf = std::clamp(0.55 + (hit - 3) * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::EVENING_DOJI_STAR, i - 2, i, conf,
        "十字黄昏星: 长阳+十字星+长阴, 黄昏星增强版, 顶部信号极强",
        -1);
    return true;
}

// ================================================================
// 5. 三白兵 (Three White Soldiers) — 强势上涨中继
//
// K线结构:
//   Day 1: ████ (阳线1, 实体≥40%)
//   Day 2:  ████ (阳线2, 实体≥30%, 开在前实体内部, 收>前收)
//   Day 3:   ████ (阳线3, 实体≥30%, 开在前实体内部, 收>前收)
//
// 判断条件 (5项):
//   ① 三根皆为阳线
//   ② 收盘价依次递增: b2.close > b1.close > b0.close
//   ③ 开盘价在前实体内部 (稳健上攻的标志):
//       b1.open ∈ (b0.open, b0.close)
//       b2.open ∈ (b1.open, b1.close)
//   ④ 实体比例饱满: b0≥40%, b1≥30%, b2≥30%
//   ⑤ 上影线短 (多方控盘，没有抛压): upperShadow(b2) ≤ realBody(b2)×30%
//
// 市场心理:
//   连续三日稳步递增的阳线，每日开盘在前日实体内部
//   → 买方"步步为营"推进，不急不躁
//   → 极稳健的上涨结构，常常是主升浪的标志
//
// 注意: 与"前进三白兵"(跳空高开)有所区别，此处要求稳健递进
// ================================================================
static bool isThreeWhiteSoldiers(const QVector<Bar>& bars, int i,
                                  PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    // 条件①: 三根皆为阳线 (硬约束)
    bool cond1 = isBullish(b0) && isBullish(b1) && isBullish(b2);
    if (!cond1) return false;

    // 条件②: 收盘价依次递增 (阶梯式上涨)
    bool cond2 = (b2.close > b1.close) && (b1.close > b0.close);
    // 条件③: 每根开盘价在前一根实体内部 (稳健特征)
    //         b1 开在 b0 实体区间内: b1.open > b0.open && b1.open < b0.close
    //         b2 开在 b1 实体区间内: b2.open > b1.open && b2.open < b1.close
    bool cond3a = (b1.open > b0.open && b1.open < b0.close);
    bool cond3b = (b2.open > b1.open && b2.open < b1.close);
    bool cond3 = cond3a && cond3b;
    // 条件④: 实体饱满 (每根都显著)
    bool cond4 = (bodyRatio(b0) >= 0.4 && bodyRatio(b1) >= 0.3 && bodyRatio(b2) >= 0.3);
    // 条件⑤: 最后一日上影短 (无抛压)
    bool cond5 = (upperShadow(b2) <= realBody(b2) * 0.3);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5;
    if (hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::THREE_WHITE_SOLDIERS, i - 2, i, conf,
        "三白兵: 三根递增阳线, 实体饱满, 强势上涨中继",
        1);
    return true;
}

// ================================================================
// 6. 三黑鸦 (Three Black Crows) — 强势下跌中继
//
// 三白兵的镜像: 三根收盘递减、开盘在前实体内的饱满阴线
// → 空方"步步为营"打压，极稳健的下跌结构
//
// 判断条件 (5项):
//   ① 三根阴线  ② 收盘递减  ③ 开盘在前实体内部
//   ④ 实体饱满  ⑤ 最后下影短
// ================================================================
static bool isThreeBlackCrows(const QVector<Bar>& bars, int i,
                               PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBearish(b0) && isBearish(b1) && isBearish(b2);
    if (!cond1) return false;

    bool cond2 = (b2.close < b1.close) && (b1.close < b0.close);
    // 阴线开盘在前实体内部: b1.open < b0.open && b1.open > b0.close
    //                         (阴线开盘在前阴的实体区间内)
    bool cond3a = (b1.open < b0.open && b1.open > b0.close);
    bool cond3b = (b2.open < b1.open && b2.open > b1.close);
    bool cond3 = cond3a && cond3b;
    bool cond4 = (bodyRatio(b0) >= 0.4 && bodyRatio(b1) >= 0.3 && bodyRatio(b2) >= 0.3);
    // 下影短: 空方无抵抗
    bool cond5 = (lowerShadow(b2) <= realBody(b2) * 0.3);

    int hit = cond1 + cond2 + cond3 + cond4 + cond5;
    if (hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.12, 0.5, 1.0);

    out = makeResult(PatternType::THREE_BLACK_CROWS, i - 2, i, conf,
        "三黑鸦: 三根递减阴线, 实体饱满, 强势下跌中继",
        -1);
    return true;
}

// ================================================================
// 7. 三内升 (Three Inside Up) — 孕线突破底部反转
//
// K线结构:
//   Day 1: ████ (阴线)
//   Day 2:  ██  (阳孕线 — 内含于前实体)
//   Day 3:   ████ (阳线突破 — 收盘 > Day1 最高价)
//
// 判断条件 (4项):
//   ① b0 阴线  ② b1 阳线且内含于 b0 (Harami)
//   ③ b2 阳线且收盘 > b0.high (突破最高点，确认反转)
//   ④ 前序下跌趋势
//
// 市场心理:
//   下跌 → 孕线(卖盘枯竭) → 突破确认(跌破被反转)
//   → 三步确认的反转结构，可靠性高
//
// 参考: 丁圣元第7章 "向上跳空二法"的变体
// ================================================================
static bool isThreeInsideUp(const QVector<Bar>& bars, int i,
                             PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2]; // Day 1: 阴线 (趋势延续)
    const Bar& b1 = bars[i - 1]; // Day 2: 孕线 (反转信号)
    const Bar& b2 = bars[i];     // Day 3: 突破 (确认)

    bool cond1 = isBearish(b0);
    // b1 阳线且内含于 b0 — 看涨孕线形成
    bool cond2 = isBullish(b1) && isHarami(b0, b1);
    // b2 阳线且收盘突破 b0 的最高价 — 宣告空方防线失守
    bool cond3 = isBullish(b2) && b2.close > b0.high;
    bool cond4 = isPriorDowntrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    // 核心形态条件缺一不可
    if (!cond1 || !cond2 || !cond3) return false;

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::THREE_INSIDE_UP, i - 2, i, conf,
        "三内升: 阴线+孕阳+突破阳线, 底部反转确认",
        1);
    return true;
}

// ================================================================
// 8. 三内降 (Three Inside Down) — 孕线跌破顶部反转
//
// K线结构 (三内升镜像):
//   阳线 → 阴孕线 → 阴线跌破 b0.low
//
// 判断条件:
//   ① b0 阳线  ② b1 阴线内含于 b0
//   ③ b2 阴线收盘 < b0.low  ④ 前序上涨趋势
//
// 市场心理: 上涨→孕线(买盘枯竭)→跌破确认
// ================================================================
static bool isThreeInsideDown(const QVector<Bar>& bars, int i,
                               PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBullish(b0);
    bool cond2 = isBearish(b1) && isHarami(b0, b1);
    bool cond3 = isBearish(b2) && b2.close < b0.low; // 跌破最低
    bool cond4 = isPriorUptrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond1 || !cond2 || !cond3) return false;

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::THREE_INSIDE_DOWN, i - 2, i, conf,
        "三内降: 阳线+孕阴+跌破阴线, 顶部反转确认",
        -1);
    return true;
}

// ================================================================
// 9. 三外升 (Three Outside Up) — 吞没突破底部反转
//
// K线结构:
//   Day 1: ████ (阴线)
//   Day 2:  ██████ (看涨吞没阴线的阳线)
//   Day 3:    ████ (阳线闭收 > Day2 收盘，继续上行)
//
// 判断条件 (4项):
//   ① b0 阴线  ② b1 阳线且吞没 b0 (isEngulfing bullish)
//   ③ b2 阳线且收盘 > b1.close (继续上涨确认)
//   ④ 前序下跌趋势
//
// 市场心理:
//   下跌 → 吞没(强势反转) → 继续上行(趋势确认成立)
//   → 比三内升信号更强(第2日直接吞没而非孕线)
//
// 参考: 丁圣元第7章 "三外部形态" (简称三外升)
// ================================================================
static bool isThreeOutsideUp(const QVector<Bar>& bars, int i,
                              PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBearish(b0);
    // b1 阳线且吞没 b0 (看涨吞没)
    bool cond2 = isBullish(b1) && isEngulfing(b0, b1, true);
    // b2 阳线收盘 > b1 收盘 (延续上涨)
    bool cond3 = isBullish(b2) && b2.close > b1.close;
    bool cond4 = isPriorDowntrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond1 || !cond2 || !cond3) return false;

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::THREE_OUTSIDE_UP, i - 2, i, conf,
        "三外升: 阴线+看涨吞没+确认阳线, 底部反转加强",
        1);
    return true;
}

// ================================================================
// 10. 三外降 (Three Outside Down) — 吞没跌破顶部反转
//
// K线结构 (三外升镜像):
//   阳线 → 看跌吞没 → 阴线继续下跌
//
// 判断条件:
//   ① b0 阳线  ② b1 阴线吞没 b0 (看跌吞没)
//   ③ b2 阴线收盘 < b1.close (延续下跌)  ④ 前序上涨趋势
//
// 市场心理: 上涨→强力吞没→继续下跌 = 顶部确认
// ================================================================
static bool isThreeOutsideDown(const QVector<Bar>& bars, int i,
                                PatternResult& out) {
    if (i < 2) return false;
    const Bar& b0 = bars[i - 2];
    const Bar& b1 = bars[i - 1];
    const Bar& b2 = bars[i];

    bool cond1 = isBullish(b0);
    bool cond2 = isBearish(b1) && isEngulfing(b0, b1, false);
    bool cond3 = isBearish(b2) && b2.close < b1.close;
    bool cond4 = isPriorUptrend(bars, i - 2, 5);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond1 || !cond2 || !cond3) return false;

    double conf = std::clamp(0.5 + hit * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::THREE_OUTSIDE_DOWN, i - 2, i, conf,
        "三外降: 阳线+看跌吞没+确认阴线, 顶部反转加强",
        -1);
    return true;
}

} // anonymous namespace

// ── 对外接口: scanTriplePatterns ───────────────────────────────

// 扫描整个 bars 数组中的所有三线及以上形态
//
// 算法:
//   - 从 i=2 开始逐组检查 (三线形态需要当前+前2根K线)
//   - 每三根K线检查全部10种形态
//   - 三根K线可同时匹配多种形态 (如启明星+三外升可能重叠)
//
// 复杂度: O(n * 10), n=bars.size()
QVector<PatternResult> scanTriplePatterns(const QVector<Bar>& bars) {
    QVector<PatternResult> results;
    int n = bars.size();

    // 形态检查器函数指针表 (10种三线及以上形态)
    typedef bool (*Checker)(const QVector<Bar>&, int, PatternResult&);
    static const Checker checkers[] = {
        isMorningStar,       // 启明星
        isEveningStar,       // 黄昏星
        isMorningDojiStar,   // 十字启明星
        isEveningDojiStar,   // 十字黄昏星
        isThreeWhiteSoldiers,// 三白兵
        isThreeBlackCrows,   // 三黑鸦
        isThreeInsideUp,     // 三内升
        isThreeInsideDown,   // 三内降
        isThreeOutsideUp,    // 三外升
        isThreeOutsideDown,  // 三外降
    };
    static const int checkerCount = sizeof(checkers) / sizeof(checkers[0]);

    // 主扫描循环: i 从 2 开始 (b0=bars[i-2], b1=bars[i-1], b2=bars[i])
    for (int i = 2; i < n; ++i) {
        for (int c = 0; c < checkerCount; ++c) {
            PatternResult r;
            if (checkers[c](bars, i, r)) {
                results.append(r);
                // 不 break: 同一组K线可匹配多种三线形态
                // 如可能同时满足启明星+三外升
            }
        }
    }
    return results;
}

} // namespace csp
