// ==== accordion_panel.h ==== accordion_panel.h ==== accordion_panel.h ====
// client/src/views/accordion_panel.h
// ============================================================================
// 模块名称：AccordionPanel — 手风琴式导航面板（仿微信分组列表）
// ============================================================================
// 所属层次：View 层（表现层）— 自定义控件组件
// 继承关系：AccordionPanel → QScrollArea → QAbstractScrollArea → QFrame → QWidget
// 体系位置：MainLauncher 左侧导航区域的专用控件，提供分组折叠式功能入口
//
// ── 核心职责 ──────────────────────────────────────────────────────────────
//  1. 分组折叠：按"数据管理 / 策略研究 / 回测系统管理 / 系统工具"等分组组织导航项
//  2. 动画过渡：折叠/展开时使用 QPropertyAnimation 实现 250ms 的 InOutCubic 平滑动画
//  3. 模块分发：用户点击子项按钮 → 发射 moduleClicked(id) 信号 → MainLauncher 路由
//  4. 样式管理：外观由 resources/style.qss 统一管理，代码中不写内联样式，保持分离
//
// ── 组件层级结构 ─────────────────────────────────────────────────────────
//
//  AccordionPanel (QScrollArea)       ← 可滚动容器，宽度 220-280px
//  └─ container_ (QWidget)           ← 内容容器
//     ├─ AccordionGroup              ← 分组 1（如"数据管理"）
//     │  ├─ header_ (QPushButton)    ← 分组头部（点击折叠/展开）
//     │  └─ content_ (QWidget)       ← 子项列表（可折叠）
//     │     ├─ ModuleButton          ← 子项按钮（如"合约信息"）
//     │     ├─ ModuleButton          ← ...
//     │     └─ ...
//     ├─ AccordionGroup              ← 分组 2（如"策略研究"）
//     │  └─ ...
//     ├─ ...                         ← 更多分组
//     └─ stretch                     ← 底部弹性空间（保持自然布局）
//
// ── 动画实现原理 ─────────────────────────────────────────────────────────
//  AccordionGroup 使用 Q_PROPERTY(contentHeight int) 将 contentHeight 属性
//  暴露给 QPropertyAnimation。动画驱动 content_->setMaximumHeight() 的线性插值：
//    折叠 → 展开：height 从 0 渐变到 fullContentHeight()
//    展开 → 折叠：height 从 fullContentHeight() 渐变到 0
//  展开完成后调用 content_->setMaximumHeight(QWIDGETSIZE_MAX) 解除高度限制，
//  以允许内容随窗口自由增长。
//
// ── QSS 样式架构 ─────────────────────────────────────────────────────────
//  样式定义在 resources/style.qss 文件中，使用 ObjectName 选择器：
//    #accordionContainer  — 面板容器背景色
//    .accordionGroup      — 分组容器（由代码动态设置）
//    .accordionHeader     — 分组头部按钮（箭头图标 + 标题）
//    .accordionModule     — 子项按钮（emoji 图标 + 模块名称）
//  关键样式特征：Catppuccin Mocha 暗色主题配色，hover 高亮交互反馈
// ============================================================================

#pragma once

#include <QWidget>
#include <QVBoxLayout>
#include <QScrollArea>
#include <QPushButton>
#include <QLabel>
#include <QVector>
#include <QPropertyAnimation>
#include <QParallelAnimationGroup>
#include <QMouseEvent>

// ═══════════════════════════════════════════════════════════════════════════
// 数据结构：ModuleItem — 导航模块项的描述信息
// ═══════════════════════════════════════════════════════════════════════════
struct ModuleItem {
    QString id;       ///< 模块唯一标识字符串（如 "contract-info", "sync-log" 等）
    QString icon;     ///< emoji 图标文本（如 "📋", "📊", "🕯️"）
    QString name;     ///< 模块显示名称（中文，如 "合约信息", "K线图表"）
};

// ═══════════════════════════════════════════════════════════════════════════
// 类名：ModuleButton — 手风琴导航子项按钮
// =========================================================================
// 职责：单个导航模块的点击入口，组合 emoji 图标和模块名称显示
// 继承：QPushButton — 标准按钮控件
// 信号：moduleClicked(id) — 点击时携带模块 ID 向上层传递
// ═══════════════════════════════════════════════════════════════════════════
class ModuleButton : public QPushButton {
    Q_OBJECT

public:
    /// @brief 构造模块按钮
    /// @param item    模块描述信息（id + icon + name）
    /// @param parent  父控件指针
    explicit ModuleButton(const ModuleItem& item, QWidget* parent = nullptr);

signals:
    /// @brief 模块按钮被点击时发射
    /// @param id  模块唯一标识字符串
    void moduleClicked(const QString& id);

private:
    QString id_; ///< 存储模块标识，信号发射时使用
};

// ═══════════════════════════════════════════════════════════════════════════
// 类名：AccordionGroup — 手风琴分组面板
// =========================================================================
// 职责：管理一个分组（如"数据管理"）的折叠/展开动画和子项列表
// 继承：QWidget — 基础控件
//
// ── Q_PROPERTY 说明 ──────────────────────────────────────────────────────
//  contentHeight 属性使 QPropertyAnimation 能够驱动 content_ 的 maximumHeight
//  从 0 → fullContentHeight（展开）或 fullContentHeight → 0（折叠），
//  实现平滑的高度过渡动画。
//
// ── 关键信号/槽 ──────────────────────────────────────────────────────────
//  信号：moduleClicked(id) — 子项按钮被点击时转发
//  槽：  onAnimationFinished() — 动画结束后收尾（隐藏/解除高度限制）
// ═══════════════════════════════════════════════════════════════════════════
class AccordionGroup : public QWidget {
    Q_OBJECT
    Q_PROPERTY(int contentHeight READ contentHeight WRITE setContentHeight)

public:
    /// @brief 构造分组面板
    /// @param icon    分组图标（emoji 文本，如 "📊"）
    /// @param title   分组标题（如 "数据管理"）
    /// @param items   该分组下的子模块列表
    /// @param parent  父控件指针
    AccordionGroup(const QString& icon, const QString& title,
                   const QVector<ModuleItem>& items, QWidget* parent = nullptr);

    /// @brief 设置分组展开/折叠状态（带动画过渡）
    /// @param expanded  true=展开动画 / false=折叠动画
    /// @details 动画期间设置 animating_ = true 阻止重复触发；
    ///          使用 QPropertyAnimation 驱动 contentHeight 从当前值渐变到目标值
    void setExpanded(bool expanded);

    /// @brief 获取当前内容区的高度（用于 Q_PROPERTY 的 READ 函数）
    /// @return content_ 的 maximumHeight 值
    int contentHeight() const;

    /// @brief 设置内容区高度（用于 Q_PROPERTY 的 WRITE 函数，由动画驱动自动调用）
    /// @param h  目标高度值
    void setContentHeight(int h);

signals:
    /// @brief 分组的子项按钮被点击时发射
    /// @param id  被点击模块的唯一标识
    void moduleClicked(const QString& id);

private slots:
    /// @brief 折叠/展开动画完成后的收尾处理
    /// @details 折叠完成 → 隐藏 content_（节省空间）
    ///          展开完成 → 解除高度限制（maximumHeight = QWIDGETSIZE_MAX）
    void onAnimationFinished();

private:
    /// @brief 反转当前展开状态（由头部按钮点击触发）
    /// @details 动画进行中无法触发，避免动画冲突
    void toggleExpanded();

    /// @brief 更新头部按钮显示（箭头方向 + 图标 + 标题）
    /// @details 展开状态显示 "▾"，折叠状态显示 "▸"
    void updateLayout();

    /// @brief 计算所有子项按钮的总高度（展开时的目标高度）
    /// @return 所有 ModuleButton 的 sizeHint().height() 之和
    int fullContentHeight() const;

    // ── 成员变量 ─────────────────────────────────────────────────────────
    QString     icon_;           ///< 分组图标（emoji 文本）
    QString     title_;          ///< 分组标题
    bool        expanded_ = false; ///< 当前展开状态（true=展开, false=折叠）
    bool        animating_ = false; ///< 动画进行中标志（防止重复触发）
    QWidget*    header_;         ///< 分组头部按钮容器
    QWidget*    content_;        ///< 子项内容区（参与动画的目标控件）
    QVBoxLayout* contentLayout_; ///< 内容区的布局管理器
    QPushButton* arrowBtn_;      ///< 分组头部按钮（带箭头图标）
    QVector<ModuleButton*> buttons_; ///< 该分组下的所有子项按钮
    QPropertyAnimation* animation_ = nullptr; ///< 折叠/展开动画对象
};

// ═══════════════════════════════════════════════════════════════════════════
// 类名：AccordionPanel — 手风琴式导航面板容器
// =========================================================================
// 职责：管理所有 AccordionGroup 分组，提供 addGroup() 接口供外部添加分组，
//       作为 QScrollArea 提供垂直滚动能力，适应分组数量超出可见区域的情况
// 继承：QScrollArea — 可滚动容器
// 信号：moduleClicked(id) — 转发自任意分组子项按钮的点击事件
//
// ── 使用方式 ─────────────────────────────────────────────────────────────
//   AccordionPanel* panel = new AccordionPanel(this);
//   panel->addGroup("📊", "数据管理", {
//       {"contract-info", "📋", "合约信息"},
//       {"contract-viewer", "📈", "K线图表"},
//   });
//   connect(panel, &AccordionPanel::moduleClicked, this, &MyClass::onModuleClicked);
// ═══════════════════════════════════════════════════════════════════════════
class AccordionPanel : public QScrollArea {
    Q_OBJECT

public:
    /// @brief 构造手风琴面板
    /// @param parent  父控件指针
    /// @details 初始化时可滚动区域、隐藏水平滚动条、设置宽度范围（220-280px）、
    ///          创建内容容器并在底部添加弹性空间（stretch）
    explicit AccordionPanel(QWidget* parent = nullptr);

    /// @brief 添加一个分组到面板中
    /// @param icon    分组图标（emoji 文本）
    /// @param title   分组标题
    /// @param items   该分组下的子模块列表（ModuleItem 向量）
    /// @details 在底部 stretch 之前插入新的 AccordionGroup，
    ///          并自动连接 group->moduleClicked 信号转发到面板级 signal
    void addGroup(const QString& icon, const QString& title,
                  const QVector<ModuleItem>& items);

signals:
    /// @brief 任意模块按钮被点击时发射（转发自 AccordionGroup）
    /// @param id  被点击模块的唯一标识字符串
    void moduleClicked(const QString& id);

private:
    QWidget*    container_;        ///< 可滚动内容容器（实际持有所有分组）
    QVBoxLayout* layout_;          ///< 内容容器的布局管理器
    QVector<AccordionGroup*> groups_; ///< 所有分组面板的引用列表
};
