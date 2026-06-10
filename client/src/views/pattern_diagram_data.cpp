// ==== pattern_diagram_data.cpp =================================================
// 模块: 视图层 — 32 种蜡烛图形态的标准图例数据 (实现)
//
// 自 candlestick_pattern_detail_dialog.cpp 抽出 buildDiagram():
//   为每种 csp::PatternType 构造一组手工设计的 CandleDef (1~5 根),
//   OHLC 归一化坐标精心设计以体现形态特征。纯数据, 无绘制依赖。

#include "candlestick_pattern_detail_dialog.h"

// ═══════════════════════════════════════════════════════════════
// buildDiagram — 构造 32 种形态的标准图例数据
// ═══════════════════════════════════════════════════════════════

PatternDiagramData CandlestickPatternDetailDialog::buildDiagram(csp::PatternType type) {
    using CT = csp::PatternType;
    PatternDiagramData d;

    // 辅助工厂: 阳线 = 红实体填充 (close > open)
    auto bull = [](double o, double c, double h, double l) -> CandleDef {
        return {o, h, l, c, true};
    };
    // 辅助工厂: 阴线 = 绿实体填充 (close < open)
    auto bear = [](double o, double c, double h, double l) -> CandleDef {
        return {o, h, l, c, false};
    };

    switch (type) {
    // ── 单线形态 (1 根 K 线) ──
    case CT::HAMMER:
        d.title = "锤子线 — 下跌后下影极长，看涨反转";
        d.candles = { bear(0.55, 0.45, 0.60, 0.05) };  // 下影极长(0.05→0.45=40%跨度)
        d.labels  = {"锤子线"};
        break;
    case CT::HANGING_MAN:
        d.title = "上吊线 — 上涨后下影极长，看跌反转";
        d.candles = { bull(0.45, 0.55, 0.60, 0.05) };  // 与锤子线外形完全相同, 位置不同
        d.labels  = {"上吊线"};
        break;
    case CT::SHOOTING_STAR:
        d.title = "流星线 — 上涨后上影极长，看跌反转";
        d.candles = { bear(0.55, 0.45, 0.95, 0.48) };  // 上影极长(0.55→0.95)
        d.labels  = {"流星线"};
        break;
    case CT::INVERTED_HAMMER:
        d.title = "倒锤子线 — 下跌后上影极长，看涨反转";
        d.candles = { bull(0.45, 0.55, 0.95, 0.48) };  // 与流星线外形相同, 位置不同
        d.labels  = {"倒锤子"};
        break;
    case CT::SPINNING_TOP:
        d.title = "纺锤线 — 实体极小，多空均衡";
        d.candles = { bear(0.52, 0.48, 0.85, 0.15) };  // 实体仅4%, 上下影均长
        d.labels  = {"纺锤线"};
        break;
    case CT::DOJI:
        d.title = "十字星 — 开收同价，趋势可能反转";
        d.candles = { CandleDef{0.50, 0.88, 0.12, 0.50, false} };  // open=close=0.50
        d.labels  = {"十字星"};
        break;
    case CT::LONG_LEGGED_DOJI:
        d.title = "长腿十字星 — 上下影均长，反转信号强烈";
        d.candles = { CandleDef{0.50, 0.93, 0.07, 0.50, false} };  // 影线覆盖86%空间
        d.labels  = {"长腿十字"};
        break;
    case CT::GRAVESTONE_DOJI:
        d.title = "墓碑十字 — 上影极长无下影，顶部反转";
        d.candles = { CandleDef{0.50, 0.93, 0.50, 0.50, false} };  // low=close=0.50, 无下影
        d.labels  = {"墓碑十字"};
        break;
    case CT::DRAGONFLY_DOJI:
        d.title = "蜻蜓十字 — 下影极长无上影，底部反转";
        d.candles = { CandleDef{0.50, 0.50, 0.07, 0.50, false} };  // high=close=0.50, 无上影
        d.labels  = {"蜻蜓十字"};
        break;
    case CT::MARUBOZU:
        d.title = "光头光脚线 — 实体饱满，趋势强劲";
        d.candles = { bull(0.15, 0.85, 0.88, 0.12) };  // 几乎无影线, 实体占70%
        d.labels  = {"光头光脚(阳)"};
        break;
    case CT::HIGH_WAVE:
        d.title = "风高浪大线 — 上下影极长，变盘前兆";
        d.candles = { bear(0.52, 0.48, 0.95, 0.05) };  // 实体极小, 影线覆盖90%
        d.labels  = {"风高浪大"};
        break;

    // ── 双线形态 (2 根 K 线) ──
    case CT::BULLISH_ENGULFING:
        d.title = "看涨吞没 — 阴线+阳包阴，底部反转";
        d.candles = { bear(0.55, 0.42, 0.60, 0.38),
                      bull(0.35, 0.65, 0.78, 0.22) };  // 阳线完全包住阴线
        d.labels  = {"阴线", "阳包阴"};
        break;
    case CT::BEARISH_ENGULFING:
        d.title = "看跌吞没 — 阳线+阴包阳，顶部反转";
        d.candles = { bull(0.35, 0.55, 0.60, 0.30),
                      bear(0.65, 0.30, 0.78, 0.22) };  // 阴线完全包住阳线
        d.labels  = {"阳线", "阴包阳"};
        break;
    case CT::BULLISH_HARAMI:
        d.title = "看涨孕线 — 长阴+小阳内含，下跌动能衰竭";
        d.candles = { bear(0.60, 0.22, 0.65, 0.18),   // 长阴线实体38%
                      bull(0.30, 0.38, 0.42, 0.26) };  // 小阳被完全包容
        d.labels  = {"长阴线", "小阳线"};
        break;
    case CT::BEARISH_HARAMI:
        d.title = "看跌孕线 — 长阳+小阴内含，上涨动能衰竭";
        d.candles = { bull(0.18, 0.58, 0.63, 0.14),   // 长阳线
                      bear(0.45, 0.38, 0.50, 0.34) };  // 小阴被完全包容
        d.labels  = {"长阳线", "小阴线"};
        break;
    case CT::PIERCING_LINE:
        d.title = "刺透形态 — 阴线+阳线穿越中点，看涨";
        d.candles = { bear(0.58, 0.28, 0.63, 0.24),   // 阴线(实体中点=0.43)
                      bull(0.22, 0.48, 0.52, 0.18) };  // 阳线收盘0.48 > 0.43 (刺穿中点)
        d.labels  = {"阴线", "阳穿中点"};
        break;
    case CT::DARK_CLOUD_COVER:
        d.title = "乌云盖顶 — 阳线+阴线跌破中点，看跌";
        d.candles = { bull(0.22, 0.58, 0.63, 0.18),   // 阳线(实体中点=0.40)
                      bear(0.63, 0.35, 0.68, 0.30) };  // 阴线收盘0.35 < 0.40 (跌破中点)
        d.labels  = {"阳线", "阴破中点"};
        break;
    case CT::TWEEZER_TOP:
        d.title = "平头顶 — 两根K线高点相同，顶部阻力";
        d.candles = { bull(0.25, 0.52, 0.72, 0.18),
                      bear(0.52, 0.32, 0.72, 0.22) };  // 两线高点均为0.72
        d.labels  = {"阳线", "平头阴"};
        break;
    case CT::TWEEZER_BOTTOM:
        d.title = "平头底 — 两根K线低点相同，底部支撑";
        d.candles = { bear(0.55, 0.30, 0.62, 0.12),
                      bull(0.35, 0.55, 0.60, 0.12) };  // 两线低点均为0.12
        d.labels  = {"阴线", "平底阳"};
        break;

    // ── 三线形态 (3 根 K 线) ──
    case CT::MORNING_STAR:
        d.title = "启明星 — 长阴+小星+长阳，三线底部反转";
        d.candles = { bear(0.58, 0.20, 0.63, 0.15),
                      CandleDef{0.17, 0.23, 0.12, 0.17, true},  // 跳空低开的星线
                      bull(0.25, 0.65, 0.70, 0.20) };           // 跳空高开的长阳
        d.labels  = {"长阴线", "小星线", "长阳线"};
        break;
    case CT::EVENING_STAR:
        d.title = "黄昏星 — 长阳+小星+长阴，三线顶部反转";
        d.candles = { bull(0.18, 0.58, 0.63, 0.14),
                      CandleDef{0.63, 0.70, 0.58, 0.63, false}, // 跳空高开的星线
                      bear(0.55, 0.15, 0.60, 0.10) };           // 跳空低开的长阴
        d.labels  = {"长阳线", "小星线", "长阴线"};
        break;
    case CT::MORNING_DOJI_STAR:
        d.title = "十字启明星 — 启明星变体，星线为十字星";
        d.candles = { bear(0.58, 0.22, 0.63, 0.18),
                      CandleDef{0.18, 0.25, 0.10, 0.18, false}, // 十字星 (open≈close)
                      bull(0.28, 0.65, 0.70, 0.22) };
        d.labels  = {"长阴线", "十字星", "长阳线"};
        break;
    case CT::EVENING_DOJI_STAR:
        d.title = "十字黄昏星 — 黄昏星变体，星线为十字星";
        d.candles = { bull(0.18, 0.58, 0.63, 0.14),
                      CandleDef{0.63, 0.70, 0.55, 0.63, false}, // 十字星
                      bear(0.55, 0.15, 0.60, 0.10) };
        d.labels  = {"长阳线", "十字星", "长阴线"};
        break;
    case CT::THREE_WHITE_SOLDIERS:
        d.title = "三白兵 — 三根递增阳线，强势上涨";
        d.candles = { bull(0.15, 0.35, 0.38, 0.12),   // 每根收盘都在提升
                      bull(0.35, 0.55, 0.58, 0.32),
                      bull(0.55, 0.78, 0.82, 0.50) };  // 步步高升
        d.labels  = {"阳1", "阳2↑", "阳3↑↑"};
        break;
    case CT::THREE_BLACK_CROWS:
        d.title = "三黑鸦 — 三根递减阴线，强势下跌";
        d.candles = { bear(0.78, 0.55, 0.82, 0.50),   // 每根收盘都在降低
                      bear(0.55, 0.35, 0.58, 0.32),
                      bear(0.35, 0.15, 0.38, 0.12) };  // 步步走低
        d.labels  = {"阴1", "阴2↓", "阴3↓↓"};
        break;
    case CT::THREE_INSIDE_UP:
        d.title = "三内升 — 孕线+确认阳线突破";
        d.candles = { bear(0.55, 0.28, 0.60, 0.24),   // 长阴
                      bull(0.32, 0.42, 0.46, 0.28),    // 孕阳 (被长阴实体包容)
                      bull(0.42, 0.68, 0.73, 0.38) };  // 突破孕线高点
        d.labels  = {"长阴", "孕阳", "突破↑"};
        break;
    case CT::THREE_INSIDE_DOWN:
        d.title = "三内降 — 孕线+确认阴线跌破";
        d.candles = { bull(0.22, 0.55, 0.60, 0.18),   // 长阳
                      bear(0.45, 0.36, 0.50, 0.32),    // 孕阴
                      bear(0.36, 0.15, 0.38, 0.10) };  // 跌破孕线低点
        d.labels  = {"长阳", "孕阴", "跌破↓"};
        break;
    case CT::THREE_OUTSIDE_UP:
        d.title = "三外升 — 吞没+确认阳线创新高";
        d.candles = { bear(0.50, 0.40, 0.54, 0.36),   // 小阴
                      bull(0.34, 0.56, 0.62, 0.28),    // 大阳吞没
                      bull(0.56, 0.75, 0.80, 0.50) };  // 第三根创新高
        d.labels  = {"小阴", "吞没阳", "新高↑"};
        break;
    case CT::THREE_OUTSIDE_DOWN:
        d.title = "三外降 — 吞没+确认阴线创新低";
        d.candles = { bull(0.38, 0.50, 0.54, 0.34),   // 小阳
                      bear(0.56, 0.28, 0.62, 0.24),    // 大阴吞没
                      bear(0.28, 0.12, 0.32, 0.08) };  // 第三根创新低
        d.labels  = {"小阳", "吞没阴", "新低↓"};
        break;
    case CT::RISING_THREE_METHOD:
        d.title = "上升三法 — 长阳+三小阴回调+长阳突破 (5线中继)";
        d.candles = { bull(0.25, 0.52, 0.55, 0.22),   // 第1根长阳
                      bear(0.48, 0.42, 0.50, 0.40),    // 回调1 (不破长阳低点0.22)
                      bear(0.45, 0.39, 0.47, 0.37),    // 回调2
                      bear(0.42, 0.36, 0.44, 0.34),    // 回调3
                      bull(0.40, 0.72, 0.76, 0.36) };  // 第5根突破前高
        d.labels  = {"长阳", "回调1", "回调2", "回调3", "突破↑"};
        break;
    case CT::FALLING_THREE_METHOD:
        d.title = "下降三法 — 长阴+三小阳反弹+长阴跌破 (5线中继)";
        d.candles = { bear(0.55, 0.22, 0.58, 0.18),   // 第1根长阴
                      bull(0.28, 0.36, 0.38, 0.26),    // 反弹1 (不破长阴高点0.55)
                      bull(0.33, 0.40, 0.42, 0.30),    // 反弹2
                      bull(0.37, 0.44, 0.46, 0.34),    // 反弹3
                      bear(0.40, 0.08, 0.42, 0.05) };  // 第5根跌破前低
        d.labels  = {"长阴", "反弹1", "反弹2", "反弹3", "跌破↓"};
        break;
    case CT::TOWER_TOP:
        d.title = "塔形顶 — 长阳+小实体走弱+长阴吞没 (5线)";
        d.candles = { bull(0.20, 0.52, 0.55, 0.17),   // 长阳
                      bear(0.50, 0.44, 0.53, 0.40),    // 走弱: 实体缩小
                      bear(0.46, 0.40, 0.48, 0.36),    // 走弱: 继续下行
                      bear(0.42, 0.36, 0.44, 0.32),    // 走弱: 重心下移
                      bear(0.52, 0.15, 0.55, 0.10) };  // 长阴吞没跌破
        d.labels  = {"长阳", "走弱1", "走弱2", "走弱3", "长阴↓"};
        break;
    case CT::TOWER_BOTTOM:
        d.title = "塔形底 — 长阴+小实体走稳+长阳突破 (5线)";
        d.candles = { bear(0.55, 0.20, 0.58, 0.15),   // 长阴
                      bull(0.26, 0.34, 0.36, 0.24),    // 企稳: 实体缩小不创新低
                      bull(0.30, 0.38, 0.40, 0.28),    // 企稳: 重心上移
                      bull(0.35, 0.42, 0.44, 0.32),    // 企稳: 继续夯实
                      bull(0.28, 0.65, 0.68, 0.24) };  // 长阳突破
        d.labels  = {"长阴", "企稳1", "企稳2", "企稳3", "突破↑"};
        break;
    }
    return d;
}
