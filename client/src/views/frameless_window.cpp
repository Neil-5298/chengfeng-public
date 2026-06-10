// ==== frameless_window.cpp ==== frameless_window.cpp ==== frameless_window.cpp ====
// client/src/views/frameless_window.cpp
// ============================================================================
// 实现文件：FramelessWindow — 无边框窗口基类
// ============================================================================
// 本文件实现无边框窗口的框架搭建、边缘缩放、右键菜单集成功能。
// 设计参考 FireClient FramelessSubWin 的无边框 + 八向缩放模式。
// ============================================================================

#include "frameless_window.h"
#include "title_bar.h"                 // 自定义标题栏组件
#include "../core/window_registry.h"   // 窗口注册表（多窗口管理）
#include <QEvent>
#include <QPushButton>
#include <QMouseEvent>
#include <QCursor>
#include <QApplication>
#include <QClipboard>

// ═══════════════════════════════════════════════════════════════════════════
// ── 构造 & 析构 ──────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造函数：设置无边框窗口标志 → 构建布局框架 → 注册到 WindowRegistry
// 窗口标志说明：
//   Qt::FramelessWindowHint — 移除系统默认标题栏和边框
//   Qt::Window              — 声明为独立顶层窗口（非子控件）
FramelessWindow::FramelessWindow(const QString& windowId, QWidget* parent)
    : QWidget(parent), windowId_(windowId)
{
    setupUi();

    // 自动注册到窗口注册表：WindowRegistry 维护所有活跃窗口列表，
    // 用于右键菜单中的窗口切换功能和窗口间通信
    QString className = QString::fromUtf8(metaObject()->className());
    WindowRegistry::instance().registerWindow(windowId_, windowTitle(), className);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── UI 框架构建 ──────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构建窗口的标准框架布局
// 垂直结构：TitleBar → MenuBar → ContentArea → StatusBar
// 设置透明背景属性和鼠标追踪，支持右键菜单的自定义弹出
void FramelessWindow::setupUi() {
    // ── 窗口标志 ────────────────────────────────────────────────────────
    // FramelessWindowHint: 移除系统默认标题栏和窗口边框
    // Window: 使此 QWidget 成为独立的顶层窗口
    setWindowFlags(Qt::FramelessWindowHint | Qt::Window);

    // WA_TranslucentBackground: 设为 false 以保留背景色（透明背景可能干扰渲染）
    setAttribute(Qt::WA_TranslucentBackground, false);

    // 启用鼠标追踪：即使未按下按钮也会接收 MouseMove 事件（边缘光标样式需要）
    setMouseTracking(true);

    // 使用自定义右键菜单（CustomContextMenu 策略）
    setContextMenuPolicy(Qt::CustomContextMenu);

    // 连接右键菜单请求信号
    connect(this, &QWidget::customContextMenuRequested,
            this, &FramelessWindow::showContextMenu);

    // ── 主布局 ──────────────────────────────────────────────────────────
    mainLayout_ = new QVBoxLayout(this);
    mainLayout_->setContentsMargins(0, 0, 0, 0);
    mainLayout_->setSpacing(0);

    // ① 自定义标题栏（图标 + 标题 + 最小化/最大化/关闭按钮）
    titleBar_ = new TitleBar(this);
    mainLayout_->addWidget(titleBar_);

    // ② 菜单栏（默认隐藏，子类通过 showMenuBar(true) 启用）
    menuBar_ = new QMenuBar(this);
    menuBar_->setObjectName("windowMenuBar"); // ObjectName 供 QSS 样式选择
    menuBar_->setVisible(false);
    mainLayout_->addWidget(menuBar_);

    // ③ 内容区域（子类通过 contentLayout() 添加业务控件）
    contentArea_ = new QWidget(this);
    contentArea_->setObjectName("contentArea");
    contentLayout_ = new QVBoxLayout(contentArea_);
    contentLayout_->setContentsMargins(0, 0, 0, 0);
    contentLayout_->setSpacing(0);
    mainLayout_->addWidget(contentArea_, 1);  // stretch=1，占据剩余空间

    // ④ 状态栏（默认隐藏，子类通过 showStatusBar(true) 启用）
    statusBar_ = new QStatusBar(this);
    statusBar_->setObjectName("windowStatusBar");
    statusBar_->setVisible(false);
    mainLayout_->addWidget(statusBar_);

    // ── 标题栏信号连接 ─────────────────────────────────────────────────
    // 将 TitleBar 的三个控制按钮信号连接到窗口操作
    connect(titleBar_, &TitleBar::minimizeClicked,
            this, &QWidget::showMinimized);
    connect(titleBar_, &TitleBar::maximizeClicked,
            this, &FramelessWindow::toggleMaximized);
    connect(titleBar_, &TitleBar::closeClicked,
            this, &QWidget::close);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 属性设置 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 设置窗口标题：同步更新自定义标题栏和系统窗口标题
void FramelessWindow::setWindowTitle(const QString& title) {
    titleBar_->setTitle(title);          // 更新自定义标题栏文本
    QWidget::setWindowTitle(title);      // 更新系统窗口标题（任务栏等使用）
}

// 设置窗口图标（emoji 文本方式）
// emoji 字符设置到 TitleBar 的图标标签
void FramelessWindow::setWindowIcon(const QString& emoji) {
    titleBar_->setIcon(emoji);
}

// 设置窗口图标（QIcon 方式，兼容 Qt 标准接口）
// QIcon 设置到系统窗口（任务栏等使用）
void FramelessWindow::setWindowIcon(const QIcon& icon) {
    QWidget::setWindowIcon(icon);
}

// 菜单栏/状态栏显隐控制
void FramelessWindow::showMenuBar(bool visible)   { menuBar_->setVisible(visible); }
void FramelessWindow::showStatusBar(bool visible) { statusBar_->setVisible(visible); }

// ═══════════════════════════════════════════════════════════════════════════
// ── 最大化/还原 ──────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 切换窗口最大化/还原状态
// 当前最大化 → showNormal() 恢复原始尺寸
// 当前正常   → showMaximized() 全屏显示
void FramelessWindow::toggleMaximized() {
    isMaximized() ? showNormal() : showMaximized();
}

// 窗口状态变化事件处理
// 检测 WindowStateChange 事件：最大化/还原时更新按钮图标
void FramelessWindow::changeEvent(QEvent* event) {
    QWidget::changeEvent(event);  // 先调用基类处理
    if (event->type() == QEvent::WindowStateChange)
        updateMaximizeButton();   // 刷新按钮文本（□ ↔ ❐）
}

// 更新最大化按钮的显示文本
// 正常状态显示 "□"（最大化图标）
// 最大化状态显示 "❐"（还原图标）
// 通过 TitleBar 中的 ObjectName "btnMaximize" 查找按钮
void FramelessWindow::updateMaximizeButton() {
    auto* btn = titleBar_->findChild<QPushButton*>("btnMaximize");
    if (btn) btn->setText(isMaximized() ? "❐" : "□");
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 右键菜单 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 显示右键菜单
// 通过 WindowRegistry 创建包含所有已注册窗口切换项的基础菜单，
// 再调用子类的 buildContextMenu() 追加自定义菜单项
void FramelessWindow::showContextMenu(const QPoint& pos) {
    auto& reg = WindowRegistry::instance();
    QMenu* menu = reg.createContextMenu(windowId_, this);  // 创建窗口切换基础菜单
    buildContextMenu(menu);  // 子类追加自定义菜单项
    menu->exec(mapToGlobal(pos)); // 在鼠标全局位置弹出
    delete menu;  // QMenu::exec() 是同步的，返回后可安全删除
}

// 构建右键菜单（虚函数，基类默认空实现）
// 子类重写此方法添加自己的菜单项
void FramelessWindow::buildContextMenu(QMenu* menu) {
    Q_UNUSED(menu);  // 默认无额外项
}

// 静态工具方法：在当前菜单底部追加窗口名称项
// 用于子控件在右键菜单中标识自己所属的顶层窗口
// 参数 childWidget: 任意子控件，取其顶层窗口的标题作为菜单项
void FramelessWindow::appendWindowName(QMenu* menu, QWidget* childWidget) {
    if (!childWidget) return;
    auto* topWin = childWidget->window();  // 获取顶层窗口
    if (!topWin) return;
    menu->addSeparator();
    QString title = topWin->windowTitle();
    auto* titleAction = menu->addAction(title);
    titleAction->setEnabled(false);  // 灰色不可点击，仅作为标识
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 边缘检测 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 根据鼠标位置检测窗口边缘类型
// 边缘宽度为 borderWidth_（默认 6px），四边和四角共 8 个方向
// 最大化时不检测边缘（返回 None），因为最大化窗口不可缩放
FramelessWindow::Edge FramelessWindow::detectEdge(const QPoint& pos) const {
    if (isMaximized()) return None;  // 最大化时禁用边缘缩放

    int x = pos.x(), y = pos.y();
    int w = width(), h = height();
    int bw = borderWidth_;  // 边框宽度

    // 检测是否在四边范围内
    bool l = x < bw;          // 左边缘
    bool r = x > w - bw;      // 右边缘
    bool t = y < bw;          // 上边缘
    bool b = y > h - bw;      // 下边缘

    // 四角优先（组合条件），然后是四边
    if (t && l) return TopLeft;      // 左上角
    if (t && r) return TopRight;     // 右上角
    if (b && l) return BottomLeft;   // 左下角
    if (b && r) return BottomRight;  // 右下角
    if (t)      return Top;          // 上边缘
    if (b)      return Bottom;       // 下边缘
    if (l)      return Left;         // 左边缘
    if (r)      return Right;        // 右边缘
    return None;                     // 窗口内部区域
}

// 根据边缘类型更新鼠标光标样式
void FramelessWindow::updateCursor(Edge edge) {
    switch (edge) {
    case Left:
    case Right:       setCursor(Qt::SizeHorCursor);     // ← → 水平调整箭头
    case Top:
    case Bottom:      setCursor(Qt::SizeVerCursor);     // ↕ 垂直调整箭头
    case TopLeft:
    case BottomRight: setCursor(Qt::SizeFDiagCursor);   // ↖↘ 对角线调整
    case TopRight:
    case BottomLeft:  setCursor(Qt::SizeBDiagCursor);   // ↗↙ 反对角线调整
    default:          setCursor(Qt::ArrowCursor);       // 默认箭头
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 缩放操作 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 开始缩放：记录初始状态
// 参数 edge:       缩放边缘类型（Left/Right/Top/Bottom/组合）
// 参数 globalPos:  鼠标按下时的全局坐标
void FramelessWindow::handleResizeStart(Edge edge, const QPoint& globalPos) {
    resizing_ = true;
    resizeEdge_ = edge;
    resizeLastPos_ = globalPos;   // 记录起始位置，用于计算位移增量
    resizeStartGeo_ = geometry(); // 记录起始窗口几何，用于确定缩放基准
}

// 执行缩放：根据鼠标位移增量更新窗口几何
// 参数 globalPos: 鼠标当前全局坐标
// 缩放逻辑（以左下角 BottomLeft 为例）：
//   delta = currentPos - lastPos
//   geo.setLeft(geo.left() + delta.x())   → 左边界跟随鼠标水平移动
//   geo.setBottom(geo.bottom() + delta.y()) → 下边界跟随鼠标垂直移动
// 其他方向的缩放同理，通过 Edge 位掩码判断哪些边界需要调整
void FramelessWindow::handleResizeMove(const QPoint& globalPos) {
    QPoint delta = globalPos - resizeLastPos_;  // 鼠标位移增量
    resizeLastPos_ = globalPos;                 // 更新上次位置

    QRect geo = geometry();
    // 使用位掩码检查各方向的缩放
    if (resizeEdge_ & Left)   { geo.setLeft(geo.left() + delta.x()); }
    if (resizeEdge_ & Right)  { geo.setRight(geo.right() + delta.x()); }
    if (resizeEdge_ & Top)    { geo.setTop(geo.top() + delta.y()); }
    if (resizeEdge_ & Bottom) { geo.setBottom(geo.bottom() + delta.y()); }

    setGeometry(geo);
}

// 结束缩放：清理缩放状态，恢复箭头光标
void FramelessWindow::handleResizeEnd() {
    resizing_ = false;
    resizeEdge_ = None;
    setCursor(Qt::ArrowCursor);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 事件分发 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 通用事件处理（重写 QWidget::event）
// 拦截鼠标事件以实现边缘缩放功能：
//   MousePress  → 检测边缘 → 开始缩放（如果鼠标在边缘区域）
//   MouseMove   → 缩放中：执行缩放 / 非缩放：更新光标样式
//   MouseRelease → 结束缩放
// 返回 true 表示事件已处理，false 表示继续传播给其他处理器
bool FramelessWindow::event(QEvent* e) {
    switch (e->type()) {

    // ── 鼠标按下：检测是否在边缘区域 ──────────────────────────────────
    case QEvent::MouseButtonPress: {
        auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::LeftButton && !resizing_) {
            Edge edge = detectEdge(me->pos());
            if (edge != None) {
                // 鼠标在边缘区域 → 开始缩放操作
                // 注意：Qt6 中 pos() 已废弃，使用 globalPosition() 获取全局坐标
                handleResizeStart(edge, me->globalPosition().toPoint());
                return true;  // 事件已处理，不再传播
            }
        }
        break;
    }

    // ── 鼠标移动：执行缩放或更新光标样式 ──────────────────────────────
    case QEvent::MouseMove: {
        auto* me = static_cast<QMouseEvent*>(e);
        if (resizing_) {
            // 缩放进行中 → 更新窗口几何
            handleResizeMove(me->globalPosition().toPoint());
            return true;
        }
        // 非缩放状态 → 更新光标样式（根据鼠标所在的边缘区域）
        updateCursor(detectEdge(me->pos()));
        break;
    }

    // ── 鼠标释放：结束缩放操作 ────────────────────────────────────────
    case QEvent::MouseButtonRelease: {
        auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() == Qt::LeftButton && resizing_) {
            handleResizeEnd();
            return true;
        }
        break;
    }

    default:
        break;
    }

    // 非边缘相关事件（或已传播到子控件的事件）→ 交给基类处理
    return QWidget::event(e);
}
