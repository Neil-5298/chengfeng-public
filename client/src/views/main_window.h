// ==== main_window.h ==== main_window.h ==== main_window.h ==== main_window.h ====
// client/src/views/main_window.h
// ============================================================================
// 模块名称：MainWindow — 乘风系统数据面板窗口（合约三栏浏览器）
// ============================================================================
// 所属层次：View 层（表现层）
// 继承关系：MainWindow → FramelessWindow → QWidget
// 体系位置：从 MainLauncher 手风琴导航弹出，提供合约数据浏览与分析能力
//
// ── 核心职责 ──────────────────────────────────────────────────────────────
//  1. 三栏式布局：左侧合约树（品种→合约层级浏览） + 中间 K线图表 + 右侧信息面板
//  2. 合约浏览：通过 ContractTree 组件以树形结构展示品种/合约，支持交易中过滤
//  3. 多周期 K线：支持 1m/3m/5m/15m/30m/1h/D/W 九个时间周期切换
//  4. 数据加载：后台线程异步加载合约 K线数据（优先日线），加载期间显示"加载中..."
//  5. 图表交互：缩放(+/-)、滚动(◀/▶)、重置视图、选图模式(crosshair选择区域)、
//     蜡烛图型态自动识别与标注
//  6. 面板显隐：通过工具栏按钮独立控制左侧合约列表和右侧信息面板的显示/隐藏
//
// ── UI 布局结构 ──────────────────────────────────────────────────────────
//  ┌──────────────────────────────────────────────────────────────────────┐
//  │ [标题栏]  乘风系统 — FU2505                                        │
//  ├──────────┬───────────────────────────────────────┬──────────────────┤
//  │合约列表   │ 工具栏 [1m▼] [+][-][◀][▶][↺][📐][🔍][📋][ℹ]  │ 信息面板        │
//  │━━━━━━━━━━│                                       │                  │
//  │[全部]    │                                       │ 合约基本信息     │
//  │[交易中]  │                                       │ 最新价/涨跌幅   │
//  │          │          📈 K线图表区域               │                 │
//  │  📁 fu   │                                       │ 形态识别结果     │
//  │   FU2505 │                                       │ (筛选+列表)     │
//  │   FU2506 │                                       │                 │
//  │  📁 rb   │                                       │                  │
//  │   ...    │                                       │                  │
//  ├──────────┴───────────────────────────────────────┴──────────────────┤
//  │ [状态栏]  已加载 1500 根K线                                           │
//  └──────────────────────────────────────────────────────────────────────┘
//
// ── 数据流 ───────────────────────────────────────────────────────────────
//  ContractModel ──(加载品种/合约)──→ ContractTree ──(用户选择)──→ onContractSelected()
//                                                                   │
//                                       ┌───────────────────────────┘
//                                       ▼
//                       KlineLoaderThread (后台线程)
//                            │
//                            ▼
//                       onDataReady(period, bars)
//                            │
//                    ┌───────┼────────┐
//                    ▼       ▼        ▼
//              KLineChart  InfoPanel  CandlestickPatterns::scan()
//              (更新图表)  (更新信息)   (形态识别 → 图表标注)
//
// ── 周期缓存机制 ─────────────────────────────────────────────────────────
//  barCache_ 是一个 QMap<Period, QVector<Bar>> 类型的缓存，
//  切换合约后首次选择周期时从后台线程加载数据，加载完毕后存入缓存。
//  再次切换到该周期时直接从缓存读取，避免重复加载。
//  切换合约时 barCache_.clear() 清空旧缓存。
// ============================================================================

#pragma once

#include "frameless_window.h"       // 无边框窗口基类
#include <kline_chart.h>            // K线图表组件（klc 命名空间）
#include <QLabel>                   // 文本标签
#include <QComboBox>                // 下拉选择框（周期切换）
#include <QToolButton>              // 工具栏按钮
#include <candlestick_pattern.h>    // 蜡烛图型态识别（csp 命名空间）

// 前置声明：避免头文件循环依赖
namespace chengfeng { class KlineLoaderThread; class KlineDataLoader; }

class ContractModel;   // 合约数据模型（加载品种/合约元数据）
class ContractTree;    // 合约树形视图（QTreeView 子类）
class InfoPanel;       // 信息面板（合约详情 + 形态识别列表）

// ═══════════════════════════════════════════════════════════════════════════
// 类名：MainWindow
// 职责：乘风系统的数据面板窗口，提供三栏式的合约数据浏览与分析界面
// 继承：FramelessWindow — 获得无边框窗口框架（标题栏、拖拽缩放、右键菜单）
//
// ── 关键信号/槽 ──────────────────────────────────────────────────────────
//  槽函数（由 UI 交互或数据加载器触发）：
//   • onContractSelected(dbPath, name) — 合约树节点点击 → 加载合约数据
//   • onPeriodChanged(period)          — 周期下拉框切换 → 更新图表周期
//   • onDataReady(period, bars)        — 后台数据加载完成 → 更新图表和信息面板
//
// ── 成员变量分组 ─────────────────────────────────────────────────────────
//  【数据层】model_  — 合约数据模型
//            currentDb_ / currentContractName_ — 当前选中合约标识
//            barCache_ — 各周期 K线数据缓存
//            rawPatternResults_ — 最近一次形态识别原始结果
//  【视图层】tree_  — 合约树形视图（左栏）
//            chart_ — K线图表（中栏）
//            info_  — 信息面板（右栏）
//  【控制层】periodCombo_ — 周期下拉选择框
//            toggleListBtn_ / toggleInfoBtn_ — 面板显隐按钮
//            selectModeBtn_ / patternRecogBtn_ — 图表交互模式按钮
//  【加载层】loaderThread_ — 后台 K线数据加载线程
//            periodLoading_ — 周期数据加载中标志
// ═══════════════════════════════════════════════════════════════════════════
class MainWindow : public FramelessWindow {
    Q_OBJECT

public:
    /// @brief 构造数据面板窗口
    /// @param dataDir  合约数据库根目录，传递给 ContractModel 加载合约元数据
    /// @param parent   父窗口指针（通常由 MainLauncher 管理，可为 nullptr）
    explicit MainWindow(const QString& dataDir, QWidget* parent = nullptr);

    /// @brief 从外部指定选中某个合约（通常由 ContractInfoDialog 双击触发）
    /// @param dbPath        合约 SQLite 数据库文件的完整路径
    /// @param contractName  合约名称（如 "FU2505"），用于窗口标题
    /// @details 先 show/raise/activateWindow 确保窗口可见，
    ///          然后调用 onContractSelected 加载该合约数据
    void selectContract(const QString& dbPath, const QString& contractName);

private slots:
    /// @brief 合约树节点选中响应 — 加载合约的 K线数据
    /// @param dbPath        选中的合约数据库文件路径
    /// @param contractName  合约名称
    /// @details 清空旧缓存 → 启动后台加载（日线优先）→ 同步尝试加载日线
    ///          → 通知信息面板加载合约详情
    void onContractSelected(const QString& dbPath, const QString& contractName);

    /// @brief K线周期切换响应
    /// @param period  目标周期枚举值（如 MIN1, DAILY, WEEKLY 等）
    /// @details 同步下拉框选中项 → 优先从 barCache_ 缓存读取 →
    ///          缓存未命中时启动后台线程加载（显示"加载中..."状态）
    void onPeriodChanged(klc::Period period);

    /// @brief 后台 K线数据加载完成回调
    /// @param period  数据对应的周期
    /// @param bars    加载完成的 K线柱数组
    /// @details 存入 barCache_ 缓存 → 若是当前周期则更新图表 →
    ///          若形态识别已激活则执行 candlestick_pattern::scan() 并标注
    void onDataReady(klc::Period period, QVector<klc::Bar> bars);

private:
    // ── UI 构建 ─────────────────────────────────────────────────────────

    /// @brief 构建完整的三栏式窗口 UI 布局
    /// @param dataDir  合约数据库根目录
    /// @details 创建左中右三栏布局（QSplitter → [合约树 | K线图 | 信息面板]）、
    ///          工具栏（周期选择、缩放、滚动、面板显隐等按钮）、
    ///          后台 KlineLoaderThread 数据加载线程
    void setupUi(const QString& dataDir);

    /// @brief 将周期枚举值转换为可显示的简称字符串
    /// @param p  周期枚举值
    /// @return   如 "1m", "5m", "D", "W" 等
    static QString periodName(klc::Period p);

    // ── 形态标注 ────────────────────────────────────────────────────────

    /// @brief 根据信息面板的形态类型筛选条件重建图表的形态标注
    /// @details 从 rawPatternResults_ 中筛选已启用的形态类型（通过 info_->enabledPatternTypes()），
    ///          按置信度降序排序，去重同一位置的多个形态，生成 PatternMarker 列表并设置到图表
    void rebuildPatternMarkers();

    // ═══════════════════════════════════════════════════════════════════════
    // 成员变量
    // ═══════════════════════════════════════════════════════════════════════

    // ── 数据模型 & 视图 ─────────────────────────────────────────────────
    ContractModel*   model_;           ///< 合约数据模型（加载品种/合约元数据）
    ContractTree*    tree_;            ///< 合约树形视图（QTreeView，左侧栏）
    klc::KLineChart* chart_;           ///< K线图表组件（中栏，支持缩放/滚动/十字光标）
    InfoPanel*       info_;            ///< 信息面板（右侧栏，显示合约详情和形态识别结果）

    // ── 当前选中状态 ────────────────────────────────────────────────────
    QString          currentDb_;       ///< 当前选中合约的数据库文件路径
    QString          currentContractName_; ///< 当前选中合约的名称（用于窗口标题）

    // ── 工具栏组件 ─────────────────────────────────────────────────────
    QLabel*          chartTitleLabel_; ///< K线图区域标题标签
    QComboBox*       periodCombo_;     ///< 周期下拉选择框（1m/3m/5m/.../D/W）
    klc::Period      currentPeriod_ = klc::Period::DAILY; ///< 当前选中的 K线周期

    // ── 数据加载 ───────────────────────────────────────────────────────
    chengfeng::KlineLoaderThread* loaderThread_ = nullptr; ///< 后台 K线数据加载线程
    QMap<klc::Period, QVector<klc::Bar>> barCache_; ///< K线数据缓存（按周期索引）
    bool             periodLoading_ = false; ///< 是否正在后台加载当前周期数据

    // ── 面板显隐 ───────────────────────────────────────────────────────
    QWidget*         leftPanel_   = nullptr;  ///< 左侧合约列表面板容器
    QWidget*         rightPanel_  = nullptr;  ///< 右侧信息面板容器
    QToolButton*     toggleListBtn_ = nullptr; ///< 切换合约列表显示/隐藏按钮
    QToolButton*     toggleInfoBtn_ = nullptr; ///< 切换信息面板显示/隐藏按钮

    // ── 图表交互模式 ───────────────────────────────────────────────────
    QToolButton*     selectModeBtn_ = nullptr;  ///< 选图模式按钮（crosshair 区域选择）
    QToolButton*     patternRecogBtn_ = nullptr; ///< 形态识别开关按钮
    bool             patternRecogActive_ = false; ///< 形态识别是否激活

    // ── 形态识别结果缓存 ───────────────────────────────────────────────
    QVector<csp::PatternResult> rawPatternResults_; ///< 最近一次形态扫描的原始结果
};
