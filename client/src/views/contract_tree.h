// ==== contract_tree.h ===========================================================
// 模块: 视图层 — 合约树形浏览器
// Qt 组件体系位置: client/src/views/ → 继承 QTreeView
//
// 使用 Qt Model/View 架构:
//   数据模型: ContractModel (QAbstractItemModel 派生, 见 core/contract_model.h)
//             — 两级树: 品种(根节点) → 合约(子节点)
//             — TreeNode 结构体支持多种节点类型 (VarietyNode / ContractNode)
//   视图:     ContractTree → QTreeView
//             — 绑定 ContractModel, 通过 setModel() 建立数据-视图连接
//             — 响应点击事件定位合约
//   代理:     默认 QStyledItemDelegate (无需自定义渲染)
//
// 信号接口:
//   contractSelected(dbPath, name) — 用户选中合约时发出
//   供主窗口 MainWindow 连接, 加载对应的 K 线数据
//
// 右键菜单:
//   - 复制终端快捷键 (contract-viewer-contract-list)
//   - 📁 收起全部品种
//   - 📂 展开全部品种

#pragma once
#include <QTreeView>
class ContractModel;

/// @class ContractTree
/// @brief 合约树形浏览器 — QTreeView + ContractModel 的 Model/View 绑定
///
/// 继承链: ContractTree → QTreeView → QAbstractItemView → QWidget
///
/// 树结构:
///   🌳 根 (invisible)
///   ├── 📁 燃料油
///   │   ├── 📄 FU2605
///   │   ├── 📄 FU2606
///   │   └── ...
///   ├── 📁 甲醇
///   └── ...
///
/// 交互:
///   - 单击合约节点 → emit contractSelected(dbPath, name)
///   - 右键空白区域 → 弹出展开/收起菜单
class ContractTree : public QTreeView {
    Q_OBJECT
public:
    /// @brief 构造合约树视图
    /// @param model ContractModel 实例 (需预先填充数据)
    /// @param parent 父控件
    explicit ContractTree(ContractModel* model, QWidget* parent = nullptr);

signals:
    /// @brief 用户选中了一个合约节点
    /// @param dbPath 数据库文件路径 (如 "/data/fu/FU2605.db")
    /// @param name   合约显示名称 (如 "燃料油2605")
    void contractSelected(const QString& dbPath, const QString& name);

protected:
    /// @brief 右键菜单事件处理
    /// @param event 上下文菜单事件
    /// @details 弹出菜单包含: 复制快捷键 / 展开全部 / 收起全部
    void contextMenuEvent(QContextMenuEvent* event) override;

private:
    /// @brief 单击节点处理: 判断节点类型, 合约节点发出 contractSelected 信号
    /// @param index 被点击的模型索引
    void onClicked(const QModelIndex& index);

    /// @brief 收起所有品种节点 (仅收起根的直接子节点)
    void collapseAllVarieties();

    /// @brief 展开所有品种节点
    void expandAllVarieties();
};
