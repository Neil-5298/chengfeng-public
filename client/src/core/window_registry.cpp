// ==== window_registry.cpp - 窗口注册表（实现） ===============================================
//
// 实现 WindowRegistry 单例的数据库管理与窗口元信息 CRUD 操作。
//
// 数据库设计:
//   表名: windows
//   字段: id, unique_name(UNIQUE), display_name, class_name, created_at, description
//   主键: id (AUTOINCREMENT)
//   唯一约束: unique_name — 保证窗口标识符全局唯一
//
// 路径策略:
//   首选: {appDir}/../window_registry.db (即 data-panel 目录)
//   回退: {cwd}/window_registry.db
//
//   优先级设计原因:
//   - Qt 开发时 build 目录通常在 out/ 下，appDir 为 out/
//   - ../ 指向项目根目录，数据库放在根目录便于版本控制和备份
//   - 回退到 cwd 防止 ../ 不可写时崩溃
//
// 右键菜单设计:
//   第一行为窗口名称（加粗），点击复制唯一名称到剪贴板。
//   采用深色主题 CSS 内联样式，与应用程序整体风格协调。
//
// ========================================================================================

#include "window_registry.h"
#include <QCoreApplication>
#include <QApplication>
#include <QClipboard>
#include <QDir>
#include <QAction>
#include <QDateTime>
#include "spdlog/spdlog.h"

// ── 单例实现 ────────────────────────────────────────────────────────

// C++11 保证静态局部变量的线程安全初始化（Magic Statics）
// 首次调用时构造，程序结束时析构
WindowRegistry& WindowRegistry::instance() {
    static WindowRegistry inst;
    return inst;
}

// ── 构造与析构 ──────────────────────────────────────────────────────

// 构造 — 确定数据库路径并初始化
//
// 路径优先级:
//   1. {applicationDirPath}/../window_registry.db  (项目根目录)
//   2. {currentPath}/window_registry.db            (当前工作目录)
WindowRegistry::WindowRegistry() {
    QString appDir = QCoreApplication::applicationDirPath();
    dbPath_ = appDir + "/../window_registry.db";
    // 如果 ../ 目录不可用（如打包后），回退到当前目录
    if (!QDir(appDir + "/..").exists()) {
        dbPath_ = QDir::currentPath() + "/window_registry.db";
    }
    initDb();
}

WindowRegistry::~WindowRegistry() {
    if (db_) sqlite3_close(db_);
}

// ── 数据库初始化 ────────────────────────────────────────────────────

// 打开/创建 SQLite 数据库并建表
//
// 使用 SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE:
//   - 首次运行时自动创建数据库文件和 windows 表
//   - CREATE TABLE IF NOT EXISTS 保证后续运行幂等
//
// 失败处理: 记录警告日志，置 db_ = nullptr
// 后续所有查询操作会因 db_ == nullptr 而安全返回空结果
void WindowRegistry::initDb() {
    int rc = sqlite3_open_v2(dbPath_.toUtf8().constData(), &db_,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK) {
        spdlog::warn("WindowRegistry: 无法打开数据库 {}", dbPath_.toStdString());
        sqlite3_close(db_);  // 打开失败时句柄仍被分配，必须关闭以免泄漏
        db_ = nullptr;
        return;
    }

    // 建表 — UNIQUE(unique_name) 保证窗口不重复注册
    // created_at 使用 SQLite datetime('now','localtime') 自动填充
    const char* sql = R"(
        CREATE TABLE IF NOT EXISTS windows (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            unique_name TEXT UNIQUE NOT NULL,
            display_name TEXT NOT NULL,
            class_name TEXT,
            created_at TEXT DEFAULT (datetime('now','localtime')),
            description TEXT
        );
    )";
    char* err = nullptr;
    rc = sqlite3_exec(db_, sql, nullptr, nullptr, &err);
    if (rc != SQLITE_OK) {
        spdlog::warn("WindowRegistry: 建表失败 {}", (err ? err : ""));
        sqlite3_free(err);
    }
}

// ── 窗口注册 ────────────────────────────────────────────────────────

// 注册窗口元信息到数据库
//
// 幂等性: 先 SELECT 检查 unique_name 是否已存在 →
//         若存在直接返回（不重复写入）→ 否则 INSERT OR IGNORE
//
// 返回值: 与传入 uniqueName 相同（便于链式调用或赋值）
QString WindowRegistry::registerWindow(const QString& uniqueName, const QString& displayName,
                                        const QString& className, const QString& description) {
    if (!db_) return uniqueName;

    // 检查是否已注册 — 避免重复 INSERT 和违反 UNIQUE 约束
    sqlite3_stmt* stmt = nullptr;
    const char* checkSql = "SELECT unique_name FROM windows WHERE unique_name = ?";
    if (sqlite3_prepare_v2(db_, checkSql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uniqueName.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            sqlite3_finalize(stmt);
            return uniqueName; // 已注册 — 幂等返回
        }
        sqlite3_finalize(stmt);
    }

    // INSERT OR IGNORE: 再次保证不会因竞态条件而失败
    const char* insertSql = "INSERT OR IGNORE INTO windows (unique_name, display_name, class_name, description) VALUES (?,?,?,?)";
    if (sqlite3_prepare_v2(db_, insertSql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uniqueName.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 2, displayName.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 3, className.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(stmt, 4, description.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        sqlite3_step(stmt);
        sqlite3_finalize(stmt);
    }

    return uniqueName;
}

// ── 窗口信息查询 ────────────────────────────────────────────────────

// 根据唯一名称查询单个窗口信息
// 未找到时返回各字段为空的 WindowInfo
WindowRegistry::WindowInfo WindowRegistry::lookup(const QString& uniqueName) const {
    WindowInfo info;
    if (!db_) return info;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT unique_name, display_name, class_name, created_at, description FROM windows WHERE unique_name = ?";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        sqlite3_bind_text(stmt, 1, uniqueName.toUtf8().constData(), -1, SQLITE_TRANSIENT);
        if (sqlite3_step(stmt) == SQLITE_ROW) {
            info.uniqueName  = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            info.displayName = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            info.className   = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));
            info.created     = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3)));
            info.description = sqlite3_column_text(stmt, 4)
                ? QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4))) : "";
        }
        sqlite3_finalize(stmt);
    }
    return info;
}

// 列出所有已注册窗口（按 id 升序 = 注册顺序）
QVector<WindowRegistry::WindowInfo> WindowRegistry::listAll() const {
    QVector<WindowInfo> result;
    if (!db_) return result;

    sqlite3_stmt* stmt = nullptr;
    const char* sql = "SELECT unique_name, display_name, class_name, created_at, description FROM windows ORDER BY id";
    if (sqlite3_prepare_v2(db_, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            WindowInfo info;
            info.uniqueName  = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            info.displayName = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            info.className   = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 2)));
            info.created     = QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 3)));
            info.description = sqlite3_column_text(stmt, 4)
                ? QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(stmt, 4))) : "";
            result.append(info);
        }
        sqlite3_finalize(stmt);
    }
    return result;
}

// ── 右键菜单生成 ────────────────────────────────────────────────────

// 创建标准化的深色主题右键菜单
//
// 菜单项:
//   1. "📌 {窗口名称}  📋" — 加粗显示，点击复制 uniqueName 到系统剪贴板
//   2. 分隔线 — 视觉分隔
//
// 菜单样式:
//   背景 #1e1e32（深蓝灰），边框 #3a3a50（中灰蓝），
//   文字 #d0d0e0（浅灰白），选中高亮 #2a2a44（稍亮蓝灰）
//
// 使用方可在菜单添加更多操作项（如"关闭窗口"、"置顶"等）
// 后再调用 addSeparator() / addAction()
QMenu* WindowRegistry::createContextMenu(const QString& uniqueName, QWidget* parent) {
    auto* menu = new QMenu(parent);
    menu->setStyleSheet(R"(
        QMenu {
            background: #1e1e32;
            border: 1px solid #3a3a50;
            padding: 4px;
        }
        QMenu::item {
            padding: 6px 20px;
            border-radius: 3px;
            color: #d0d0e0;
        }
        QMenu::item:selected {
            background: #2a2a44;
        }
        QMenu::separator {
            height: 1px;
            background: #3a3a50;
            margin: 4px 8px;
        }
    )");

    // 第一项：窗口名称（点击复制到剪贴板）
    auto info = lookup(uniqueName);
    QString title = info.displayName.isEmpty() ? uniqueName : info.displayName;
    auto* titleAction = menu->addAction(QString("📌 %1  📋").arg(title));
    titleAction->setToolTip("点击复制窗口名称");
    QFont f = titleAction->font();
    f.setBold(true);
    titleAction->setFont(f);

    // 连接点击事件 → 将唯一名称复制到系统剪贴板
    QObject::connect(titleAction, &QAction::triggered, [uniqueName, title]() {
        QApplication::clipboard()->setText(uniqueName);
    });

    menu->addSeparator();
    return menu;
}
