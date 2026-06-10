// ==== accordion_panel.cpp ==== accordion_panel.cpp ==== accordion_panel.cpp ====
// client/src/views/accordion_panel.cpp
// ============================================================================
// 实现文件：AccordionPanel 及内部类 — 手风琴式导航面板
// ============================================================================
// 本文件实现三个类：
//   • ModuleButton     — 导航子项按钮（Click → 发射 moduleClicked 信号）
//   • AccordionGroup   — 分组面板（折叠/展开动画 + 子项列表管理）
//   • AccordionPanel   — 面板容器（管理分组 + 滚动区域）
//
// 动画原理：
//   使用 QPropertyAnimation 驱动 AccordionGroup::contentHeight 属性，
//   该属性通过 setContentHeight → content_->setMaximumHeight() 控制内容区高度。
//   动画曲线为 QEasingCurve::InOutCubic，时长 250ms。
//
// 样式管理：
//   面板外观由 resources/style.qss 通过 ObjectName 选择器统一控制，
//   代码中不写内联样式，保持样式与逻辑的分离。
// ============================================================================

#include "accordion_panel.h"

// ═══════════════════════════════════════════════════════════════════════════
// ── ModuleButton 实现 ───────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造导航子项按钮
// 按钮文本格式："{图标}  {名称}"（emoji + 两个空格 + 中文名称）
// 固定高度 40px，使用手形光标指示可点击
ModuleButton::ModuleButton(const ModuleItem& item, QWidget* parent)
    : QPushButton(QString("%1  %2").arg(item.icon, item.name), parent)
    , id_(item.id)
{
    setCursor(Qt::PointingHandCursor);
    setFixedHeight(40);

    // 点击 → 发射 moduleClicked 信号（携带模块 ID）
    connect(this, &QPushButton::clicked, [this]() {
        emit moduleClicked(id_);
    });
}

// ═══════════════════════════════════════════════════════════════════════════
// ── AccordionGroup 实现 ─────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造分组面板
// 布局结构：
//   ┌─────────────────────┐
//   │  ▸ 📊 数据管理      │  ← arrowBtn_ (QPushButton, 头部按钮)
//   ├─────────────────────┤
//   │  📋  合约信息       │  ← ModuleButton (子项 1)
//   │  📈  K线图表        │  ← ModuleButton (子项 2)
//   │  ...                │  ← ...
//   └─────────────────────┘
// 初始状态为折叠（expanded_ = false），content_ 默认隐藏
AccordionGroup::AccordionGroup(const QString& icon, const QString& title,
                               const QVector<ModuleItem>& items, QWidget* parent)
    : QWidget(parent), icon_(icon), title_(title)
{
    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->setSpacing(0);

    // ── 头部按钮 ────────────────────────────────────────────────────────
    // 使用 QPushButton 作为可点击的头部，点击触发折叠/展开切换
    arrowBtn_ = new QPushButton(this);
    arrowBtn_->setCursor(Qt::PointingHandCursor);
    arrowBtn_->setFixedHeight(42);
    mainLayout->addWidget(arrowBtn_);

    // 点击头部 → 切换展开/折叠状态
    connect(arrowBtn_, &QPushButton::clicked,
            this, &AccordionGroup::toggleExpanded);

    // ── 内容区（子项按钮列表）──────────────────────────────────────────
    // content_ 是动画的目标控件：通过 setMaximumHeight() 的变化实现展开/折叠效果
    content_ = new QWidget(this);
    contentLayout_ = new QVBoxLayout(content_);
    contentLayout_->setContentsMargins(20, 0, 0, 0); // 左侧缩进 20px
    contentLayout_->setSpacing(0);
    mainLayout->addWidget(content_);

    // 创建所有子项按钮并连接到 ModuleButton::moduleClicked 信号
    for (const auto& item : items) {
        auto* btn = new ModuleButton(item, content_);
        contentLayout_->addWidget(btn);
        buttons_.append(btn);  // 缓存按钮引用（用于计算总高度）

        // 转发子项按钮的点击信号到分组级别
        connect(btn, &ModuleButton::moduleClicked,
            [this](const QString& id) {
                emit moduleClicked(id);
            });
    }

    // 更新头部显示（设置箭头 + 图标 + 标题文本）
    updateLayout();

    // 初始状态为折叠，隐藏内容区
    content_->setVisible(expanded_);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 折叠/展开逻辑 ───────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 切换展开状态的反转操作
// 动画进行中时忽略点击（防止快速双击导致的动画冲突）
void AccordionGroup::toggleExpanded() {
    if (animating_) return;
    setExpanded(!expanded_);
}

// 计算所有子项按钮的总高度（展开状态的目标高度）
// 遍历 buttons_ 列表，累加每个按钮的 sizeHint().height()
int AccordionGroup::fullContentHeight() const {
    int h = 0;
    for (auto* btn : buttons_)
        h += btn->sizeHint().height();
    return h;
}

// Q_PROPERTY 的 READ 函数：返回当前内容区高度
int AccordionGroup::contentHeight() const {
    return content_->maximumHeight();
}

// Q_PROPERTY 的 WRITE 函数：设置内容区高度（由 QPropertyAnimation 在每个帧中调用）
// 同时通知父级 AccordionPanel 更新布局，确保滚动区域正确计算
void AccordionGroup::setContentHeight(int h) {
    content_->setMaximumHeight(h);
    // 向上查找 AccordionPanel 并强制更新布局
    // parentWidget()->parentWidget() ：this → container_ → AccordionPanel
    if (auto* parent = qobject_cast<AccordionPanel*>(
            this->parentWidget()->parentWidget()))
        parent->updateGeometry();
}

// 动画完成后的收尾回调
// 折叠完成 → 隐藏内容区（setVisible(false)，完全不可见）
// 展开完成 → 解除高度限制（setMaximumHeight(QWIDGETSIZE_MAX)，允许自由增长）
void AccordionGroup::onAnimationFinished() {
    animating_ = false;
    if (!expanded_) {
        content_->setVisible(false);  // 折叠完成：隐藏内容，节省空间
    }
    // 展开完成后解除高度限制，允许内容随窗口大小自由增长
    if (expanded_) {
        content_->setMaximumHeight(QWIDGETSIZE_MAX);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 展开/折叠动画 ───────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════
// setExpanded 是分组折叠/展开的入口，完整动画流程：
//
//   【展开流程】expanded == true
//     1. 停止旧动画（若存在）
//     2. 设置 content_ 为可见，maximumHeight = 0（起始状态）
//     3. 创建/配置 QPropertyAnimation 驱动 contentHeight 从 0 → fullContentHeight
//     4. 动画完成后解除高度限制
//
//   【折叠流程】expanded == false
//     1. 停止旧动画（若存在）
//     2. content_ 当前 maximumHeight 为 fullContentHeight（或 QWIDGETSIZE_MAX）
//     3. 创建/配置 QPropertyAnimation 驱动 contentHeight 从当前值 → 0
//     4. 动画完成后隐藏 content_
//
// 动画参数：时长 250ms，缓动曲线 QEasingCurve::InOutCubic（加速→减速）
// ═══════════════════════════════════════════════════════════════════════════

void AccordionGroup::setExpanded(bool expanded) {
    // 状态未变化且不在动画中，无需操作
    if (expanded_ == expanded && !animating_) return;
    expanded_ = expanded;

    // 停止旧动画（若正在运行），避免动画冲突
    if (animation_ && animation_->state() == QAbstractAnimation::Running) {
        animation_->stop();
    }

    // 更新头部按钮文本（箭头方向 + 图标 + 标题）
    updateLayout();

    // 计算动画的起始和结束高度
    int startH = content_->maximumHeight();
    int endH = expanded ? fullContentHeight() : 0;

    // 展开前先显示内容区（设置为可见但高度为 0）
    if (expanded) {
        content_->setVisible(true);
        content_->setMaximumHeight(0);
        startH = 0;
        endH = fullContentHeight();
    }

    // 延迟创建动画对象（首次使用时创建）
    if (!animation_) {
        animation_ = new QPropertyAnimation(this, "contentHeight", this);
        animation_->setDuration(250);                         // 动画时长 250ms
        animation_->setEasingCurve(QEasingCurve::InOutCubic); // 缓动曲线
        connect(animation_, &QPropertyAnimation::finished,
                this, &AccordionGroup::onAnimationFinished);
    }

    animating_ = true;
    animation_->setStartValue(startH);
    animation_->setEndValue(endH);
    animation_->start();
}

// 更新头部按钮的显示文本
// 展开状态："▾ {图标}  {标题}"（向下箭头 + 图标 + 标题）
// 折叠状态："▸ {图标}  {标题}"（向右箭头 + 图标 + 标题）
void AccordionGroup::updateLayout() {
    arrowBtn_->setText(QString("%1 %2  %3")
        .arg(expanded_ ? "▾" : "▸")   // 箭头方向：展开▼ / 折叠▶
        .arg(icon_)                     // 分组图标
        .arg(title_));                  // 分组标题
}

// ═══════════════════════════════════════════════════════════════════════════
// ── AccordionPanel 实现 ──────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造手风琴面板容器
// 初始化 QScrollArea 可滚动属性 → 创建内容容器 → 布局中预加底部 stretch
AccordionPanel::AccordionPanel(QWidget* parent)
    : QScrollArea(parent)
{
    // 设置可滚动区域基本属性
    setWidgetResizable(true);                    // 内容 widgets 可调整大小
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // 隐藏水平滚动条
    setMinimumWidth(220);                        // 最小宽度约束
    setMaximumWidth(280);                        // 最大宽度约束

    // 创建内容容器
    container_ = new QWidget(this);
    container_->setObjectName("accordionContainer"); // ObjectName 供 QSS 选择器使用

    // 构建垂直布局：各分组 + 底部 stretch（弹性空间）
    layout_ = new QVBoxLayout(container_);
    layout_->setContentsMargins(0, 0, 0, 0);
    layout_->setSpacing(0);
    layout_->addStretch();  // 底部弹性空间：将分组向上推，避免稀疏分布

    setWidget(container_);
}

// 添加分组到面板
// 在底部 stretch 之前插入新的 AccordionGroup，
// 并连接其 moduleClicked 信号转发到面板级别
void AccordionPanel::addGroup(const QString& icon, const QString& title,
                              const QVector<ModuleItem>& items)
{
    // 创建分组面板
    auto* group = new AccordionGroup(icon, title, items, container_);
    groups_.append(group);

    // 在底部 stretch（layout_->count() - 1）之前插入新分组
    // layout_ 结构：[group0][group1]...[groupN][stretch]
    layout_->insertWidget(layout_->count() - 1, group);

    // 转发分组的 moduleClicked 信号到面板级别
    connect(group, &AccordionGroup::moduleClicked,
        [this](const QString& id) {
            emit moduleClicked(id);
        });
}
