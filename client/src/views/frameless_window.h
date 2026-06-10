// ==== frameless_window.h ==== frameless_window.h ==== frameless_window.h ====
// client/src/views/frameless_window.h
// ============================================================================
// 模块名称：FramelessWindow — 无边框窗口基类
// ============================================================================
// 所属层次：View 层（表现层）— 窗口框架基类
// 继承关系：FramelessWindow → QWidget
// 系统位置：整个项目所有顶层窗口的公共基类，提供统一的窗口框架
// 设计参考：FireClient FramelessSubWin 的无边框 + 边缘缩放设计模式
//
// ── 核心职责 ──────────────────────────────────────────────────────────────
//  1. 无边框窗口：通过 Qt::FramelessWindowHint 移除系统标题栏，
//     使用自定义 TitleBar 替代，实现完全可控的窗口外观
//  2. 窗口拖拽：透过 TitleBar 的 startSystemMove() 实现系统级拖拽移动
//  3. 边缘缩放：在窗口四边和四角 6px 范围内实现 8 方向缩放调整
//     （左/右/上/下/左上/右上/左下/右下）
//  4. 统一框架：提供 QMenuBar、QStatusBar、contentLayout 的标准布局槽位，
//     子类只需往 contentLayout 添加业务内容即可
//  5. 右键菜单：集成 WindowRegistry 注册表，自动生成窗口列表和切换菜单
//  6. 自定义扩展：子类可重写 buildContextMenu() 方法添加专用菜单项
//
// ── 窗口布局结构 ─────────────────────────────────────────────────────────
//  ┌─────────────────────────────────────────┐
//  │ TitleBar (标题栏 ─ 图标+标题+最小化/最大化/关闭按钮)  │  ← titleBar_
//  ├─────────────────────────────────────────┤
//  │ QMenuBar (菜单栏 ─ 默认隐藏，showMenuBar(true) 显示)  │  ← menuBar_
//  ├─────────────────────────────────────────┤
//  │                                         │
//  │  contentArea (内容区 ─ 子类的业务 UI)     │  ← contentLayout_
//  │  由子类通过 contentLayout()->addWidget()  │     (QVBoxLayout)
//  │  添加自定义业务组件                        │
//  │                                         │
//  ├─────────────────────────────────────────┤
//  │ QStatusBar (状态栏 ─ 默认隐藏，showStatusBar(true) 显示)│  ← statusBar_
//  └─────────────────────────────────────────┘
//      ← 6px 边框区域（borderWidth_），响应鼠标拖拽缩放
//
// ── 边缘缩放机制 ─────────────────────────────────────────────────────────
//  使用 C++ 位掩码枚举 Edge 标识缩放方向：
//    {None=0, Left=1, Right=2, Top=4, Bottom=8, TopLeft=12, TopRight=6,
//     BottomLeft=9, BottomRight=10}
//  事件处理流程：
//    MouseMove（非缩放态）→ detectEdge() → updateCursor()（更新鼠标样式）
//    MousePress → detectEdge() ≠ None → handleResizeStart()（记录起始几何）
//    MouseMove（缩放态）→ handleResizeMove()（实时更新窗口几何）
//    MouseRelease → handleResizeEnd()（清理缩放状态）
//  最大化时禁用缩放（isMaximized() 返回 Edge::None）
//
// ── 窗口注册表集成 ───────────────────────────────────────────────────────
//  构造函数自动调用 WindowRegistry::instance().registerWindow() 注册窗口信息，
//  右键菜单通过 WindowRegistry::createContextMenu() 创建窗口切换菜单。
//  销毁时在 FramelessWindow::~FramelessWindow() 中自动注销（通过基类析构）。
// ============================================================================

#pragma once

#include <QWidget>
#include <QVBoxLayout>
#include <QMenuBar>
#include <QStatusBar>
#include <QPoint>
#include <QRect>
#include <QMenu>
#include <QAction>

class TitleBar;  // 自定义标题栏组件（前置声明）

// ═══════════════════════════════════════════════════════════════════════════
// 类名：FramelessWindow
// 职责：所有顶层窗口的无边框框架基类
// 继承：QWidget — 基础控件，使用 Qt::FramelessWindowHint + Qt::Window 作为窗口标志
//
// ── 使用方式 ─────────────────────────────────────────────────────────────
//   子类继承 FramelessWindow，在构造函数中传入唯一的 windowId：
//     class MyWindow : public FramelessWindow {
//         MyWindow() : FramelessWindow("my-window-id") { setupUi(); }
//         void setupUi() {
//             setWindowTitle("我的窗口");
//             // 往 contentLayout() 添加自定义控件
//             contentLayout()->addWidget(new MyWidget());
//         }
//     };
//  子类可重写 buildContextMenu(QMenu*) 添加自定义右键菜单项。
//
// ── 关键信号/槽 ──────────────────────────────────────────────────────────
//  信号：无（本类不定义信号，通过事件系统处理交互）
//  槽：  toggleMaximized() — 双击标题栏或点击最大化按钮时切换最大/还原
//        私有槽：updateMaximizeButton() — 窗口状态变化时更新按钮文本（□/❐）
// ═══════════════════════════════════════════════════════════════════════════
class FramelessWindow : public QWidget {
    Q_OBJECT

public:
    /// @brief 构造无边框窗口
    /// @param windowId  窗口唯一标识字符串，用于 WindowRegistry 注册
    /// @param parent    父窗口指针（通常为 nullptr）
    explicit FramelessWindow(const QString& windowId, QWidget* parent = nullptr);

    /// @brief 析构函数（默认实现，由编译期生成）
    /// @details 窗口销毁时 WindowRegistry 自动注销
    ~FramelessWindow() override = default;

    // ── 窗口属性设置 ────────────────────────────────────────────────────

    /// @brief 设置窗口标题（同步更新 TitleBar 和系统窗口标题）
    /// @param title  窗口标题文本
    void setWindowTitle(const QString& title);

    /// @brief 设置窗口图标（emoji 文本方式）
    /// @param emoji  emoji 字符（如 "🌊", "📈"）
    void setWindowIcon(const QString& emoji);

    /// @brief 设置窗口图标（QIcon 方式，兼容 Qt 标准接口）
    /// @param icon  QIcon 对象
    void setWindowIcon(const QIcon& icon);

    /// @brief 获取窗口唯一标识
    /// @return 构造时传入的 windowId 字符串
    QString windowId() const { return windowId_; }

    // ── 布局子组件访问 ─────────────────────────────────────────────────

    /// @brief 获取内容区布局管理器指针
    /// @return 内容区的 QVBoxLayout，子类向其中添加业务控件
    QVBoxLayout* contentLayout() const { return contentLayout_; }

    /// @brief 获取菜单栏指针
    /// @return 窗口的 QMenuBar（默认隐藏，需 showMenuBar(true) 显示）
    QMenuBar*    menuBar()   const { return menuBar_; }

    /// @brief 获取状态栏指针
    /// @return 窗口的 QStatusBar（默认隐藏，需 showStatusBar(true) 显示）
    QStatusBar*  statusBar() const { return statusBar_; }

    // ── 组件显隐控制 ───────────────────────────────────────────────────

    /// @brief 设置菜单栏可见性
    /// @param visible  true=显示 / false=隐藏
    void showMenuBar(bool visible);

    /// @brief 设置状态栏可见性
    /// @param visible  true=显示 / false=隐藏
    void showStatusBar(bool visible);

    /// @brief 设置边框缩放区域的宽度
    /// @param w  边框像素宽度（默认 6px）
    void setBorderWidth(int w) { borderWidth_ = w; }

    // ── 静态工具方法 ───────────────────────────────────────────────────

    /// @brief 在菜单底部追加子窗口名称项（供子控件在右键菜单中标识来源窗口）
    /// @param menu        待追加的菜单指针
    /// @param childWidget 子控件指针，取其顶层窗口的标题作为菜单项文本
    static void appendWindowName(QMenu* menu, QWidget* childWidget);

protected:
    /// @brief 窗口状态变化事件处理（重写 QWidget::changeEvent）
    /// @param event  事件对象
    /// @details 检测 WindowStateChange → 更新最大化按钮文本
    void changeEvent(QEvent* event) override;

    /// @brief 通用事件处理（重写 QWidget::event）
    /// @param e  事件对象
    /// @return true=事件已处理 / false=继续传播
    /// @details 拦截 MouseButtonPress/Move/Release 实现边缘缩放逻辑
    bool event(QEvent* e) override;

    /// @brief 构建右键菜单（虚函数，子类可重写添加自定义菜单项）
    /// @param menu  待填充的菜单指针
    /// @details 基类默认实现为空，子类调用 menu->addAction() 添加项
    virtual void buildContextMenu(QMenu* menu);

private:
    // ── UI 构建 ─────────────────────────────────────────────────────────
    void setupUi();              ///< 初始化窗口布局（标题栏 + 菜单栏 + 内容区 + 状态栏）
    void updateMaximizeButton(); ///< 更新最大化按钮文本（最大化后显示 ❐，正常显示 □）
    void toggleMaximized();      ///< 切换窗口最大化/还原状态
    void showContextMenu(const QPoint& pos); ///< 显示右键菜单（含窗口切换列表）

    // ── 边缘缩放 ────────────────────────────────────────────────────────
    // Edge 使用位掩码组合表示缩放方向
    enum Edge {
        None        = 0,
        Left        = 1,
        Right       = 2,
        Top         = 4,
        Bottom      = 8,
        TopLeft     = Top | Left,     // 12
        TopRight    = Top | Right,    // 6
        BottomLeft  = Bottom | Left,  // 9
        BottomRight = Bottom | Right  // 10
    };

    /// @brief 根据鼠标位置检测窗口边缘类型
    /// @param pos  鼠标在窗口内的局部坐标
    /// @return 对应的 Edge 枚举值
    /// @details 最大化时始终返回 None（禁用缩放）
    Edge detectEdge(const QPoint& pos) const;

    /// @brief 根据边缘类型更新鼠标光标样式
    /// @param edge  边缘类型
    void updateCursor(Edge edge);

    /// @brief 开始缩放操作（记录初始几何和边缘类型）
    /// @param edge        缩放边缘类型
    /// @param globalPos   鼠标全局坐标
    void handleResizeStart(Edge edge, const QPoint& globalPos);

    /// @brief 执行缩放操作（根据鼠标位移更新窗口几何）
    /// @param globalPos  鼠标当前全局坐标
    void handleResizeMove(const QPoint& globalPos);

    /// @brief 结束缩放操作（清理缩放状态）
    void handleResizeEnd();

    // ═══════════════════════════════════════════════════════════════════════
    // 成员变量
    // ═══════════════════════════════════════════════════════════════════════

    // ── 窗口框架组件 ────────────────────────────────────────────────────
    TitleBar*    titleBar_;     ///< 自定义标题栏（图标 + 标题 + 窗口控制按钮）
    QMenuBar*    menuBar_;      ///< 菜单栏（默认隐藏）
    QStatusBar*  statusBar_;    ///< 状态栏（默认隐藏）
    QWidget*     contentArea_;  ///< 内容区容器（子类往其 contentLayout_ 添加控件）
    QVBoxLayout* contentLayout_;///< 内容区的垂直布局
    QVBoxLayout* mainLayout_;   ///< 顶层垂直布局（titleBar_ + menuBar_ + contentArea_ + statusBar_）
    QString      windowId_;     ///< 窗口唯一标识（用于 WindowRegistry 注册）

    // ── 边缘缩放状态 ────────────────────────────────────────────────────
    int     borderWidth_  = 6;    ///< 边框缩放区域宽度（像素）
    Edge    resizeEdge_   = None; ///< 当前缩放边缘类型
    bool    resizing_     = false;///< 是否正在进行缩放操作
    QPoint  resizeLastPos_;       ///< 上次缩放操作的鼠标全局位置
    QRect   resizeStartGeo_;      ///< 缩放开始时的窗口几何
};
