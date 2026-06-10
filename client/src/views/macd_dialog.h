// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_dialog.h
// ═══════════════════════════════════════════════════════════════
// MACD 曲线管理对话框 (v2) — 12 列全景 MACD 柱 + 全周期计算 + 品种筛选 + macd.db 缓存策略
//
// Qt 组件体系位置:
//   应用层 (Views) → MacdDialog : FramelessWindow → 独立弹窗
//
// 核心设计:
//   - 12 列全景 MACD 柱: 前 5 列为基础数据列(日期/收盘价/DIF/DEA/MACD柱),
//     后 7 列为多周期 MACD 柱信号列, 从当前选中周期向上延伸到周线,
//     例如选中 5min 周期时, 额外显示 15min/60min/日线/周线的 MACD 柱,
//     实现「一眼看全周期共振」的效果
//   - 全周期一次性计算: 点击「计算 MACD」后在工作线程中遍历 1min~周线
//     共 7 个周期, 全部计算并写入 macd.db; 增量模式下仅计算新增 K 线
//   - 品种/交易中筛选: 按品种目录过滤合约, 支持「仅交易中」过滤退市合约
//   - macd.db 缓存策略: 计算结果持久化到 data/macd/macd.db, 支持:
//     a) 全量缓存 — 首次计算写库
//     b) 增量更新 — 参数不变时只计算上次缓存时间之后的新 K 线, 拼接已有结果
//     c) 快速切换 — 所有周期数据缓存在 cachedPeriodData_ 中, 切换周期按钮零延迟
//
// 参考: 丁圣元《日本蜡烛图技术》技术指标篇
// ═══════════════════════════════════════════════════════════════

#pragma once

#include "frameless_window.h"
#include "../core/macd_storage.h"
#include <QTableView>
#include <QComboBox>
#include <QSpinBox>
#include <QLabel>
#include <QPushButton>
#include <QCheckBox>
#include <QProgressBar>
#include <QButtonGroup>

/// 前置声明: MACD 表格数据模型 (虚拟渲染, 避免大表卡死)
class MacdTableModel;

/// @brief MACD 曲线管理主对话框
///
/// 继承自 FramelessWindow (无边框自定义窗口框架), 提供无系统标题栏的暗色主题弹窗。
/// 集成了品种/合约筛选、EMA 参数配置、多周期切换、工作线程异步计算和图表查看等功能。
///
/// 信号/槽接口:
///   - 无对外信号, 所有交互内部闭环
///   - onCalculate() — 触发工作线程全周期计算
///   - onPeriodClicked() — 周期按钮切换, 零延迟从缓存读取
///   - onVarietyOrTradingChanged() — 品种/交易中状态变化时重建合约列表
///   - onShowChart() — 打开 MacdChartDialog 图表窗口
///
/// UI 布局结构:
///   ┌─────────────────────────────────────┐
///   │  [状态栏] MACD = 2×(DIF−DEA)        │
///   ├─────────────────────────────────────┤
///   │  QGroupBox "MACD 参数设置"          │
///   │  ┌─ row1: 品种 + 仅交易中 + 合约 ──┐ │
///   │  ├─ row2: 快/慢/信号 EMA + 计算 ───┤ │
///   │  └─ row3: 1min~周线 + 曲线图按钮 ──┘ │
///   ├─────────────────────────────────────┤
///   │  [统计摘要] QLabel                  │
///   ├─────────────────────────────────────┤
///   │  QTableView (12 列全景 MACD)        │
///   │  日期|收盘|DIF|DEA|MACD柱|1min柱|…  │
///   └─────────────────────────────────────┘
class MacdDialog : public FramelessWindow {
    Q_OBJECT
public:
    /// @brief 构造 MACD 对话框
    /// @param dataDir 数据根目录 (如 .../chengfeng/data/tqsdk)
    /// @param parent  父窗口
    explicit MacdDialog(const QString& dataDir, QWidget* parent = nullptr);
    ~MacdDialog() override;

private slots:
    /// @brief 「计算 MACD」按钮槽 — 启动工作线程全周期计算
    void onCalculate();

    /// @brief 品种下拉或「仅交易中」复选框变更 — 重建合约列表
    void onVarietyOrTradingChanged();

private:
    // ── UI 搭建 ──
    /// @brief 初始化所有控件和布局
    void setupUi();

    /// @brief 从 dataDir 扫描品种子目录, 填充品种下拉框
    void populateVarieties();

    /// @brief 根据品种和交易中状态填充合约下拉框
    /// @param variety     品种代码 (空或 "全部品种" 表示全部)
    /// @param tradingOnly 是否仅显示仍在交易中的合约
    void populateContracts(const QString& variety = QStringLiteral("全部品种"),
                           bool tradingOnly = false);

    /// @brief 将计算结果展示到表格和摘要标签
    /// @param dbPath    合约数据库路径
    /// @param tsCode    合约代码 (如 FG601.DCE)
    /// @param variety   品种目录名
    /// @param tf        当前周期 (如 "日线")
    /// @param fast/slow/sig EMA 参数
    /// @param data      当前周期数据
    /// @param fromCache 是否来自缓存
    void displayResults(const QString& dbPath, const QString& tsCode,
                        const QString& variety, const QString& tf,
                        int fast, int slow, int sig,
                        const QVector<MacdRow>& data, bool fromCache);

    /// @return 当前选中合约的 ts_code (数据库文件名去掉 .db 后缀)
    QString contractTsCode() const;

    /// @brief 判断合约是否仍在交易中 (退市日期 >= 今天)
    /// @param dbPath 合约 SQLite 数据库路径
    static bool isContractTrading(const QString& dbPath);

    // ── 数据成员 ──

    QString        dataDir_;       ///< 数据根目录
    MacdStorage*   storage_;       ///< macd.db 存储管理器

    // 筛选控件
    QComboBox*     varietyCombo_;       ///< 品种下拉 (全部/单个品种)
    QCheckBox*     tradingOnlyCheck_;   ///< 「仅交易中」复选框
    QComboBox*     contractCombo_;      ///< 合约下拉 (数据库路径为 data)

    // EMA 参数控件
    QSpinBox*      fastSpin_;     ///< 快线周期 (2~200, 默认 6)
    QSpinBox*      slowSpin_;     ///< 慢线周期 (3~500, 默认 7)
    QSpinBox*      signalSpin_;   ///< 信号线周期 (2~200, 默认 4)

    // 操作控件
    QPushButton*   calcBtn_;       ///< 「计算 MACD」按钮
    QProgressBar*  progressBar_;   ///< 计算进度条 (7 周期 = 100%)

    // 数据展示控件
    QTableView*      tableView_;   ///< 12 列全景 MACD 表格
    MacdTableModel*   tableModel_;  ///< 表格数据模型 (虚拟渲染)
    QLabel*          summaryLabel_; ///< 统计摘要标签

    // 周期切换
    QVector<QPushButton*> periodBtns_;  ///< 7 个周期按钮 (1min~周线)
    QString               currentTf_ = "日线";  ///< 当前选中周期
    QButtonGroup*         periodGroup_;  ///< 周期按钮互斥组

    /// @brief 周期按钮点击 — 切换到对应周期的数据视图
    void onPeriodClicked(int id);

    /// @brief 「MACD 曲线图」按钮 — 打开多周期图表窗口
    void onShowChart();

    /// @brief 缓存当前加载的所有周期数据 (用于切换周期时零延迟切换)
    /// @details key=周期名 ("1min"/"日线"/"周线"), value=该周期的完整 MACD 序列
    QMap<QString, QVector<MacdRow>> cachedPeriodData_;

    bool hasData_ = false;  ///< 是否已有计算结果
    QPushButton*   chartBtn_ = nullptr;  ///< 「MACD 曲线图」按钮
};
