// ==== candlestick_pattern_detail_dialog.h ======================================
// 模块: 视图层 — 蜡烛图形态详情窗口
// Qt 组件体系位置: client/src/views/ → 继承 FramelessWindow
//
// 功能概述:
//   展示单个蜡烛图形态的完整信息，包含三部分:
//   1. 上方: QPainter 自绘 K 线标准图例 (PatternDiagramWidget)
//   2. 下方: 可滚动 HTML 富文本 (形态结构/市场心理/确认信号/交易策略)
//   3. 状态栏: 显示参考来源与形态分类信息
//
// QPainter 自绘图例:
//   PatternDiagramWidget 从 QWidget 派生，重写 paintEvent() 实现了完整的
//   K 线绘制引擎: 影线(wicks)、实体(body)、十字星特殊处理、网格辅助线、
//   标签文字及标题。所有 K 线数据使用 0.0-1.0 归一化坐标。
//
// 32 种形态图例:
//   每种形态对应一组精心设计的 CandleDef 数据，K 线数量从 1 根到 5 根不等
//   (单线=1, 双线=2, 三线/三兵/三黑鸦=3, 上升/下降三法/塔形=5)
//
// 依赖:
//   - CandlestickPatterns (candlestick_pattern.h) — 形态名称获取
//   - FramelessWindow — 无边框窗口基类

#pragma once

#include "frameless_window.h"
#include <candlestick_pattern.h>
#include <QLabel>
#include <QWidget>

// ── K 线图例数据定义 ────────────────────────────

/// @struct CandleDef
/// @brief 单根 K 线的归一化数据 (0.0-1.0 坐标)
///
/// 所有价格值使用 0.0-1.0 归一化:
///   1.0 = 图表顶部 (最高价区域)
///   0.0 = 图表底部 (最低价区域)
///
/// 与 QPainter 的 Y 轴向下坐标系配合:
///   y = vBase + vScale * (1.0 - price) → price 越大, Y 越小 (越往上)
struct CandleDef {
    double open;    ///< 开盘价 (0.0-1.0 归一化)
    double high;    ///< 最高价 (0.0-1.0 归一化)
    double low;     ///< 最低价 (0.0-1.0 归一化)
    double close;   ///< 收盘价 (0.0-1.0 归一化)
    bool   bullish; ///< true=阳线(红填充), false=阴线(绿填充)
};

/// @struct PatternDiagramData
/// @brief 一组 K 线图例的数据包
///
/// 包含绘制所需的全部信息: K 线数组、图表标题、每根 K 线的标签
struct PatternDiagramData {
    QVector<CandleDef> candles;   ///< K 线数组 (1~5 根)
    QString            title;     ///< 图表顶部标题 (形态名 + 简要说明)
    QStringList        labels;    ///< 每根 K 线下方的标签文字
};

// ── 图例绘制组件 ────────────────────────────────

/// @class PatternDiagramWidget
/// @brief QPainter 自绘 K 线图例组件
///
/// 继承 QWidget, 重写 paintEvent() 实现完整的 K 线绘制。
/// 不依赖任何外部图表库，纯 Qt 2D 绘制。
///
/// 绘制特性:
///   - 影线(Wicks): 1.5px 灰色实线，从最高到最低
///   - 实体(Body): 实心矩形，阳线红/阴线绿，1px 深色边框
///   - 十字星(Doji): 当 open≈close (<0.005) 时仅画 2px 横线
///   - 网格线: 中点实线(价格中枢) + 1/4 和 3/4 虚线(辅助参考)
///   - 标签: 每根 K 线下方可选文字标注
///   - 呼吸空间: 上下留 18% 边距，避免 K 线贴边
class PatternDiagramWidget : public QWidget {
    Q_OBJECT
public:
    /// @brief 构造图例组件
    /// @param parent 父控件
    explicit PatternDiagramWidget(QWidget* parent = nullptr);

    /// @brief 设置图例数据并触发重绘
    /// @param data K 线图例数据包
    void setDiagram(const PatternDiagramData& data);

    /// @brief 建议尺寸 (宽 500, 高 250)
    QSize sizeHint() const override { return QSize(500, 250); }

protected:
    /// @brief QPainter 绘制入口 (核心绘制逻辑)
    /// @param event 绘制事件 (unused, 全量重绘)
    void paintEvent(QPaintEvent* event) override;

private:
    PatternDiagramData data_;           ///< 当前图例数据

    // ── 绘制常量 (像素) ──
    static constexpr int PAD_LEFT   = 60;   ///< 左侧留白 (为网格标尺预留)
    static constexpr int PAD_RIGHT  = 60;   ///< 右侧留白
    static constexpr int PAD_TOP    = 30;   ///< 顶部留白 (标题区域)
    static constexpr int PAD_BOTTOM = 35;   ///< 底部留白 (标签区域)
    static constexpr double BODY_W  = 0.35; ///< 实体宽度占 K 线间距比例 (35%)
};

// ── 详情对话框 ──────────────────────────────────

/// @class CandlestickPatternDetailDialog
/// @brief 蜡烛图形态详情窗口
///
/// 继承链: CandlestickPatternDetailDialog → FramelessWindow → QMainWindow
///
/// UI 布局:
///   ┌─────────────────────────────┐
///   │  PatternDiagramWidget (图例) │  ← QPainter 自绘, 固定高度 230-280px
///   ├─────────────────────────────┤
///   │  QScrollArea               │
///   │  └── QLabel (HTML 富文本)    │  ← 形态结构/市场心理/确认信号/交易策略
///   ├─────────────────────────────┤
///   │  状态栏 (来源 + 分类信息)     │
///   └─────────────────────────────┘
///
/// 关键静态方法:
///   - buildDiagram():     构造 32 种形态的标准图例数据
///   - buildDetailText():  生成 HTML 格式的四段式分析文本
class CandlestickPatternDetailDialog : public FramelessWindow {
    Q_OBJECT
public:
    /// @brief 构造形态详情窗口
    /// @param type     形态枚举类型 (csp::PatternType)
    /// @param category 形态分类 ("单线"/"双线"/"三线")
    /// @param direction 方向 (1=看涨, -1=看跌, 0=中性)
    /// @param parent   父窗口 (通常为 CandlestickPatternDialog)
    explicit CandlestickPatternDetailDialog(csp::PatternType type,
                                             const QString& category,
                                             int direction,
                                             QWidget* parent = nullptr);

private:
    /// @brief 组装 UI 布局 (图例 + 滚动富文本)
    void setupUi(csp::PatternType type, const QString& category, int direction);

    /// @brief 根据形态类型构造标准图例数据
    /// @param type 形态枚举
    /// @return 包含 K 线数组/标题/标签的完整数据包
    /// @details 覆盖全部 32 种形态, K 线数量 1~5 根,
    ///          每根 K 线的 OHLC 均手工精心设计以体现形态特征
    static PatternDiagramData buildDiagram(csp::PatternType type);

    /// @brief 生成 HTML 格式的详细分析文本
    /// @return 含 CSS 样式的四段式 HTML (结构/心理/确认/策略)
    /// @details 数据来源于 QMap<PatternType, Detail> 静态映射表,
    ///          每种形态包含 4 个维度的专业分析
    static QString buildDetailText(csp::PatternType type,
                                   const QString& category, int direction);

    PatternDiagramWidget* diagram_;   ///< K 线图例组件
    QLabel*               infoLabel_; ///< HTML 富文本标签
};
