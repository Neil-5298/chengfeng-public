#pragma once
// ================================================================
// 模块: candlestick_pattern.h — 蜡烛图形态识别库公共接口
//
// 参考: 丁圣元《日本蜡烛图技术》(译自 Steve Nison "Japanese
//       Candlestick Charting Techniques")
//
// 设计原则:
//   - 纯算法库，仅依赖 Qt6::Core (QString/QVector/QDateTime)
//     无任何 UI 或图形组件依赖
//   - 所有 Bar 数据由外部传入，库不负责数据获取/存储
//   - 完全线程安全: 所有成员函数为 static，无共享状态
//   - scan() 为 O(n·k) 扫描 (n=K线数, k=形态种类数≈26)
//     适合实时行情和回测场景
//   - 置信度范围 [0.5, 1.0]: 0.5=基本满足形状，1.0=完美匹配经典定义
//   - direction: 1=看涨, -1=看跌, 0=中性/待确认
//
// 使用方法:
//   QVector<csp::Bar> bars = ...; // 从数据源获取K线
//   auto results = csp::CandlestickPatterns::scan(bars);
//   for (auto& r : results) {
//       qDebug() << r.label << "置信度:" << r.confidence
//                << "方向:" << r.direction;
//   }
//
// 扫描接口说明:
//   scan()       全量扫描 — 适合一次性分析 / 回测
//   scanRange()  区间扫描 — 适合增量行情更新 (新K线到达时)
//   scanByType() 类型过滤 — 适合只关心特定信号如"所有锤子线"
//   patternName() 名称查询 — 枚举转中文显示名
// ================================================================
#include "pattern_types.h"

namespace csp {

/// @class CandlestickPatterns
/// @brief 蜡烛图形态识别核心类
///
/// 提供 26 种经典日本蜡烛图形态的自动识别功能，包括:
///   - 单线形态 (9种): 锤子线、上吊线、流星线、倒锤子、纺锤线、
///                      十字星、长腿/墓碑/蜻蜓十字、光头光脚、风高浪大
///   - 双线形态 (8种): 看涨/看跌吞没、看涨/看跌孕线、刺透形态、
///                      乌云盖顶、平头顶、平头底
///   - 三线+形态(9种): 启明星/黄昏星及其十字变体、三白兵、三黑鸦、
///                      三内升/降、三外升/降
///
/// 设计决策:
///   - 所有成员函数均为 static，类不维护任何状态
///   - 趋势判断使用回溯窗口 (默认5根K线) 判定前序方向
///   - 合并所有形态结果是设计选择:
///     用户可自行按 type/direction/confidence 过滤
///
/// @note  本类作为 Facade，内部委托给 scanSinglePatterns /
///        scanDoublePatterns / scanTriplePatterns 三个实现模块
class CandlestickPatterns {
public:
    /// @brief 全量扫描 — 对整个 bars 数组逐根扫描所有形态
    /// @param bars  K线序列 (按时间排序, 索引0为最早)
    /// @return 所有识别到的形态结果列表，按时间/索引顺序排列
    /// @note  复杂度 O(n·k), n=bars.size(), k=形态种类数(约26)
    ///        内部委托 scanRange(bars, 0, bars.size())
    static QVector<PatternResult> scan(const QVector<Bar>& bars);

    /// @brief 区间扫描 — 仅扫描 [from, to) 范围内的 K 线
    /// @param bars  K线序列
    /// @param from  起始索引 (包含)，自动 clamp 到 [0, n)
    /// @param to    结束索引 (不含)，自动 clamp 到 [0, n]
    /// @return 区间内识别到的形态结果 (索引已调整为 bars 原始下标)
    /// @note  为趋势判断提供 LOOKBACK=10 的前置窗口
    ///        适合增量更新场景: 新K线到达时只扫 [lastScanned, bars.size())
    ///        节约计算资源
    static QVector<PatternResult> scanRange(const QVector<Bar>& bars,
                                            int from, int to);

    /// @brief 按类型过滤扫描 — 仅扫描指定形态类型
    /// @param bars  K线序列
    /// @param type  目标形态类型
    /// @return 仅包含该类型的 PatternResult 列表
    /// @note  内部先做全量扫描再过滤，适合查阅特定形态的分布
    ///        性能敏感场景建议直接使用 scan() + 客户端过滤
    static QVector<PatternResult> scanByType(const QVector<Bar>& bars,
                                              PatternType type);

    /// @brief 获取形态枚举对应的中文显示名称
    /// @param type 形态类型枚举值
    /// @return 中文名称，如 "锤子线"、"启明星" 等；
    ///         未注册的类型返回 "未知形态(N)"
    static QString patternName(PatternType type);
};

} // namespace csp
