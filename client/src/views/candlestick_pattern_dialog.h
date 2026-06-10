// ==== candlestick_pattern_dialog.h =============================================
// 模块: 视图层 — 蜡烛图形态管理对话框
// Qt 组件体系位置: client/src/views/ → 继承 FramelessWindow (无边框顶层窗口)
//
// 功能概述:
//   提供 33 种蜡烛图反转形态的完整列表浏览与筛选界面。形态数据源自
//   丁圣元《日本蜡烛图技术》分类体系，涵盖单线/双线/三线三大类。
//
// 筛选机制:
//   - 形态分类 (单线/双线/三线) — QComboBox 下拉筛选
//   - 方向筛选 (看涨/看跌/中性) — 与分类独立叠加
//   - 全局置信度阈值 (50%-100%) — QSlider 控制，低于阈值不在K线图显示
//
// 交互设计:
//   - 双击行 → 打开 CandlestickPatternDetailDialog 查看完整图例与交易策略
//   - 实时统计标签: 显示当前筛选结果数量与多空分布
//
// 相关类:
//   - CandlestickPatternDetailDialog  — 形态详情对话框 (QPainter 自绘图例)
//   - CandlestickPatterns (candlestick_pattern.h) — 形态识别引擎
//   - FramelessWindow — 无边框窗口基类

#pragma once

#include "frameless_window.h"
#include <QTableWidget>
#include <QLabel>
#include <QSlider>
#include <QComboBox>

/// @class CandlestickPatternDialog
/// @brief 蜡烛图形态管理对话框 — 33 种反转形态的参考浏览与管理
///
/// 继承链: CandlestickPatternDialog → FramelessWindow → QMainWindow → QWidget
///
/// UI 布局结构:
///   ┌─────────────────────────────────────────┐
///   │ 工具栏 (统计标签 | 置信度滑块 | 分类/方向筛选) │
///   ├─────────────────────────────────────────┤
///   │  QTableWidget (5 列表格)                │
///   │  分类 | 形态名称 | 方向 | 代码 | 市场含义    │
///   │  交替行色 + 不可编辑 + 整行选中            │
///   └─────────────────────────────────────────┘
///
/// 信号/槽接口:
///   - QSlider::valueChanged → lambda 更新置信度文字 + 写入 QApplication 全局属性
///   - QComboBox::currentIndexChanged → applyFilter() 实时筛选表格
///   - QTableWidget::cellDoubleClicked → onRowDoubleClicked() 打开详情
class CandlestickPatternDialog : public FramelessWindow {
    Q_OBJECT
public:
    /// @brief 构造形态管理对话框
    /// @param parent 父窗口指针 (通常为 mainwindow)
    explicit CandlestickPatternDialog(QWidget* parent = nullptr);

private:
    /// @brief 构建完整的 UI 布局 (工具栏 + 表格 + 信号连接)
    void setupUi();

    /// @brief 填充表格数据 (委托 applyFilter 执行首次加载)
    void populateTable();

    /// @brief 根据当前分类/方向筛选条件重建表格行
    /// @details 遍历 33 种形态描述数组，筛选匹配项后重建 QTableWidget 所有行
    void applyFilter();

    /// @brief 响应表格双击事件，打开对应形态的详情对话框
    /// @param row 被双击的行索引 (从首列 UserRole 取原始描述数组索引)
    void onRowDoubleClicked(int row);

    // ── UI 组件 ──
    QTableWidget* table_;               ///< 5 列形态列表 (分类/名称/方向/代码/含义)
    QLabel*       summaryLabel_;        ///< 工具栏统计文本 ("共 X/Y 种 | 📈看涨: N ...")
    QSlider*      confidenceSlider_ = nullptr;  ///< 全局置信度阈值滑块 (50-100)
    QLabel*       confidenceLabel_  = nullptr;  ///< 当前置信度数值显示 (如 "0.70")
    QComboBox*    categoryFilter_   = nullptr;  ///< 分类筛选 (全部/单线/双线/三线)
    QComboBox*    directionFilter_  = nullptr;  ///< 方向筛选 (全部/看涨/看跌/中性)
};
