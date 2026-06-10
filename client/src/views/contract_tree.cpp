// ==== contract_tree.cpp =========================================================
// 模块: 视图层 — 合约树形浏览器 (实现)
//
// Qt Model/View 架构:
//   ContractModel (数据层) 提供:
//     - 两级树结构: 品种(VarietyNode) → 合约(ContractNode)
//     - TreeNode* internalPointer(), QModelIndex index(), QString dbPath()
//     - 数据驱动: 模型变更自动通知视图更新
//
//   ContractTree (视图层) 提供:
//     - QTreeView 的标准交互: 展开/折叠、缩进、动画
//     - 单击绑定 → onClicked() 提取合约路径
//     - 右键菜单 → 批量展开/收起
//
// Model/View 数据流:
//   ContractModel::dataChanged() → QTreeView::dataChanged() 槽 → 自动重绘
//   QTreeView::clicked(index)    → internalPointer() → TreeNode → emit contractSelected

#include "contract_tree.h"
#include "../core/contract_model.h"
#include <QHeaderView>
#include <QMenu>
#include <QContextMenuEvent>
#include <QApplication>
#include <QClipboard>

// ── 构造: 绑定 Model + 初始化视图属性 ───────────────

ContractTree::ContractTree(ContractModel* model, QWidget* parent)
    : QTreeView(parent)
{
    // 建立 Model/View 绑定 (核心)
    setModel(model);

    // 视图配置
    setHeaderHidden(true);                      // 树形视图不显示表头
    setAnimated(true);                          // 展开/折叠动画
    setIndentation(16);                         // 子节点缩进
    setContextMenuPolicy(Qt::DefaultContextMenu); // 启用右键菜单

    // 初始状态: 全部收起 (用户可按需展开)
    collapseAll();

    // 单击信号 → onClicked 槽
    // 注意: 使用 clicked 而非 doubleClicked, 因为树形控件传统上单击选中即触发
    connect(this, &QTreeView::clicked, this, &ContractTree::onClicked);
}

// ── onClicked: 单击节点处理 ─────────────────────

void ContractTree::onClicked(const QModelIndex& index) {
    // 通过 internalPointer 获取底层 TreeNode
    // ContractModel 的 index() 方法将 TreeNode* 存储在 QModelIndex 中
    auto* node = static_cast<TreeNode*>(index.internalPointer());

    // 仅合约节点触发信号 (忽略品种节点和根节点)
    if (node->type != ContractNode) return;

    // 通过 ContractModel::dbPath() 获取数据库文件路径
    QString dbPath = static_cast<ContractModel*>(model())->dbPath(index);
    emit contractSelected(dbPath, node->name);
}

// ── contextMenuEvent: 右键菜单 ──────────────────
//
// 菜单项:
//   1. 复制快捷键 — 将 "contract-viewer-contract-list" 复制到剪贴板
//      (供终端命令行快速切换到当前视图)
//   2. 分隔线
//   3. 📁 收起全部品种
//   4. 📂 展开全部品种

void ContractTree::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);

    // 菜单项 1: 复制视图快捷键
    auto* titleAction = menu.addAction("contract-viewer-contract-list");
    QObject::connect(titleAction, &QAction::triggered, []() {
        QApplication::clipboard()->setText("contract-viewer-contract-list");
    });
    menu.addSeparator();

    // 菜单项 2-3: 批量操作
    auto* collapseAction = menu.addAction("📁 收起全部品种");
    auto* expandAction   = menu.addAction("📂 展开全部品种");

    QAction* chosen = menu.exec(event->globalPos());
    if (chosen == collapseAction) {
        collapseAllVarieties();
    } else if (chosen == expandAction) {
        expandAllVarieties();
    }
}

// ── collapseAllVarieties: 收起所有品种节点 ───────
// 遍历根的直接子节点 (品种层), 逐一调用 collapse()

void ContractTree::collapseAllVarieties() {
    auto* m = static_cast<ContractModel*>(model());
    for (int i = 0; i < m->rowCount(); i++) {
        QModelIndex varietyIndex = m->index(i, 0);
        collapse(varietyIndex);
    }
}

// ── expandAllVarieties: 展开所有品种节点 ─────────

void ContractTree::expandAllVarieties() {
    auto* m = static_cast<ContractModel*>(model());
    for (int i = 0; i < m->rowCount(); i++) {
        QModelIndex varietyIndex = m->index(i, 0);
        expand(varietyIndex);
    }
}
