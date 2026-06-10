// ==== contract_info_dialog.h ====================================================
// 模块: 视图层 — 合约行情快照浏览器
// Qt 组件体系位置: client/src/views/ → 继承 FramelessWindow
//
// 功能概述:
//   全量扫描 dataDir 下所有品种目录的 .db 文件，通过 QRunnable + QThreadPool
//   多线程并行读取每个合约的 daily 表最后 2 行行情数据 + contract_info 元数据，
//   汇总为 QTableWidget 行情快照 (17 列: 合约/品种/最新/涨跌/成交量/.../交易状态)。
//
// 性能特性:
//   - 并行扫描: QRunnable 线程池 (最多 8 线程, 按批分配)
//   - 自动刷新: QTimer 每 1 秒重新读取所有合约的最新行情
//   - 增量更新: refreshQuotes() 直接更新表格已有行, 不重建表格
//
// 筛选与排序:
//   - 文本过滤 (合约代码/品种名模糊匹配)
//   - 品种下拉筛选
//   - 主力合约过滤 (从 main_force_mapping.db 加载)
//   - 交易中合约过滤 (解析合约月度代码判断是否过期)
//   - 点击表头排序 (列值比较器)
//
// 依赖:
//   - DataReader — 合约数据读取 (data_reader.h)
//   - SQLite3 — 直接 C API 访问 daily/contract_info 表
//   - market_writer — 外部行情数据更新 (更新按钮触发)

#pragma once

#include "frameless_window.h"
#include "market_scan_task.h"   // MarketSnapshot + MarketScanTask
#include <QTableWidget>
#include <QProgressBar>
#include <QLabel>
#include <QPushButton>
#include <QThreadPool>
#include <QMutex>
#include <QAtomicInt>
#include <QVector>
#include <QString>
#include <QComboBox>
#include <QSet>
#include <QLineEdit>
#include <QTimer>

// ── 对话框 ────────────────────────────────────────────────────

/// @class ContractInfoDialog
/// @brief 合约行情快照浏览器 — 全量行情数据展示与管理
///
/// 继承链: ContractInfoDialog → FramelessWindow → QMainWindow
///
/// UI 布局:
///   ┌──────────────────────────────────────────────────────┐
///   │ 工具栏 (刷新/更新/自动刷新/主力/交易中/搜索/品种筛选/状态) │
///   ├──────────────────────────────────────────────────────┤
///   │  QTableWidget (17 列行情表格)                         │
///   │  合约|品种|最新|涨跌|成交量|涨跌%|日持仓|持仓量|开盘|     │
///   │  昨结算|昨收|沉淀资金|最高|最低|更新时间|交易时间|交易状态 │
///   └──────────────────────────────────────────────────────┘
///
/// 信号:
///   - contractDoubleClicked(dbPath, contractName) — 双击合约行时发出
class ContractInfoDialog : public FramelessWindow {
    Q_OBJECT
public:
    /// @brief 构造行情快照浏览器
    /// @param dataDir 数据根目录 (含 fu/ma/sc/... 品种子目录)
    /// @param parent 父窗口指针
    explicit ContractInfoDialog(const QString& dataDir, QWidget* parent = nullptr);

signals:
    /// @brief 用户双击某个合约行
    /// @param dbPath       数据库文件完整路径
    /// @param contractName 合约显示名
    void contractDoubleClicked(const QString& dbPath, const QString& contractName);

private slots:
    void onFilterChanged(const QString& text);    ///< 文本过滤变化
    void onVarietyChanged(int index);             ///< 品种下拉变化
    void onHeaderClicked(int section);            ///< 表头点击排序

private:
    // ── UI 构建 ──
    void setupUi();                              ///< 组装完整 UI 布局

    // ── 数据扫描 ──
    void startScan();                            ///< 启动并行全量扫描
    void onScanProgress();                       ///< 扫描进度回调 (QTimer)

    // ── 表格操作 ──
    void populateTable();                        ///< 填充 QTableWidget
    void applyFilters();                         ///< 应用过滤条件隐藏行

    // ── 行情刷新 ──
    void refreshQuotes();                        ///< 刷新所有合约最新行情
    void updateIndicator(bool ok);               ///< 更新行情状态指示灯

    // ── 功能切换 ──
    void onAutoRefreshToggled(bool checked);     ///< 自动刷新开关
    void onMainForceToggled(bool checked);       ///< 主力合约过滤开关
    void onTradingToggled(bool checked);         ///< 交易中合约过滤开关
    void loadMainForceContracts();               ///< 从 mapping db 加载主力合约列表

    // ── 成员变量 ──
    QString                dataDir_;             ///< 数据根目录
    QTableWidget*          table_;               ///< 17 列行情表格
    QProgressBar*          progressBar_;         ///< 扫描进度条
    QLabel*                statusLabel_;         ///< 状态标签
    QLabel*                indicatorLabel_ = nullptr;  ///< 行情指示灯 (🟢/🔴/⚪)
    QLineEdit*             filterEdit_;          ///< 文本过滤输入框
    QComboBox*             varietyCombo_;        ///< 品种下拉筛选
    QPushButton*           refreshBtn_;          ///< 重新扫描按钮
    QPushButton*           updateBtn_    = nullptr;   ///< 更新行情按钮
    QPushButton*           autoRefreshBtn_ = nullptr; ///< 自动刷新开关 (可选中)
    QPushButton*           mainForceBtn_ = nullptr;   ///< 主力合约过滤开关
    QPushButton*           tradingBtn_   = nullptr;   ///< 交易中合约过滤开关
    QVector<MarketSnapshot> results_;            ///< 全部合约快照 (主数据源)
    bool                   mainForceActive_ = false;  ///< 主力合约过滤是否激活
    bool                   tradingActive_   = false;  ///< 交易中过滤是否激活
    QSet<QString>          mainForceContracts_;       ///< 主力合约代码集合
    QAtomicInt             progress_{0};        ///< 扫描进度 (原子)
    QAtomicInt             cancelled_{0};       ///< 取消标志 (原子)
    int                    totalFiles_ = 0;     ///< 总文件数
    QMutex                 resultsMutex_;       ///< 结果写入锁
    QTimer*                progressTimer_ = nullptr;       ///< 扫描进度定时器 (80ms)
    QTimer*                autoRefreshTimer_ = nullptr;    ///< 自动刷新定时器 (1000ms)
};
