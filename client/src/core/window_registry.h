// ==== window_registry.h - 窗口注册表（头文件） ===============================================
//
// 模块职责:
//   为应用程序中所有可独立操作的窗口提供集中式命名注册机制。
//   支持通过唯一名称查询窗口信息、列出所有已注册窗口，
//   并自动生成标准化的右键上下文菜单。
//
// 设计原则:
//   1. 单例模式 — 全局唯一实例，确保窗口名称的唯一性和一致性
//   2. SQLite 持久化 — 注册信息存入 SQLite，跨会话保持
//   3. 自动注册 — 窗口构造时自动调用 registerWindow()，无需手动登记
//   4. 唯一名称 — 每个窗口拥有一个唯一标识符，支持通过名称定位代码
//   5. 上下文菜单生成 — 统一的右键菜单样式，第一项展示窗口名称并支持复制
//
// 命名约定:
//   uniqueName: 如 "contract_list", "trade_panel", "macd_view"
//   样式: 小写下划线，语义化，唯一性由 registerWindow 保证
//
// 使用方式:
//   // 窗口构造时注册
//   auto& reg = WindowRegistry::instance();
//   reg.registerWindow("contract_list", "合约列表", "ContractListView", "管理合约品种");
//
//   // 创建右键菜单
//   auto* menu = reg.createContextMenu("contract_list", this);
//
//   // 查询
//   auto info = reg.lookup("contract_list");
//   qDebug() << info.displayName;
//
// 架构位置:
//   client/src/core/ — 核心服务层，被所有可注册窗口使用
//
// ========================================================================================

#pragma once

#include <QString>
#include <QMap>
#include <QMenu>
#include <sqlite3.h>

class QWidget;

/// WindowRegistry — 窗口注册表（单例）
///
/// 管理应用程序所有窗口的注册信息和唯一命名。
/// 每个可独立操作的窗口（如合约列表、交易面板、MACD视图等）
/// 在构造时通过 registerWindow() 登记其元信息。
///
/// 数据库路径:
///   优先使用应用程序目录的上级目录（../window_registry.db），
///   该目录不可用时回退到当前工作目录。
class WindowRegistry {
public:
    // ── 单例接口 ──────────────────────────────────────────────

    /// 获取全局唯一实例
    static WindowRegistry& instance();

    // ── 窗口注册 ──────────────────────────────────────────────

    /// 注册窗口元信息至 SQLite 数据库
    ///
    /// 若 uniqueName 已存在则直接返回（幂等操作），
    /// 否则使用 INSERT OR IGNORE 写入新记录。
    ///
    /// @param uniqueName  唯一标识符（如 "contract_list"）
    /// @param displayName 显示名称（如 "合约列表"）
    /// @param className   窗口类名（用于调试定位，如 "ContractListView"）
    /// @param description 功能描述（可选，用于文档和调试）
    /// @return 注册成功后的唯一名称（与 uniqueName 相同）
    QString registerWindow(const QString& uniqueName, const QString& displayName,
                           const QString& className, const QString& description = "");

    // ── 信息查询 ──────────────────────────────────────────────

    /// 已注册窗口的元信息结构体
    struct WindowInfo {
        QString uniqueName;   ///< 唯一标识符
        QString displayName;  ///< 显示名称
        QString className;    ///< 窗口类名
        QString created;      ///< 注册时间（ISO 格式）
        QString description;  ///< 功能描述
    };

    /// 根据唯一名称查询窗口信息
    /// @param uniqueName 窗口唯一标识符
    /// @return WindowInfo 结构体，未找到时各字段为空
    WindowInfo lookup(const QString& uniqueName) const;

    /// 列出所有已注册的窗口（按注册顺序排列）
    /// @return 窗口信息向量
    QVector<WindowInfo> listAll() const;

    // ── UI 辅助 ───────────────────────────────────────────────

    /// 创建标准化的右键上下文菜单
    ///
    /// 菜单样式:
    ///   📌 窗口名称  📋     ← 加粗，点击复制唯一名称到剪贴板
    ///   ────────────────    ← 分隔线
    ///
    /// 使用深色主题 CSS：背景 #1e1e32，边框 #3a3a50，
    /// 选中项高亮 #2a2a44，文字 #d0d0e0
    ///
    /// @param uniqueName 窗口唯一标识符
    /// @param parent     父组件（用于菜单生命周期管理）
    /// @return QMenu 指针（调用方负责添加到合适位置）
    QMenu* createContextMenu(const QString& uniqueName, QWidget* parent = nullptr);

private:
    // ── 单例构造控制 ──────────────────────────────────────────

    /// 私有构造函数 — 初始化数据库连接
    WindowRegistry();

    /// 私有析构函数 — 关闭数据库
    ~WindowRegistry();

    // 禁止拷贝
    WindowRegistry(const WindowRegistry&) = delete;
    WindowRegistry& operator=(const WindowRegistry&) = delete;

    /// 创建 windows 表（如不存在）
    void initDb();

    // ── 成员变量 ──────────────────────────────────────────────

    sqlite3* db_ = nullptr;   ///< SQLite 数据库句柄
    QString  dbPath_;          ///< 数据库文件路径
};
