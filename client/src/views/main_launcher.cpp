// ==== main_launcher.cpp ==== main_launcher.cpp ==== main_launcher.cpp ====
// client/src/views/main_launcher.cpp
// ============================================================================
// 实现文件：MainLauncher 类 — 乘风系统客户端主启动器
// ============================================================================
// 本文件实现 MainLauncher 的所有 UI 构建、模块分发、服务端生命周期管理逻辑。
// 与 main_launcher.h 配合使用，共同构成应用程序的顶层入口窗口。
// ============================================================================


#include "main_launcher.h"
#include "accordion_panel.h"
#include "server_control_widget.h"
#include "../network/server_connector.h"
#include <QMenuBar>
#include <QMenu>
#include <QStatusBar>
#include <QSplitter>
#include <QHBoxLayout>
#include <QMessageBox>

// ═══════════════════════════════════════════════════════════════════════════
// ── 构造 & 析构 ──────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造函数：初始化窗口 ID 为 "main-launcher"，指定数据目录，构建 UI
// 参数 dataDir: 合约数据库根目录（含 fu/、rb/ 等品种子目录）
// 参数 parent:   父窗口（通常为 nullptr，本窗口为顶层窗口）
MainLauncher::MainLauncher(const QString& dataDir, QWidget* parent)
    : FramelessWindow("main-launcher", parent), dataDir_(dataDir)
{
    setupUi(dataDir);  // 委托 UI 构建方法完成全部初始化
}

// ═══════════════════════════════════════════════════════════════════════════
// ── UI 构建 ──────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构建主窗口的完整 UI 布局
// 职责：创建菜单栏、状态栏、左右分栏（手风琴导航 + 欢迎页）、服务端连接器
// 布局结构：
//   ┌─ 菜单栏 ───────────────────────────────────────────┐
//   ├───────┬────────────────────────────────────────────┤
//   │ 手风琴 │  欢迎页 / 子模块内容区                       │
//   │ Panel  │                                           │
//   ├───────┤                                           │
//   │ 服务端 │                                           │
//   │ 控制栏 │                                           │
//   └───────┴────────────────────────────────────────────┘
//   └─ 状态栏 ───────────────────────────────────────────┘
void MainLauncher::setupUi(const QString& dataDir) {
    setWindowTitle("乘风系统 — ChengFeng Trading System");
    setWindowIcon("🌊");
    resize(1080, 680);        // 默认窗口尺寸
    setMinimumSize(800, 500); // 最小尺寸约束，防止布局压扁

    // ── 菜单栏 ──────────────────────────────────────────────────────────
    // 显示无边框窗口自带的 QMenuBar（默认隐藏）
    showMenuBar(true);

    // "文件"菜单 — 提供退出操作
    auto* fileMenu = menuBar()->addMenu("文件");
    fileMenu->addAction("退出", this, &QWidget::close);

    // "帮助"菜单 — 提供关于对话框
    auto* helpMenu = menuBar()->addMenu("帮助");
    helpMenu->addAction("关于", [this]() {
        QMessageBox::about(this, "关于乘风系统",
            "<h2>乘风系统 v1.0</h2>"
            "<p>乘风破浪，顺势而为 🌊</p>"
            "<p>基于 C++/Qt6 的期货数据管理与交易研究平台</p>");
    });

    // ── 状态栏 ──────────────────────────────────────────────────────────
    showStatusBar(true);
    statusBar()->showMessage("就绪");

    // ── 左侧手风琴导航面板 ─────────────────────────────────────────────
    // 创建手风琴面板并构建四大功能分组（数据管理/策略研究/回测管理/系统工具）
    accordion_ = new AccordionPanel(this);
    buildAccordion();

    // ── 服务端连接器（后台自动重连）────────────────────────────────────
    // ServerConnector 在后台维护与 chengfeng-server 的 TCP 长连接，
    // 支持断线自动重连，并通过信号通知主界面连接状态变化
    serverConn_ = new chengfeng::ServerConnector(this);

    // 连接信号：服务端连接建立/断开/日志消息
    connect(serverConn_, &chengfeng::ServerConnector::connected,
            this, &MainLauncher::onServerConnected);
    connect(serverConn_, &chengfeng::ServerConnector::disconnected,
            this, &MainLauncher::onServerDisconnected);
    connect(serverConn_, &chengfeng::ServerConnector::logReceived,
            this, &MainLauncher::onServerLog);

    // 服务端控制栏 — 位于左侧面板底部，提供启动/停止按钮和状态指示
    serverControl_ = new ServerControlWidget(this);

    // 连接信号：用户点击启动/停止按钮
    connect(serverControl_, &ServerControlWidget::startRequested,
            this, &MainLauncher::startServer);
    connect(serverControl_, &ServerControlWidget::stopRequested,
            this, &MainLauncher::stopServer);

    // 左侧面板组合：手风琴导航（占据弹性空间）+ 服务端控制栏（固定高度底部）
    auto* leftPanel = new QWidget(this);
    auto* leftLayout = new QVBoxLayout(leftPanel);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftLayout->addWidget(accordion_, 1);    // 拉伸因子=1，占据所有剩余空间
    leftLayout->addWidget(serverControl_);   // 固定高度，贴底

    // ── 右侧欢迎页 ─────────────────────────────────────────────────────
    // 初始状态下右侧显示系统欢迎页（系统名称、统计卡片、操作提示）
    buildWelcomePage(dataDir);

    // ── 布局：QSplitter 左右分栏 ───────────────────────────────────────
    // splitter 允许用户拖拽调整左右面板宽度比例
    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->addWidget(leftPanel);
    splitter->addWidget(welcomePage_);
    splitter->setSizes({240, 840});  // 初始比例：左侧 240px，右侧 840px
    splitter->setStretchFactor(0, 0); // 左侧不拉伸（固定比例）
    splitter->setStretchFactor(1, 1); // 右侧拉伸

    // 将 splitter 添加到 FramelessWindow 的内容布局中
    contentLayout()->addWidget(splitter);

    // ── 手风琴面板信号连接：导航项点击 → 模块分发 ────────────────────
    connect(accordion_, &AccordionPanel::moduleClicked,
            this, &MainLauncher::onModuleClicked);
}


// ═══════════════════════════════════════════════════════════════════════════
// ── 右键菜单 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 重写基类右键菜单构建方法，追加主窗口专用的菜单项
// FramelessWindow 的 showContextMenu() 会先创建基础菜单（通过 WindowRegistry），
// 然后调用本方法让子类追加自定义菜单项。
void MainLauncher::buildContextMenu(QMenu* menu) {
    menu->addSeparator();  // 分隔线，与基类生成的菜单项分开
    menu->addAction("ℹ️ 关于乘风系统", [this]() {
        QMessageBox::about(this, "关于乘风系统",
            "<h2>乘风系统 v1.0</h2>"
            "<p>乘风破浪，顺势而为 🌊</p>"
            "<p>C++/Qt6 期货数据管理与交易研究平台</p>");
    });
    menu->addAction("❌ 退出", this, &QWidget::close);
}
