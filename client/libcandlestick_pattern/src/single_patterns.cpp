// ================================================================
// 模块: single_patterns.cpp — 单线蜡烛图形态识别 (8种)
//
// 参考: 丁圣元《日本蜡烛图技术》
//   第4章 "反转形态":      锤子线、上吊线、流星线、倒锤子
//   第8章 "神奇的十字线":  普通十字星、长腿十字星、墓碑十字、蜻蜓十字
//
// 单线形态核心逻辑:
//   仅凭一根K线的实体/影线比例和相对位置，
//   结合前序趋势方向 (回溯5根K线) 即可判断形态。
//   对每根K线的计算复杂度 O(1)。
//
// 识别流程:
//   对每根 K 线 (i=0..n-1):
//     1. 计算基础指标: body, upper, lower, range, bodyRatio, bodyPosition
//     2. 判断前序趋势: isPriorDowntrend / isPriorUptrend
//     3. 按优先级依次匹配各形态 (十字星变体优先于普通十字星)
//
// 注意: 一根K线最多识别为一种单线形态 (通过检查和 break 保证)
//       检查顺序: 特殊十字星 → 普通十字星 → 锤子/上吊/流星/倒锤
//       这样确保长腿十字不会被误判为普通十字星
//
// 置信度策略:
//   基础 = 0.5 + 命中条件数 * 0.125
//   趋势不满足时扣减 0.15 (趋势是单线形态的核心前置!)
//   最终 clamp 到 [0.5, 1.0]
// ================================================================
#include "pattern_types.h"
#include "body_metrics.h"
#include "candlestick_pattern.h"
#include <QVector>
#include <cmath>

namespace csp {
namespace {

// ── 工具函数: 构造单线 PatternResult ────────────────────────

// 构造单线形态的 PatternResult (单线 startBar==endBar==idx)
// conf 自动 clamp 到 [0.5, 1.0]
static PatternResult makeResult(PatternType type, int idx,
                                 double conf, const QString& detail, int dir) {
    PatternResult r;
    r.type       = type;
    r.startBar   = idx;
    r.endBar     = idx;   // 单线形态: 起始与结束索引相同
    r.confidence = std::clamp(conf, 0.5, 1.0);
    r.detail     = detail;
    r.direction  = dir;
    r.label      = CandlestickPatterns::patternName(type);
    return r;
}

// ================================================================
// 1. 锤子线 (Hammer) — 底部看涨反转
//
// K线特征:
//   ┊ ╔═══╗ ← 小实体，位于K线顶部 (bodyPosition >= 0.67)
//   ┊ ╚═══╝
//   ┊   │   ← 下影线极长 (>= 实体×2 或 >= 振幅×50%)
//   ┊   │
//   ┊   │
//   ┊ 低点
//
// 判断条件 (4项):
//   ① 下影线 >= 实体×2 (有实体时) 或 >= 振幅×50% (无实体时如十字星)
//   ② 实体位于顶部1/3区域 (bodyPosition >= 0.67)
//   ③ 前序处于下跌趋势中 (核心前置条件)
//   ④ 上影线极短 (<= 实体×50% 或 <= 振幅×10%)
//
// 市场心理:
//   下跌过程中，空方将价格大幅压低
//   → 多方突然强力反击，将价格拉回开盘附近
//   → 长下影线 = 空方打压被买方完全吸收
//   → 表明底部支撑强劲，下跌可能终结
//
// 注意: 若前序非下跌，可能是"探底回抽"而非反转信号
//       下影越长、实体越小、趋势越明显，信号越可靠
// ================================================================
static bool isHammer(const QVector<Bar>& bars, int i,
                     PatternResult& out) {
    const Bar& bar = bars[i];
    double body   = realBody(bar);     // 实体长度
    double lower  = lowerShadow(bar);  // 下影线长度
    double upper  = upperShadow(bar);  // 上影线长度
    double range  = totalRange(bar);   // 总振幅
    if (range < 1e-12) return false;  // 一字板不判定为锤子线

    // 条件①: 下影显著长 — 若实体>0则下影≥实体2倍，否则下影≥振幅50%
    bool cond1 = (body > 0) ? (lower >= body * 2.0) : (lower >= range * 0.5);
    // 条件②: 实体在顶部 — bodyPosition 在 [0.67, 1.0] 区间
    //         bodyPosition = (实体中点 - low) / totalRange
    double pos = bodyPosition(bar);
    bool cond2 = (pos >= 0.67);
    // 条件③: 前序下跌趋势 — 回溯5根K线
    bool cond3 = isPriorDowntrend(bars, i, 5);
    // 条件④: 上影短 — 上部没有抛压 ("锤子真身")
    bool cond4 = (upper <= body * 0.5 || upper <= range * 0.1);

    // 命中统计: 至少3项满足，若趋势不满足则需要4项才行
    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond3 && hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (!cond3) conf -= 0.15; // 无趋势背景则置信度降低

    out = makeResult(PatternType::HAMMER, i, conf,
        QString("锤子线: 下影长%1, 实体在顶部%2%%, 前序下跌趋势, 看涨反转信号")
            .arg(QString::number(lower / body, 'f', 1) + "倍实体")
            .arg(QString::number(pos * 100, 'f', 0)),
        1); // direction=1 看涨
    return true;
}

// ================================================================
// 2. 上吊线 (Hanging Man) — 顶部看跌反转预警
//
// 形态与锤子线完全相同: 小实体在顶部 + 长下影
// 唯一区别: 前序为上涨趋势 (而非下跌)
//
// 判断条件 (4项): 同锤子线，但趋势方向相反
//   ① 下影 ≥ 实体×2  ② 实体在顶部1/3
//   ③ 前序上涨趋势 (isPriorUptrend)  ④ 上影短
//
// 市场心理:
//   上涨途中突然出现长下影线
//   → 盘中空方曾大幅打压（虽然被拉回，但这是一个警报）
//   → "绞刑架上的交易者" — 多头在高位被套
//   → 次日若低开或阴线确认，反转概率大增
//
// 重要: 上吊线本身只是预警，需要次日K线确认(收盘低于上吊实体)
//       但本库仅做形态识别，确认由交易策略层负责
// ================================================================
static bool isHangingMan(const QVector<Bar>& bars, int i,
                          PatternResult& out) {
    const Bar& bar = bars[i];
    double body   = realBody(bar);
    double lower  = lowerShadow(bar);
    double upper  = upperShadow(bar);
    double range  = totalRange(bar);
    if (range < 1e-12) return false;

    bool cond1 = (body > 0) ? (lower >= body * 2.0) : (lower >= range * 0.5);
    double pos = bodyPosition(bar);
    bool cond2 = (pos >= 0.67);
    // 核心区别: 前序上涨趋势 (锤子线是下跌)
    bool cond3 = isPriorUptrend(bars, i, 5);
    bool cond4 = (upper <= body * 0.5 || upper <= range * 0.1);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond3 && hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (!cond3) conf -= 0.15;

    out = makeResult(PatternType::HANGING_MAN, i, conf,
        QString("上吊线: 上涨趋势中长下影, 实体在顶部, 看跌反转预警")
            .arg(lower / body),
        -1); // direction=-1 看跌
    return true;
}

// ================================================================
// 3. 流星线 (Shooting Star) — 顶部看跌反转
//
// K线特征 (与锤子线镜像):
//   ┊ 高点
//   ┊   │   ← 上影线极长 (>= 实体×2)
//   ┊   │
//   ┊ ╔═══╗ ← 小实体，位于K线底部 (bodyPosition <= 0.33)
//   ┊ ╚═══╝
//
// 判断条件 (4项):
//   ① 上影线 >= 实体×2  ② 实体在底部1/3
//   ③ 前序上涨趋势  ④ 下影极短
//
// 市场心理:
//   上涨过程中，多方继续推高创出新高
//   → 空方强力反击，价格被砸回开盘附近 (上影线部分)
//   → 上方抛压沉重，上涨动能衰竭
//   → "流星陨落"，顶部反转信号
// ================================================================
static bool isShootingStar(const QVector<Bar>& bars, int i,
                            PatternResult& out) {
    const Bar& bar = bars[i];
    double body   = realBody(bar);
    double upper  = upperShadow(bar);
    double lower  = lowerShadow(bar);
    double range  = totalRange(bar);
    if (range < 1e-12) return false;

    // 条件①: 上影线极长
    bool cond1 = (body > 0) ? (upper >= body * 2.0) : (upper >= range * 0.5);
    // 条件②: 实体在底部 (bodyPosition <= 0.33)
    double pos = bodyPosition(bar);
    bool cond2 = (pos <= 0.33);
    // 条件③: 前序上涨趋势
    bool cond3 = isPriorUptrend(bars, i, 5);
    // 条件④: 下影线短 (不能是上吊线)
    bool cond4 = (lower <= body * 0.5 || lower <= range * 0.1);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond3 && hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (!cond3) conf -= 0.15;

    out = makeResult(PatternType::SHOOTING_STAR, i, conf,
        QString("流星线: 上影长%1倍实体, 实体在底部, 前序上涨, 看跌反转")
            .arg(QString::number(body > 0 ? upper / body : 0, 'f', 1)),
        -1);
    return true;
}

// ================================================================
// 4. 倒锤子 (Inverted Hammer) — 底部看涨反转 (待确认)
//
// 形态与流星线完全相同: 小实体在底部 + 长上影
// 唯一区别: 前序为下跌趋势 (而非上涨)
// 是流星线在底部的镜像形态
//
// 判断条件: 同流星线，但趋势为下跌
//   ① 上影 ≥ 实体×2  ② 实体在底部1/3
//   ③ 前序下跌趋势  ④ 下影短
//
// 市场心理:
//   下跌中空方一度继续压低价格
//   → 多方强力反击推高 (形成长上影)，虽未守住高位
//   → 已显示买方意愿增强，空头力量衰减
//   → "倒过来看就是锤子" — 需次日阳线确认
// ================================================================
static bool isInvertedHammer(const QVector<Bar>& bars, int i,
                              PatternResult& out) {
    const Bar& bar = bars[i];
    double body   = realBody(bar);
    double upper  = upperShadow(bar);
    double lower  = lowerShadow(bar);
    double range  = totalRange(bar);
    if (range < 1e-12) return false;

    bool cond1 = (body > 0) ? (upper >= body * 2.0) : (upper >= range * 0.5);
    double pos = bodyPosition(bar);
    bool cond2 = (pos <= 0.33);
    bool cond3 = isPriorDowntrend(bars, i, 5); // 核心区别: 下跌趋势
    bool cond4 = (lower <= body * 0.5 || lower <= range * 0.1);

    int hit = cond1 + cond2 + cond3 + cond4;
    if (hit < 3) return false;
    if (!cond3 && hit < 4) return false;

    double conf = std::clamp(0.5 + hit * 0.125, 0.5, 1.0);
    if (!cond3) conf -= 0.15;

    out = makeResult(PatternType::INVERTED_HAMMER, i, conf,
        "倒锤子: 下跌中上影长实体在底部, 买方反击信号, 看涨反转待确认",
        1); // direction=1 看涨
    return true;
}

// ================================================================
// 5. 普通十字星 (Doji) — 多空均衡信号
//
// 形态特征:
//   ┊ ── 高 ──
//   ┊    │
//   ┊ ──☆── ← 开盘 ≈ 收盘 (实体占比 ≤ 5%)
//   ┊    │
//   ┊ ── 低 ──
//
// 判断条件:
//   bodyRatio <= 0.05 (实体不超过振幅的 5%)
//   且不满足长腿/墓碑/蜻蜓十字的条件 (按检查顺序排除)
//
// 一字板特殊处理:
//   若振幅为零 (totalRange < 1e-12)，视为一字板十字星变体
//   返回最高置信度 1.0，direction=0 (中性，需次日确认)
//
// 置信度: 0.7 + (0.05 - ratio) * 5.0
//         实体越小，置信度越高: ratio=0 -> 0.95, ratio=0.05 -> 0.7
//
// 市场心理:
//   开盘与收盘几乎同价 — 全天博弈后多空打成平手
//   → 上升趋势中出现: 买方力竭 → 可能反转下跌
//   → 下跌趋势中出现: 卖方力竭 → 可能反转上涨
//   → 独立判断无方向 (direction=0)，需结合前序趋势
//
// ⚠ 检查顺序: 本函数在长腿/墓碑/蜻蜓十字之后被调用
//   确保特殊十字星优先识别，避免误判
// ================================================================
static bool isDoji(const QVector<Bar>& bars, int i,
                    PatternResult& out) {
    const Bar& bar = bars[i];
    double range = totalRange(bar);

    // 特殊: 一字板 (涨跌停/无交易)
    if (range < 1e-12) {
        out = makeResult(PatternType::DOJI, i, 1.0,
            "一字板(十字星变体): 开收同价无振幅, 极强信号",
            0); // direction=0 中性 (涨跌停方向由前序趋势决定)
        return true;
    }

    // 实体占比大于 5% 则不是十字星
    double ratio = bodyRatio(bar);
    if (ratio > 0.05) return false;

    double upper = upperShadow(bar);
    double lower = lowerShadow(bar);

    // 排除已由更具体的十字星变体识别的 K 线:
    //   - 上下影都 ≥ 振幅30% → 长腿十字星 (由 isLongLeggedDoji 处理)
    //   - 上影 ≥ 60% 且下影 ≤ 10% → 墓碑十字 (由 isGravestoneDoji 处理)
    //   - 下影 ≥ 60% 且上影 ≤ 10% → 蜻蜓十字 (由 isDragonflyDoji 处理)
    //   → 若不符合以上变体，则归为普通十字星
    if (upper >= range * 0.3 && lower >= range * 0.3) return false;
    if (upper >= range * 0.6 && lower <= range * 0.1) return false;
    if (lower >= range * 0.6 && upper <= range * 0.1) return false;

    // 置信度: 实体越小越高
    // 公式: 0.7 基础 + (0.05 - ratio) * 5.0 → [0.7, 0.95]
    double conf = std::clamp(0.7 + (0.05 - ratio) * 5.0, 0.5, 1.0);

    out = makeResult(PatternType::DOJI, i, conf,
        QString("十字星: 开收几乎同价(偏差%1%%), 多空均衡, 趋势可能反转")
            .arg(QString::number(ratio * 100, 'f', 2)),
        0); // direction=0 方向由趋势决定
    return true;
}

// ================================================================
// 6. 长腿十字星 (Long-Legged Doji) — 剧烈博弈信号
//
// 形态特征:
//   ┊ ── 高 ── ← 长上影 (≥ 振幅×30%)
//   ┊    │
//   ┊ ──☆── ← 开盘≈收盘 (实体≤5%)
//   ┊    │
//   ┊ ── 低 ── ← 长下影 (≥ 振幅×30%)
//
// 判断条件:
//   ① bodyRatio <= 0.05 (十字星)
//   ② upper >= range * 0.3 AND lower >= range * 0.3
//
// 市场心理:
//   全天价格剧烈波动，最高最低相差甚远
//   → 最终却回到起点附近
//   → 多空双方都曾占据优势但谁都无法维持
//   → 是十字星中信号最强的变体
//   → 出现在趋势末端时反转概率极高
// ================================================================
static bool isLongLeggedDoji(const QVector<Bar>& bars, int i,
                              PatternResult& out) {
    const Bar& bar = bars[i];
    double range = totalRange(bar);
    if (range < 1e-12) return false; // 一字板不在此判定

    double ratio = bodyRatio(bar);
    if (ratio > 0.05) return false;

    double upper = upperShadow(bar);
    double lower = lowerShadow(bar);

    // 核心条件: 上下影都显著长 (各占振幅 30% 以上)
    bool cond1 = (upper >= range * 0.3);
    bool cond2 = (lower >= range * 0.3);

    if (!cond1 || !cond2) return false; // 缺一不可

    double conf = std::clamp(0.6 + cond1 * 0.2 + cond2 * 0.2, 0.5, 1.0);

    out = makeResult(PatternType::LONG_LEGGED_DOJI, i, conf,
        "长腿十字星: 上下影均长, 多空白热化博弈, 反转信号极强",
        0); // direction=0 方向由前序趋势决定
    return true;
}

// ================================================================
// 7. 墓碑十字 (Gravestone Doji) — 顶部反转
//
// 形态特征:
//   ┊ ── 高 ── ← 长上影 (≥ 振幅×60%)
//   ┊    │
//   ┊    │
//   ┊ ──☆── ← 开=收=低 (无下影，下影≤振幅×10%)
//
// 判断条件:
//   ① bodyRatio <= 0.05
//   ② upper >= range * 0.6 (上影极长)
//   ③ lower <= range * 0.1 (几乎无下影)
//
// 市场心理:
//   多方一度将价格大幅推高
//   → 但空方强力打压，最终回到开盘价(即最低价)
//   → "墓碑" — 多方被埋葬在上方
//   → 顶部反转信号，上行趋势后出现尤为不妙
// ================================================================
static bool isGravestoneDoji(const QVector<Bar>& bars, int i,
                              PatternResult& out) {
    const Bar& bar = bars[i];
    double range = totalRange(bar);
    if (range < 1e-12) return false;

    double ratio = bodyRatio(bar);
    if (ratio > 0.05) return false;

    double upper = upperShadow(bar);
    double lower = lowerShadow(bar);

    bool cond1 = (upper >= range * 0.6); // 上影占振幅60%以上
    bool cond2 = (lower <= range * 0.1); // 下影极短 (或不存在)

    if (!cond1 || !cond2) return false;

    double conf = std::clamp(0.7 + cond1 * 0.15 + cond2 * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::GRAVESTONE_DOJI, i, conf,
        "墓碑十字: 上影极长无下影, 顶部反转信号, 多头力竭",
        -1); // direction=-1 看跌
    return true;
}

// ================================================================
// 8. 蜻蜓十字 (Dragonfly Doji) — 底部反转
//
// 形态特征 (墓碑十字的镜像):
//   ┊ ──☆── ← 开=收=高 (无上影，上影≤振幅×10%)
//   ┊    │
//   ┊    │
//   ┊    │   ← 长下影 (≥ 振幅×60%)
//   ┊ ── 低 ──
//
// 判断条件:
//   ① bodyRatio <= 0.05
//   ② lower >= range * 0.6 (下影极长)
//   ③ upper <= range * 0.1 (几乎无上影)
//
// 市场心理:
//   空方一度将价格大幅压低
//   → 但多方强力拉回，最终回到开盘价(即最高价)
//   → "蜻蜓点水" — 空方被打压回水底
//   → 底部反转信号，下行趋势后出现尤为有利
//   → 可视为完美锤子线 (实体为零的极端情况)
// ================================================================
static bool isDragonflyDoji(const QVector<Bar>& bars, int i,
                             PatternResult& out) {
    const Bar& bar = bars[i];
    double range = totalRange(bar);
    if (range < 1e-12) return false;

    double ratio = bodyRatio(bar);
    if (ratio > 0.05) return false;

    double upper = upperShadow(bar);
    double lower = lowerShadow(bar);

    bool cond1 = (lower >= range * 0.6); // 下影占振幅60%以上
    bool cond2 = (upper <= range * 0.1); // 上影极短

    if (!cond1 || !cond2) return false;

    double conf = std::clamp(0.7 + cond1 * 0.15 + cond2 * 0.15, 0.5, 1.0);

    out = makeResult(PatternType::DRAGONFLY_DOJI, i, conf,
        "蜻蜓十字: 下影极长无上影, 底部反转信号, 空头力竭",
        1); // direction=1 看涨
    return true;
}

} // anonymous namespace

// ── 对外接口: scanSinglePatterns ──────────────────────────────

// 扫描整个 bars 数组中的所有单线形态
//
// 算法:
//   - 逐根K线检查 (i=0..n-1)
//   - 按优先级顺序: 墓碑十字 → 蜻蜓十字 → 长腿十字星 → 普通十字星
//                    → 锤子线 → 上吊线 → 流星线 → 倒锤子
//   - 关键设计: 使用 break 确保每根K线最多识别为一种形态
//     (十字星变体优先于普通十字星，特殊十字星优先于锤子线等)
//
// 复杂度: O(n * 8), n=bars.size()
QVector<PatternResult> scanSinglePatterns(const QVector<Bar>& bars) {
    QVector<PatternResult> results;
    int n = bars.size();
    if (n < 1) return results;

    // 形态检查器函数指针表 (按优先级从高到低排列)
    typedef bool (*Checker)(const QVector<Bar>&, int, PatternResult&);
    static const Checker checkers[] = {
        isGravestoneDoji,    // 1st: 墓碑十字 (高优先级变体)
        isDragonflyDoji,     // 2nd: 蜻蜓十字
        isLongLeggedDoji,    // 3rd: 长腿十字星
        isDoji,              // 4th: 普通十字星 — 必须在变体之后!
        isHammer,            // 5th: 锤子线
        isHangingMan,        // 6th: 上吊线
        isShootingStar,      // 7th: 流星线
        isInvertedHammer,    // 8th: 倒锤子
    };
    static const int checkerCount = sizeof(checkers) / sizeof(checkers[0]);

    // 主扫描循环: 逐根K线
    for (int i = 0; i < n; ++i) {
        for (int c = 0; c < checkerCount; ++c) {
            PatternResult r;
            if (checkers[c](bars, i, r)) {
                results.append(r);
                // ⚠ 关键: 一根K线仅匹配一种单线形态
                // 通过检查顺序实现排他性:
                //   十字星变体在普通十字星之前检查
                //   十字星变体之间互斥 (墓碑/蜻蜓/长腿条件互斥)
                //   命中后立即 break，不再检查低优先级形态
                break;
            }
        }
    }
    return results;
}

} // namespace csp
