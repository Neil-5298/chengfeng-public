// ==== main_launcher.h ==== main_launcher.h ==== main_launcher.h ==== main_launcher.h ====
// client/src/views/main_launcher.h
// ============================================================================
// 模块名称：MainLauncher — 乘风系统客户端主启动器窗口
// ============================================================================
// 所属层次：View 层（表现层）— 应用程序顶层窗口
// 继承关系：MainLauncher → FramelessWindow → QWidget
// 体系位置：乘风系统 Qt6 客户端架构中的"主界面入口"，承载全部一级功能导航
//
// ── 核心职责 ──────────────────────────────────────────────────────────────
//  1. 手风琴导航：通过 AccordionPanel 组件提供分组折叠式功能入口，
//     按"数据管理 / 策略研究 / 回测系统管理 / 系统工具"四大分组组织模块
//  2. 模块分发：根据用户点击导航项动态创建或激活对应功能窗口/对话框
//  3. 服务端生命周期管理：通过 UI 按钮控制已编译的 chengfeng-server 进程启停，
//     支持 QProcess::startDetached 启动 + TCP 优雅关闭/信号强制终止
//  4. 连接状态监控：通过 chengfeng::ServerConnector 自动重连机制，
//     在状态栏实时显示服务端连接状态（🟢已连接 / 🔴断开）
//
// ── UI 布局结构 ──────────────────────────────────────────────────────────
//  ┌─────────────────────────────────────────────────────────────┐
//  │ [菜单栏]  文件(退出) | 帮助(关于)                           │
//  ├──────────────┬──────────────────────────────────────────────┤
//  │  Accordion   │  欢迎页 / 模块对话框区域                      │
//  │  Panel       │  ┌───────────────────────────────────────┐   │
//  │  (手风琴)    │  │  🌊 乘风系统                           │   │
//  │              │  │  ChengFeng Trading System              │   │
//  │  数据管理    │  │  乘风破浪，顺势而为                     │   │
//  │   ├合约信息  │  │                                       │   │
//  │   ├K线图表  │  │  ┌ 统计卡片 ───────────────┐           │   │
//  │   ├...       │  │  │ 品种: N  | 合约: M      │           │   │
//  │  策略研究    │  │  │ 数据引擎: 天勤 TQSDK     │           │   │
//  │  回测管理    │  │  │ 存储引擎: SQLite3        │           │   │
//  │  系统工具    │  │  └─────────────────────────┘           │   │
//  ├──────────────┤  │                                       │   │
//  │[服务端控制栏]│  │  👈 从左侧导航选择模块开始              │   │
//  └──────────────┴──────────────────────────────────────────┘   │
//  │ [状态栏]  就绪 🟢 服务端已连接                              │
//  └─────────────────────────────────────────────────────────────┘
//
// ── 设计模式 ────────────────────────────────────────────────────────────
//  采用"导航-内容"双面板布局（QSplitter 左右分栏），左侧为固定宽度手风琴
//  导航面板，右侧为角色可变的"内容区"，初始显示欢迎页，点击导航项时切换为
//  对应的子窗口/对话框，实现模块间松耦合分发。
// ============================================================================

#pragma once

// Qt 核心头文件
#include "frameless_window.h"       // 无边框窗口基类（提供标题栏/缩放/右键菜单能力）
#include <QSplitter>                // 水平分割器，实现左右分栏布局
#include <QProcess>                 // 外部进程管理，用于启动/终止服务端程序

// 前置声明（避免头文件循环依赖，加快编译速度）
namespace chengfeng { class ServerConnector; }   // 服务端 TCP 连接器（自动重连）
class AccordionPanel;                             // 手风琴式导航面板（分组折叠）
class MainWindow;                                 // 数据面板窗口（合约浏览+图表）
class ServerControlWidget;                        // 服务端控制栏（启停按钮+状态指示）

// ═══════════════════════════════════════════════════════════════════════════
// 类名：MainLauncher
// 职责：乘风系统的顶层主窗口，提供一站式功能入口和服务端生命周期管理
// 继承：FramelessWindow（无边框窗口基类），获得自定义标题栏和窗口缩放能力
//
// ── 关键信号/槽 ──────────────────────────────────────────────────────────
//  槽函数（由 UI 或 ServerConnector 信号触发）：
//   • onModuleClicked(moduleId) — 手风琴导航项点击，模块分发入口
//   • onServerConnected()        — 服务端 TCP 连接建立
//   • onServerDisconnected()     — 服务端 TCP 连接断开
//   • onServerLog(level, msg)    — 服务端运行时日志转发（显示在状态栏）
//   • startServer() / stopServer() — 服务端进程启停
//
// ── 成员变量分组 ─────────────────────────────────────────────────────────
//  【数据层】dataDir_ — 合约数据库目录路径
//  【网络层】serverConn_ — 服务端 TCP 连接器，自动重连
//  【UI 层】 accordion_ — 手风琴导航面板
//            serverControl_ — 服务端控制栏（启动/停止按钮）
//            welcomePage_ — 初始欢迎页
//            dataPanelWindow_ — 数据面板窗口（单例）
//  【状态层】serverPid_ — 服务端进程 PID，用于信号式终止
//            serverShuttingDown_ — 是否正在关闭服务端（防止断开时误报）
// ═══════════════════════════════════════════════════════════════════════════
class MainLauncher : public FramelessWindow {
    Q_OBJECT

public:
    /// @brief 构造主启动器窗口
    /// @param dataDir  合约数据库文件所在的根目录（如 /path/to/data，含 fu/ 等子目录）
    /// @param parent   父窗口指针（通常为 nullptr，作为顶层窗口使用）
    explicit MainLauncher(const QString& dataDir, QWidget* parent = nullptr);

private slots:
    /// @brief 手风琴导航模块点击响应 — 模块分发的核心入口
    /// @param moduleId  模块唯一标识字符串（如 "contract-viewer", "sync-log" 等）
    /// @details 根据 moduleId 创建或激活对应的子窗口/对话框，实现模块间松耦合分发
    void onModuleClicked(const QString& moduleId);

    /// @brief 服务端 TCP 连接建立时的响应
    /// @details 更新状态栏提示和 ServerControlWidget 的状态为"在线"
    void onServerConnected();

    /// @brief 服务端 TCP 连接断开时的响应
    /// @details 除非正在主动关闭服务端（serverShuttingDown_），否则显示断开提示；
    ///          同时检测 PID 是否仍存活，更新进程状态
    void onServerDisconnected();

    /// @brief 接收服务端运行时日志消息
    /// @param level  日志级别（如 "info", "warn", "error"）
    /// @param msg    日志内容文本
    /// @details 将日志消息显示在状态栏，持续 5 秒后自动消失
    void onServerLog(const QString& level, const QString& msg);

    /// @brief 启动服务端进程（UI 按钮触发）
    /// @details 通过 QProcess::startDetached 以独立进程方式启动 chengfeng-server，
    ///          记录 PID 用于后续终止；启动后依赖 ServerConnector 自动重连检测上线
    void startServer();

    /// @brief 停止服务端进程（UI 按钮触发）
    /// @details 先尝试通过 TCP 发送优雅关闭指令（server_shutdown），
    ///          超时 3 秒后降级为 SIGTERM，再 2 秒后降级为 SIGKILL
    void stopServer();

private:
    // ── UI 构建 ─────────────────────────────────────────────────────────

    /// @brief 构建整个主窗口的 UI 布局
    /// @param dataDir  合约数据库目录，传递给欢迎页统计和子模块
    /// @details 创建菜单栏、状态栏、左右分栏布局（手风琴+欢迎页）、
    ///          ServerConnector 初始化及信号连接
    void setupUi(const QString& dataDir);

    /// @brief 重写基类右键菜单构建方法
    /// @param menu  待填充的右键菜单指针
    /// @details 追加"关于"和"退出"菜单项到 FramelessWindow 提供的默认菜单
    void buildContextMenu(QMenu* menu) override;

    /// @brief 构建手风琴导航面板的四个分组及其子项
    /// @details 分组结构：
    ///   📊 数据管理 → 合约信息/K线图表/蜡烛图型态/质量检查/行情数据
    ///   📊 策略研究 → K线图表/MACD管理
    ///   🎯 回测系统管理 → 回测服务/策略编辑/策略启动/策略库/形态回测/回测分析
    ///   ⚙️ 系统工具 → 同步日志/重新构建
    void buildAccordion();

    /// @brief 构建初始欢迎页面（包含系统名称、统计卡片、操作提示）
    /// @param dataDir  合约数据库目录，用于扫描品种和合约数量统计
    void buildWelcomePage(const QString& dataDir);

    // ── 模块窗口创建/显示 ────────────────────────────────────────────

    /// @brief 显示数据面板窗口（合约浏览 + K线图表 + 信息面板的三栏式界面）
    /// @details 采用单例模式：首次调用创建 MainWindow 实例并缓存，
    ///          后续调用仅 raise + activateWindow 激活已有窗口
    void showDataPanel();

    /// @brief 显示均线回测流程
    /// @param strategy  策略名称（如 "ma_cross" 双均线交叉策略）
    /// @details 完整流程：
    ///   1) 定位 backtest-server 可执行文件
    ///   2) 查找默认合约（FU 最近月份）
    ///   3) 弹窗输入参数（快线/慢线周期、初始资金）
    ///   4) 探测 TCP 连接（127.0.0.1:9528），未启动则自动拉起回测引擎
    ///   5) 发送 JSON 回测请求，接收结果并弹窗显示回测报告
    void showBacktest(const QString& strategy);

    /// @brief 显示数据质量检查对话框
    /// @details 创建 QualityCheckDialog，传入 dataDir_ 和 serverConn_，
    ///          检查完成后在状态栏提示结果
    void showQualityCheck();

    /// @brief 显示行情数据管理对话框
    /// @details 创建 MarketDataDialog，传入 serverConn_ 和 dataDir_，
    ///          打开后自动开始扫描可用行情数据
    void showMarketData();

    /// @brief 显示服务端运行状态弹窗
    /// @details 根据 serverConn_ 的连接状态，展示服务端版本、地址、连接状态信息
    void showServerStatus();

    /// @brief 查找已编译的服务端可执行文件路径
    /// @return 找到的绝对路径，若不存在则返回编译期默认路径
    /// @details 按优先级依次尝试：应用目录相对路径 → 编译期已知绝对路径
    QString findServerPath() const;

    // ═══════════════════════════════════════════════════════════════════════
    // 成员变量
    // ═══════════════════════════════════════════════════════════════════════

    // ── 数据层 ─────────────────────────────────────────────────────────
    QString dataDir_; ///< 合约数据库文件的根目录路径

    // ── 网络层 ─────────────────────────────────────────────────────────
    chengfeng::ServerConnector* serverConn_; ///< 服务端 TCP 连接器，负责自动重连和消息收发

    // ── UI 组件 ────────────────────────────────────────────────────────
    AccordionPanel*      accordion_;       ///< 手风琴式导航面板（左侧主导航）
    ServerControlWidget* serverControl_;   ///< 服务端控制栏（启动/停止按钮 + 状态指示）
    QWidget*             welcomePage_;     ///< 初始欢迎页（右侧默认显示内容）
    MainWindow*          dataPanelWindow_; ///< 数据面板窗口实例（单例，延迟创建）

    // ── 进程管理状态 ───────────────────────────────────────────────────
    qint64 serverPid_ = 0;          ///< 服务端进程 PID（用于信号式终止）
    bool   serverShuttingDown_ = false; ///< 是否正在主动关闭服务端（避免断开时误报）
};
