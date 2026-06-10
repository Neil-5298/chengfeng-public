// ==== title_bar.h ==== title_bar.h ==== title_bar.h ==== title_bar.h ====
// client/src/views/title_bar.h
// ============================================================================
// 模块名称：TitleBar — 自定义标题栏（替代系统默认标题栏）
// ============================================================================
// 所属层次：View 层（表现层）— 窗口框架子组件
// 继承关系：TitleBar → QWidget
// 体系位置：FramelessWindow 的直属子组件，占据窗口顶部 36px 高度
//
// ── 核心职责 ──────────────────────────────────────────────────────────────
//  1. 标题显示：左侧显示窗口图标（emoji）和标题文本
//  2. 窗口控制：右侧提供三个标准窗口操作按钮（最小化 / 最大化 / 关闭）
//  3. 窗口拖拽：图标和标题设置 WA_TransparentForMouseEvents 让鼠标穿透，
//     空白区域通过 startSystemMove() 调用系统级窗口拖拽，
//     既实现了拖拽移动功能，又不影响按钮的正常点击
//  4. 双击操作：双击标题栏触发最大化/还原切换
//
// ── 布局结构 ─────────────────────────────────────────────────────────────
//
//  ┌────────────────────────────────────────────────────────────┐
//  │ 🌊  乘风系统                                   ─  □  ✕  │
//  │  ↑       ↑                                       ↑  ↑  ↑ │
//  │ 图标  标题文本                              最小化 最大化 关闭│
//  │ (穿透) (穿透)                                 (按钮)       │
//  │                                                        │
//  │ ← 空白区域：支持鼠标拖拽移动窗口 (startSystemMove)  →  │
//  └────────────────────────────────────────────────────────────┘
//
// ── 鼠标穿透机制 ─────────────────────────────────────────────────────────
//  图标 (iconLabel_) 和标题 (titleLabel_) 设置了 Qt::WA_TransparentForMouseEvents，
//  鼠标事件会穿透这两个标签，落到 TitleBar 自身的 mousePressEvent。
//  TitleBar::mousePressEvent 调用 startSystemMove() 实现系统级窗口拖拽。
//  按钮（btnMinimize_ / btnMaximize_ / btnClose_）未设置穿透属性，
//  因此能正常接收点击事件，互不干扰。
//
// ── QSS 样式 ─────────────────────────────────────────────────────────────
//  标题栏外观由 resources/style.qss 通过 ObjectName 选择器统一管理：
//    #titleBar          — 标题栏背景色、边框样式
//    #titleBarIcon      — 图标标签样式（字体大小等）
//    #titleBarTitle     — 标题文本样式（颜色、字体等）
//    #btnMinimize       — 最小化按钮样式
//    #btnMaximize       — 最大化按钮样式
//    #btnClose          — 关闭按钮样式（hover 时变红色）
// ============================================================================

#pragma once

#include <QWidget>
#include <QPushButton>
#include <QLabel>
#include <QHBoxLayout>
#include <QMouseEvent>

// ═══════════════════════════════════════════════════════════════════════════
// 类名：TitleBar
// 职责：自定义无边框窗口的标题栏组件
// 继承：QWidget — 基础控件，固定高度 36px
//
// ── 使用方式 ─────────────────────────────────────────────────────────────
//  TitleBar 通常由 FramelessWindow 自动创建和管理，无需直接使用：
//    FramelessWindow::setupUi() → new TitleBar(this)
//  如果需要手动使用：
//    auto* titleBar = new TitleBar(window);
//    titleBar->setTitle("我的应用");
//    titleBar->setIcon("🌊");
//    connect(titleBar, &TitleBar::minimizeClicked, ...);
//
// ── 信号接口 ─────────────────────────────────────────────────────────────
//  三个信号分别对应右上角三个控制按钮的点击事件，
//  由 FramelessWindow 连接信号到对应的窗口操作槽。
// ═══════════════════════════════════════════════════════════════════════════
class TitleBar : public QWidget {
    Q_OBJECT

public:
    /// @brief 构造自定义标题栏
    /// @param parent  父控件指针（通常为 FramelessWindow）
    /// @details 创建图标标签、标题标签、三个控制按钮，
    ///          设置鼠标穿透属性、连接按钮信号
    explicit TitleBar(QWidget* parent = nullptr);

    /// @brief 设置标题栏显示的窗口标题文本
    /// @param title  标题字符串（如 "乘风系统"）
    void setTitle(const QString& title);

    /// @brief 设置标题栏显示的窗口图标（emoji 文本）
    /// @param icon  emoji 字符串（如 "🌊", "📈", "📊"）
    void setIcon(const QString& icon);

signals:
    /// @brief 最小化按钮被点击
    void minimizeClicked();

    /// @brief 最大化/还原按钮被点击
    void maximizeClicked();

    /// @brief 关闭按钮被点击
    void closeClicked();

protected:
    /// @brief 鼠标按下事件处理（重写 QWidget::mousePressEvent）
    /// @param event  鼠标事件对象
    /// @details 左键按下时调用 windowHandle()->startSystemMove()，
    ///          触发系统级窗口拖拽。图标和标题标签设置了穿透属性，
    ///          因此它们上的鼠标事件会穿透到此方法
    void mousePressEvent(QMouseEvent* event) override;

    /// @brief 鼠标双击事件处理（重写 QWidget::mouseDoubleClickEvent）
    /// @param event  鼠标事件对象
    /// @details 左键双击标题栏空白区域时发射 maximizeClicked() 信号，
    ///          实现双击切换最大化/还原
    void mouseDoubleClickEvent(QMouseEvent* event) override;

private:
    /// @brief 构建标题栏 UI 布局
    /// @details 创建水平布局：图标 + 标题 + stretch + 最小化 + 最大化 + 关闭
    void setupUi();

    // ═══════════════════════════════════════════════════════════════════════
    // 成员变量
    // ═══════════════════════════════════════════════════════════════════════
    QLabel*      iconLabel_;     ///< 窗口图标标签（emoji 文本，鼠标穿透）
    QLabel*      titleLabel_;    ///< 窗口标题标签（鼠标穿透）
    QPushButton* btnMinimize_;   ///< 最小化按钮（ObjectName: "btnMinimize"）
    QPushButton* btnMaximize_;   ///< 最大化/还原按钮（ObjectName: "btnMaximize"）
    QPushButton* btnClose_;      ///< 关闭按钮（ObjectName: "btnClose"）
};
