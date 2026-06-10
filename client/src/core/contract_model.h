// ==== contract_model.h - 合约树模型（头文件） ===============================================
//
// 模块职责:
//   提供面向 QTreeView 的合约品种树形数据模型，将 SQLite 合约数据库
//   组织为"品种 → 合约"的二级树结构。支持按交易状态过滤合约。
//
// 设计原则:
//   1. 标准 Qt Model/View 架构 — 继承 QAbstractItemModel，可无缝接入
//      QTreeView、QComboBox 等 Qt 视图组件
//   2. 懒加载元数据 — 仅在需要判断退市状态时打开 SQLite 读取 contract_info 表
//   3. 交易中模式 — 根据 contract_info.delist_date 过滤已退市合约
//
// 树结构:
//   Root ("所有品种")
//   ├── VarietyNode ("燃料油", variety="fu")
//   │   ├── ContractNode ("fu2305", variety="fu", contract="fu2305")
//   │   └── ContractNode ("fu2309", ...)
//   ├── VarietyNode ("甲醇", variety="ma")
//   │   └── ...
//   └── ...
//
// 依赖:
//   - sqlite3 (SQLite amalgamation) — 嵌入一份在构建路径下
//   - Qt5/Qt6 Core + Widgets
//
// 架构位置:
//   client/src/core/ — 核心数据层，被 views/ 中的 UI 组件使用
//
// ========================================================================================

#pragma once

#include <QAbstractItemModel>
#include <QStringList>
#include <QMap>
#include <QDate>

// ── 品种中文名映射 ──────────────────────────────────────────────────

/// 期货品种代码 → 中文名称的静态映射表
///
/// 用于将数据目录中的英文品种短码（如 "fu"、"sc"）转换为用户可读的
/// 中文名称显示在品种树节点上
inline QMap<QString, QString> varietyNames() {
    return {
        {"fu","燃料油"},{"ma","甲醇"},{"sc","原油"},{"rb","螺纹钢"},
        {"hc","热卷"},{"bu","沥青"},{"ao","氧化铝"},{"cf","棉花"},
        {"sa","纯碱"},{"fg","玻璃"},{"c","玉米"},{"pp","聚丙烯"}
    };
}

// ── 树节点类型 ─────────────────────────────────────────────────────

/// 树节点类型枚举
///
/// 用于 TreeNode::type 字段，标识节点在树中的层级角色
enum NodeType {
    RootNode,     ///< 根节点 — "所有品种"，树的顶层
    VarietyNode,  ///< 品种节点 — 如 "燃料油"、"螺纹钢"
    ContractNode  ///< 合约节点 — 如 "fu2305"、"rb2310"
};

/// 树节点结构体
///
/// 每个节点维护父指针和子节点列表，构成一棵非平衡多叉树。
/// 析构时自动通过 qDeleteAll 递归删除所有子节点。
struct TreeNode {
    NodeType type;                  ///< 节点类型（根/品种/合约）
    QString  name;                  ///< 显示名称（中文品种名或合约代码）
    QString  variety;              ///< 品种短码（varietyNode 和 contractNode 有值）
    QString  contract;             ///< 合约代码（仅 contractNode 有值）
    TreeNode* parent = nullptr;    ///< 父节点指针（根节点为 nullptr）
    QVector<TreeNode*> children;   ///< 子节点列表

    /// 递归析构所有子节点
    ~TreeNode() { qDeleteAll(children); }
};

// ── 合约树模型类 ────────────────────────────────────────────────────

/// ContractModel — 合约品种树形数据模型
///
/// 用于在 QTreeView 中展示合约筛选面板。将磁盘上的 SQLite 合约数据库
/// 文件组织成"品种 → 合约"的二级树状结构。
///
/// 使用方式:
///   auto* model = new ContractModel(dataDir, this);
///   treeView->setModel(model);
///   connect(model, &ContractModel::treeRebuilt, ...);  // 监听重建
///   model->setTradingOnly(true);  // 仅显示交易中的合约
///
/// 数据源:
///   扫描 dataDir/ 下每个品种子目录中的 *.db 文件，文件名为 {合约代码}.db
///
/// 性能考虑:
///   - buildTree() 遍历文件系统，每次 setTradingOnly() 触发完整重建
///   - 交易中模式需对每个合约打开 SQLite 查询 contract_info.delist_date
///   - 对于大量合约（>1000），建议在 UI 端做按需加载
class ContractModel : public QAbstractItemModel {
    Q_OBJECT
public:
    /// 构造函数 — 创建模型并立即构建树
    /// @param dataDir 合约数据目录路径（如 data/tqsdk/contracts/）
    /// @param parent  父 QObject（用于 Qt 生命周期管理）
    explicit ContractModel(const QString& dataDir, QObject* parent = nullptr);

    ~ContractModel() override;

    /// 设置是否仅显示交易中的合约
    /// @param on true 时过滤已退市合约，false 显示全部
    /// @note 切换模式会触发完整的 beginResetModel/endResetModel 周期
    void setTradingOnly(bool on);

    /// 查询当前是否处于"仅交易中"模式
    bool isTradingOnly() const { return tradingOnly_; }

    // ── QAbstractItemModel 虚函数实现 ──────────────────────────

    /// 创建 QModelIndex — 返回指定行列的模型索引
    /// @param row    行号（0-based）
    /// @param col    列号（本模型仅使用 1 列）
    /// @param parent 父索引，默认 QModelIndex() 表示根节点
    QModelIndex index(int row, int col, const QModelIndex& parent = {}) const override;

    /// 获取父索引 — 返回给定索引的父节点索引
    QModelIndex parent(const QModelIndex& index) const override;

    /// 获取子节点数量 — 返回给定索引下的行数
    int rowCount(const QModelIndex& parent = {}) const override;

    /// 列数始终为 1（树模型仅一列显示名称）
    int columnCount(const QModelIndex&) const override { return 1; }

    /// 获取显示数据 — 支持 Qt::DisplayRole 和 Qt::DecorationRole
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;

    // ── 业务方法 ────────────────────────────────────────────────

    /// 根据模型索引反查数据库文件完整路径
    /// @param index 合约节点索引（非合约节点返回空字符串）
    /// @return 完整路径如 "/path/to/data/fu/fu2305.db"
    QString dbPath(const QModelIndex& index) const;

signals:
    /// 树重建完成信号 — 在 setTradingOnly() 切换后发出
    void treeRebuilt();

private:
    /// 遍历数据目录，构建品种-合约树
    void buildTree();

    /// 将 QModelIndex 转换为内部 TreeNode 指针
    /// @note 无效索引返回根节点
    TreeNode* nodeFromIndex(const QModelIndex& index) const;

    /// 判断合约是否仍在交易（通过 contract_info.delist_date 与当前日期比较）
    /// @param dbPath 合约 SQLite 数据库完整路径
    /// @return true 表示退市日期 >= 今天（尚未退市或在交易中）
    bool isContractTrading(const QString& dbPath) const;

    // ── 成员变量 ───────────────────────────────────────────────

    QString dataDir_;           ///< 合约数据根目录路径
    TreeNode* root_ = nullptr;  ///< 树根节点（固定为 "所有品种"）
    bool tradingOnly_ = false;  ///< 是否仅显示交易中的合约
};
