// ==== info_panel.h ===============================================================
// 模块: 视图层 — 信息面板 (三页签)
// Qt 组件体系位置: client/src/views/ → 继承 QWidget
//
// 功能概述:
//   右侧信息面板，通过 QTabWidget 组织三个页签:
//   Tab 1: 合约信息 — 显示合约元数据 (代码/交易所/乘数/数据统计/完整性)
//   Tab 2: K线详情 — 十字光标悬停时显示 OHLCV + 影线分析
//   Tab 3: K线形态 — 列出当前K线范围内的识别形态, 支持勾选筛选
//
// 与主窗口的协作:
//   - MainWindow → loadData(dbPath): 切换合约时更新 Tab 1
//   - KLineChart → onCrosshair(ch):   鼠标移动时更新 Tab 2
//   - CandlestickPatterns → showPatterns(results): 形态扫描完成时更新 Tab 3
//   - enabledPatternTypes() → 主窗口获取勾选的形态类型过滤
//   - patternFilterChanged() → 主窗口收到后重绘 K 线图上的形态标记
//
// 形态筛选机制 (Tab 3):
//   1. 首次加载: 所有检测到的形态默认全选 (checkedPatternTypes_ 填充全部)
//   2. 分类筛选: 单线/双线/三线 (QComboBox)
//   3. 方向筛选: 看涨/看跌/中性 (QComboBox)
//   4. 勾选状态跨筛选保持: checkedPatternTypes_ 是 QSet<int>, 即使筛选隐藏某项,
//      其勾选状态依然保留, 取消筛选后恢复
//   5. 全选/全不选切换: selectAllBtn_ 在两种状态间切换
//   6. 信号去抖: 筛选变化时 blockSignals 控制在一次操作内不触发多次重绘

#pragma once
#include <QWidget>
#include <QLabel>
#include <QTabWidget>
#include <QListWidget>
#include <QPushButton>
#include <QComboBox>
#include <QSet>
#include <klinechart_global.h>
#include <candlestick_pattern.h>

/// @class InfoPanel
/// @brief 三页签信息面板 — 合约信息 / K线详情 / K线形态
///
/// 继承链: InfoPanel → QWidget
///
/// UI 布局:
///   ┌──────────────────────────────────┐
///   │  QTabWidget (三页签)              │
///   │  ┌─ 合约信息 ─┬─ K线详情 ─┬─ K线形态 ─┐ │
///   │  │ QScrollArea│ QScrollArea│ 工具栏    │ │
///   │  │  └QLabel   │  └QLabel   │ QListWidget│ │
///   │  │  (HTML表格) │  (OHLCV)  │ (勾选列表) │ │
///   │  └────────────┴───────────┴───────────┘ │
///   └──────────────────────────────────┘
///
/// 信号:
///   - patternFilterChanged() — 形态勾选变化时发出, 供主窗口重绘 K 线标记
///
/// 公有槽:
///   - onCrosshair(ch) — 接收十字光标数据更新 K 线详情页签
///
/// 公有接口:
///   - loadData(dbPath) → 更新合约信息页签
///   - showPatterns(results) → 更新形态列表页签
///   - enabledPatternTypes() → 返回当前勾选的形态类型列表
class InfoPanel : public QWidget {
    Q_OBJECT
public:
    /// @brief 构造信息面板
    /// @param parent 父控件
    explicit InfoPanel(QWidget* parent = nullptr);

    /// @brief 加载合约数据 (更新 Tab 1)
    /// @param dbPath 合约数据库路径
    /// @details 调用 DataReader 读取 contract_info 表和 daily/min1 表行数统计
    void loadData(const QString& dbPath);

    /// @brief 接收形态识别结果 (更新 Tab 3)
    /// @param results 当前 K 线范围内检测到的所有形态
    /// @details 首次调用时自动全选所有检出的形态类型
    void showPatterns(const QVector<csp::PatternResult>& results);

    /// @brief 获取当前勾选的形态类型列表
    /// @return 被勾选的 PatternType 枚举值列表
    /// @details 供主窗口过滤 K 线图上的形态标记绘制
    QVector<int> enabledPatternTypes() const;

public slots:
    /// @brief 接收十字光标数据 (更新 Tab 2)
    /// @param ch 十字光标信息 (含时间/OHLCV)
    /// @details 不可见时显示占位文字, 可见时渲染 HTML 格式的 OHLCV + 影线分析
    void onCrosshair(const klc::Crosshair& ch);

signals:
    /// @brief 形态筛选发生变化 (勾选/取消/全选/分类筛选)
    /// @details 主窗口连接此信号, 触发 K 线图重绘以更新形态标记
    void patternFilterChanged();

protected:
    /// @brief 右键菜单: 提供复制快捷键
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    // ── UI 组件 ──
    QTabWidget*  tabs_;              ///< 三页签容器
    QLabel*      infoText_;          ///< Tab 1: 合约信息 (HTML 格式表格)
    QLabel*      candleDetail_;      ///< Tab 2: K线详情 (OHLCV + 影线分析)
    QListWidget* patternList_;       ///< Tab 3: 形态列表 (可勾选)
    QPushButton* selectAllBtn_;      ///< Tab 3: 全选/全不选切换按钮
    QComboBox*   patternCatFilter_ = nullptr;   ///< Tab 3: 形态分类筛选 (单线/双线/三线)
    QComboBox*   patternDirFilter_ = nullptr;   ///< Tab 3: 方向筛选 (看涨/看跌/中性)

    // ── 数据 ──
    QSet<int> checkedPatternTypes_;              ///< 已勾选的形态类型集合 (跨筛选持久)
    QVector<csp::PatternResult> patternResults_; ///< 当前 K 线范围的形态识别结果

    // ── 辅助 ──
    /// @brief 更新全选按钮文字 (计算当前可见项的勾选比例)
    void updateSelectAllLabel();

    /// @brief 根据分类/方向筛选重建 QListWidget 内容
    /// @details 分类与方向筛选独立叠加, 数据来源于 patternResults_
    void applyPatternFilter();
};
