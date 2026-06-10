// ==== title_bar.cpp ==== title_bar.cpp ==== title_bar.cpp ====
// client/src/views/title_bar.cpp
// ============================================================================
// 实现文件：TitleBar — 自定义标题栏组件
// ============================================================================
// 本文件实现标题栏的 UI 构建、窗口操作信号发射和鼠标拖拽交互。
// 作为 FramelessWindow 框架的组成部分，替代系统默认标题栏。
// ============================================================================

#include "title_bar.h"
#include <QApplication>
#include <QWindow>

// ═══════════════════════════════════════════════════════════════════════════
// ── 构造 ─────────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造标题栏：设置 ObjectName (供 QSS 使用) → 固定高度 36px → 构建 UI
TitleBar::TitleBar(QWidget* parent) : QWidget(parent) {
    setupUi();
}

// ═══════════════════════════════════════════════════════════════════════════
// ── UI 构建 ──────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构建标题栏的完整 UI 布局
// 水平布局（从左到右）：
//   [图标 24px] [间距 6px] [标题文本] ← 左侧区域
//   [stretch ← 弹性空间，自动填充中间空白]
//   [最小化 36x28] [最大化 36x28] [关闭 36x28] ← 右侧控制按钮
//
// 图标/标题设置 WA_TransparentForMouseEvents → 鼠标穿透到标题栏 → startSystemMove()
void TitleBar::setupUi() {
    // 设置 ObjectName 供 QSS 选择器使用（如 #titleBar { background: ... }）
    setObjectName("titleBar");
    setFixedHeight(36);           // 固定高度 36px
    setCursor(Qt::ArrowCursor);   // 标题栏显示箭头光标（拖拽区域不使用特殊光标）

    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(10, 0, 0, 0);  // 左侧内边距 10px
    layout->setSpacing(0);

    // ── 左侧：图标 + 标题 ──────────────────────────────────────────────
    // 图标标签：固定 24x24，居中对齐，设置鼠标穿透属性
    iconLabel_ = new QLabel("🌊", this);  // 默认图标为海浪 emoji
    iconLabel_->setObjectName("titleBarIcon");
    iconLabel_->setFixedSize(24, 24);
    iconLabel_->setAlignment(Qt::AlignCenter);

    // ★ 关键：设置 WA_TransparentForMouseEvents 让鼠标事件穿透图标
    //    这样在图标上点击/拖拽时，事件会落到 TitleBar 的 mousePressEvent，
    //    从而触发 startSystemMove() 窗口拖拽
    iconLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(iconLabel_);

    layout->addSpacing(6);  // 图标与标题间距

    // 标题标签：显示窗口名称文本
    titleLabel_ = new QLabel("乘风系统", this);  // 默认标题
    titleLabel_->setObjectName("titleBarTitle");

    // ★ 同样设置鼠标穿透：标题文本上拖拽也能移动窗口
    titleLabel_->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(titleLabel_);

    // 弹性空间：将右侧按钮推到标题栏最右边
    layout->addStretch();

    // ── 右侧：窗口控制按钮 ──────────────────────────────────────────────
    // 按钮工厂 lambda：创建统一尺寸（36x28）的扁平按钮，设置 ObjectName 供 QSS 选择
    auto makeBtn = [&](const QString& text, const QString& objName) {
        auto* btn = new QPushButton(text, this);
        btn->setObjectName(objName);
        btn->setFixedSize(36, 28);          // 统一按钮尺寸
        btn->setCursor(Qt::PointingHandCursor); // 悬停时显示手形光标
        btn->setFlat(true);                 // 扁平样式（无凸起边框）
        return btn;
    };

    // 最小化按钮：显示 "─" 符号
    btnMinimize_ = makeBtn("─", "btnMinimize");
    // 最大化按钮：显示 "□" 符号（最大化后 FramelessWindow 会改为 "❐"）
    btnMaximize_ = makeBtn("□", "btnMaximize");
    // 关闭按钮：显示 "✕" 符号
    btnClose_    = makeBtn("✕", "btnClose");

    layout->addWidget(btnMinimize_);
    layout->addWidget(btnMaximize_);
    layout->addWidget(btnClose_);

    // ── 按钮信号连接 ───────────────────────────────────────────────────
    // 三个按钮的 clicked 信号直接映射到 TitleBar 的对应信号，
    // 由 FramelessWindow 在更上层连接到实际的窗口操作
    connect(btnMinimize_, &QPushButton::clicked,
            this, &TitleBar::minimizeClicked);
    connect(btnMaximize_, &QPushButton::clicked,
            this, &TitleBar::maximizeClicked);
    connect(btnClose_,    &QPushButton::clicked,
            this, &TitleBar::closeClicked);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 标题/图标设置 ────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 设置标题栏显示的窗口标题文本
void TitleBar::setTitle(const QString& title) {
    titleLabel_->setText(title);
}

// 设置标题栏显示的窗口图标（emoji 文本）
void TitleBar::setIcon(const QString& icon) {
    iconLabel_->setText(icon);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 鼠标事件：窗口拖拽 + 双击最大化 ─────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 鼠标按下事件 → 触发系统级窗口拖拽
// 工作原理：
//   1. 图标和标题标签设置了 WA_TransparentForMouseEvents，
//      因此这两个标签上的鼠标事件会"穿透"，落入 TitleBar 的 mousePressEvent
//   2. 按钮（最小化/最大化/关闭）没有穿透属性，它们的点击事件正常处理
//   3. 只有标题栏空白区域（包括图标和标题位置）的点击才会触发拖拽
//   4. windowHandle()->startSystemMove() 是 Qt 提供的系统级拖拽 API，
//      在 Windows 上使用 WM_SYSCOMMAND，在 Linux 上使用 XDG 协议
void TitleBar::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        // 图标和标题已设置 WA_TransparentForMouseEvents，
        // 所以只有空白区域和按钮会到这里
        // 按钮通过自己的 event() 正常处理点击，不会进入此方法
        // （因为按钮在标题栏上层，事件优先派发给按钮）
        if (auto* wh = window()->windowHandle()) {
            wh->startSystemMove();  // 开始系统级窗口拖拽
        }
    }
}

// 鼠标双击事件 → 发射最大化/还原信号
// 双击标题栏空白区域切换窗口最大化/还原状态（模仿 Windows / macOS 习惯）
void TitleBar::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        emit maximizeClicked();  // 信号由 FramelessWindow 连接到 toggleMaximized()
    }
}
