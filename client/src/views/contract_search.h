// ==== contract_search.h =========================================================
// 模块: 视图层 — 合约快速搜索框
// Qt 组件体系位置: client/src/views/ → 继承 QWidget
//
// 功能概述:
//   提供合约代码/品种名的即时搜索功能，输入关键词后弹出下拉列表显示匹配结果。
//   采用评分排序算法，支持精确匹配、前缀匹配、包含匹配、中文名匹配四级权重。
//
// 交互模式:
//   1. 用户在 QLineEdit 输入 ≥2 个字符
//   2. onTextChanged 触发 → matchScore 评分排序 → 填充 QListWidget 弹窗
//   3. 弹窗定位在输入框正下方 (Qt::Popup 无边框模式)
//   4. 点击结果项 或 按回车 → emit contractSelected, 关闭弹窗
//
// 设计参考:
//   - FireClient CompleteComboBox 的即时过滤模式
//   - instrumentform 的输入→建议→选择交互流
//
// 性能:
//   - buildIndex() 在 refresh() / setDataDir() 时执行，建立 SearchResult 向量
//   - 搜索时仅进行内存评分排序 (O(n) 遍历 + O(n log n) 排序, n ≤ 数百)

#pragma once

#include <QWidget>
#include <QLineEdit>
#include <QListWidget>
#include <QVBoxLayout>
#include <QString>
#include <QVector>
#include <QDir>
#include <QFileInfo>

/// @struct SearchResult
/// @brief 合约搜索结果项
struct SearchResult {
    QString contract;   ///< 合约代码 (如 "FU2605")
    QString variety;    ///< 品种代码 (如 "fu")
    QString name;       ///< 显示名 (如 "燃料油2605") = 品种中文名 + 合约编号
    QString dbPath;     ///< 数据库完整路径 (如 "/data/fu/FU2605.db")
};

/// @class ContractSearch
/// @brief 合约快速搜索组件 — 输入即搜, 弹窗选择
///
/// 继承链: ContractSearch → QWidget
///
/// UI 布局:
///   ┌─────────────────────────────┐
///   │  QLineEdit (搜索输入框)       │
///   ├─────────────────────────────┤
///   │  QListWidget Popup (下拉弹窗) │  ← Qt::Popup 无边框独立窗口
///   │  项1: FU2605  FU  |  燃料油2605  │
///   │  项2: FU2606  FU  |  燃料油2606  │
///   └─────────────────────────────┘
///
/// 信号:
///   - contractSelected(dbPath, contractName) — 用户选中合约时发出
class ContractSearch : public QWidget {
    Q_OBJECT
public:
    /// @brief 构造搜索组件
    /// @param dataDir 数据根目录 (用于构建索引)
    /// @param parent 父控件
    explicit ContractSearch(const QString& dataDir, QWidget* parent = nullptr);

    /// @brief 切换数据目录并重建索引
    /// @param dataDir 新的数据根目录
    void setDataDir(const QString& dataDir);

    /// @brief 重建合约索引 (扫描 dataDir 下所有 .db 文件)
    void refresh();

signals:
    /// @brief 用户选中了一个搜索结果
    /// @param dbPath       数据库文件完整路径
    /// @param contractName 合约代码字符串
    void contractSelected(const QString& dbPath, const QString& contractName);

private slots:
    /// @brief 输入文本变化处理: 评分排序 → 更新弹窗
    /// @param text 当前输入框文本
    void onTextChanged(const QString& text);

    /// @brief 弹窗项被点击: 关闭弹窗 → 发出合约选中信号
    /// @param item 被点击的 QListWidgetItem
    void onItemClicked(QListWidgetItem* item);

private:
    /// @brief 扫描 dataDir_ 下所有品种目录的 .db 文件, 构建内存索引
    void buildIndex();

    /// @brief 将弹窗定位到输入框正下方并显示
    void showPopup();

    /// @brief 隐藏弹窗
    void hidePopup();

    /// @brief 计算搜索结果与关键词的匹配评分
    /// @param r       候选搜索结果
    /// @param keyword 搜索关键词 (已转大写)
    /// @return 匹配分 (100=精确匹配, 80=前缀, 60=包含, 40=中文名, 0=不匹配)
    /// @details 评分策略: 精确 > 前缀 > 包含 > 中文名
    int  matchScore(const SearchResult& r, const QString& keyword) const;

    // ── UI 组件 ──
    QLineEdit*   input_;              ///< 搜索输入框
    QListWidget* popup_;              ///< 下拉弹窗 (Qt::Popup 独立窗口)
    QString      dataDir_;            ///< 数据根目录
    QVector<SearchResult> index_;     ///< 内存索引 (全部合约)

    // ── 常量 ──
    static constexpr int POPUP_MAX = 12;   ///< 弹窗最多显示 12 条结果
    static constexpr int MIN_CHARS = 2;    ///< 最少输入 2 个字符才触发搜索
};
