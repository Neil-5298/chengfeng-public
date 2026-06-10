// ==== contract_model.cpp - 合约树模型（实现） ===============================================
//
// 实现合约品种树的构建与 Qt Model/View 协议操作。
//
// 核心流程:
//   1. 构造函数 → 创建根节点 → buildTree() 扫描数据目录
//   2. setTradingOnly() → 通知 Qt 视图重置 → 重建树 → 发出 treeRebuilt()
//   3. buildTree() → 遍历 dataDir/{variety}/*.db → 分类构建节点
//
// 目录结构假定:
//   dataDir/
//   ├── fu/          (燃料油)
//   │   ├── fu2305.db
//   │   └── fu2309.db
//   ├── sc/          (原油)
//   │   └── ...
//   └── ...
//
// 边界条件:
//   - 空目录 → 树仅含根节点
//   - 品种子目录为空 → 该品种不显示
//   - 所有合约已退市 + 交易中模式 → 该品种不显示
//   - SQLite 打开失败 → 视为非交易品种，在交易中模式下过滤
//   - contract_info 不存在 delist_date → 视为非交易品种
//
// ========================================================================================

#include "contract_model.h"
#include "sqlite3.h"
#include <QDir>
#include <QFileInfo>
#include <QDate>

// ── 构造与析构 ──────────────────────────────────────────────────────

// 构造合约树模型
// 初始化根节点后立即调用 buildTree() 完成首次树构建。
// dataDir 应为包含品种子目录的根路径，如 "data/tqsdk/contracts"。
ContractModel::ContractModel(const QString& dataDir, QObject* parent)
    : QAbstractItemModel(parent), dataDir_(dataDir)
{
    root_ = new TreeNode{RootNode, "所有品种", "", ""};
    buildTree();
}

ContractModel::~ContractModel() { delete root_; }

// ── 交易模式切换 ────────────────────────────────────────────────────

// 切换"仅显示交易中合约"模式
// 触发完整的模型重置：通知所有连接的视图，删除旧树，重建新树。
// 由于 model reset 开销较大，避免频繁切换。
void ContractModel::setTradingOnly(bool on) {
    if (tradingOnly_ == on) return;
    tradingOnly_ = on;
    beginResetModel();  // 通知 Qt 视图即将重置
    delete root_;
    root_ = new TreeNode{RootNode, "所有品种", "", ""};
    buildTree();
    endResetModel();    // 通知 Qt 视图重建完成
    emit treeRebuilt();
}

// ── 交易状态判断 ────────────────────────────────────────────────────

// 通过读取 contract_info 表中的 delist_date 判断合约是否仍在交易
// 算法: 比较 delist_date >= today，若退市日期尚未到达或为空即为交易中
//
// 注意: 此方法为每个合约单独打开 SQLite 文件，在合约数量较多时
// 会有一定 I/O 开销。每次 setTradingOnly() 切换都会全量重新检测。
bool ContractModel::isContractTrading(const QString& dbPath) const {
    // 以只读模式打开合约数据库
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        if (db) sqlite3_close(db);
        return false;  // 无法打开视为非交易中
    }

    // 查询 contract_info 表获取退市日期
    QString delistDate;
    const char* sql = "SELECT value FROM contract_info WHERE key='delist_date'";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            const char* val = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
            if (val) delistDate = QString::fromUtf8(val);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);

    if (delistDate.isEmpty()) return false;  // 无退市日期 → 信息不完整，过滤
    // 日期比较: 格式为 yyyyMMdd，如 "20231229"
    return QDate::fromString(delistDate, "yyyyMMdd") >= QDate::currentDate();
}

// ── 树构建 ──────────────────────────────────────────────────────────

// 构建品种-合约树
//
// 算法:
//   1. 遍历 varietyNames() 中的所有已知品种
//   2. 检查 dataDir/{variety}/ 目录是否存在
//   3. 列出该目录下所有 *.db 文件（按文件名倒序排列）
//   4. 文件名去 .db 后缀得到合约代码
//   5. 若 tradingOnly_ 模式，检查合约是否仍在交易
//   6. 仅添加包含至少一个合约的品种节点
//
// 文件名排序: QDir::Name | QDir::Reversed 使合约按代码降序排列，
//             新合约（较大月份）靠前显示
void ContractModel::buildTree() {
    QDir dir(dataDir_);
    auto names = varietyNames();

    for (const QString& variety : names.keys()) {
        QString vDir = dataDir_ + "/" + variety;
        if (!QDir(vDir).exists()) continue;  // 该品种数据目录不存在，跳过

        auto* vNode = new TreeNode{VarietyNode, names[variety], variety, "", root_};

        QDir d(vDir);
        // 列出所有 .db 文件，按名称倒序（新合约在前）
        auto dbs = d.entryList({"*.db"}, QDir::Files, QDir::Name | QDir::Reversed);
        for (const QString& db : dbs) {
            QString contract = db.chopped(3);  // 去掉 ".db" 后缀 → 如 "fu2305"
            QString dbPath = vDir + "/" + db;

            // 交易中模式：过滤已退市合约
            if (tradingOnly_ && !isContractTrading(dbPath))
                continue;

            auto* cNode = new TreeNode{ContractNode, contract, variety, contract, vNode};
            vNode->children.append(cNode);
        }

        // 只添加有合约的品种节点（空品种不显示）
        if (!vNode->children.isEmpty())
            root_->children.append(vNode);
        else
            delete vNode;
    }
}

// ── Qt Model/View 协议实现 ─────────────────────────────────────────

// 将 QModelIndex 反解为内部 TreeNode 指针
// 无效索引（isValid() == false）固定返回根节点
TreeNode* ContractModel::nodeFromIndex(const QModelIndex& index) const {
    if (!index.isValid()) return root_;
    return static_cast<TreeNode*>(index.internalPointer());
}

// 根据父索引和行列号创建子节点的 QModelIndex
// 内部通过 createIndex() 将 TreeNode* 存入 internalPointer
QModelIndex ContractModel::index(int row, int col, const QModelIndex& parent) const {
    auto* parentNode = nodeFromIndex(parent);
    if (row < 0 || row >= parentNode->children.size()) return {};
    return createIndex(row, col, parentNode->children[row]);
}

// 计算父索引
// 根节点（parent == nullptr 或 parent == root_）返回无效索引
// 否则定位到祖父节点的子列表位置
QModelIndex ContractModel::parent(const QModelIndex& index) const {
    auto* node = nodeFromIndex(index);
    if (!node->parent || node->parent == root_) return {};  // 顶层节点 → 无父索引
    auto* grandpa = node->parent->parent;  // 祖父节点
    int row = grandpa ? grandpa->children.indexOf(node->parent) : 0;
    return createIndex(row, 0, node->parent);
}

// 返回子节点数量
int ContractModel::rowCount(const QModelIndex& parent) const {
    return nodeFromIndex(parent)->children.size();
}

// 返回 Qt::DisplayRole（节点名称）和 Qt::DecorationRole（emoji 图标）
// 品种节点 → 📁 文件夹图标，合约节点 → 📄 文件图标
QVariant ContractModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid()) return {};
    auto* node = nodeFromIndex(index);
    if (role == Qt::DisplayRole) return node->name;

    if (role == Qt::DecorationRole) {
        return node->type == ContractNode ? "📄" : "📁";
    }
    return {};
}

// ── 业务方法 ────────────────────────────────────────────────────────

// 根据合约节点索引反查 SQLite 数据库完整路径
// 格式: dataDir/variety/contract.db
// 非合约节点返回空字符串
QString ContractModel::dbPath(const QModelIndex& index) const {
    auto* node = nodeFromIndex(index);
    if (node->type != ContractNode) return {};
    return dataDir_ + "/" + node->variety + "/" + node->contract + ".db";
}
