// ═══════════════════════════════════════════════════════════════
// client/src/views/sync_log_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// 同步日志查看器实现 — 从 window_registry.db 读取 sync_log 表
//
// 架构:
//   SyncLogDialog (FramelessWindow)
//   └── SQLite (window_registry.db)
//       └── sync_log 表 (id, sync_time, action, variety, contract,
//                         detail, rows_added, status)

#include "sync_log_dialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QPushButton>
#include <QStatusBar>
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <sqlite3.h>

// 构造: 设置无边框窗口, 搭 UI, 初始加载数据
SyncLogDialog::SyncLogDialog(QWidget* parent)
    : FramelessWindow("sync-log", parent)
{
    setupUi();
    refresh();
}

void SyncLogDialog::setupUi() {
    setWindowTitle("同步日志");
    setWindowIcon("🔄");
    resize(900, 500);
    setMinimumSize(600, 350);

    showStatusBar(true);

    // ── 工具栏 ──
    auto* toolbar = new QWidget(this);
    auto* tbLayout = new QHBoxLayout(toolbar);
    tbLayout->setContentsMargins(8, 6, 8, 6);

    auto* refreshBtn = new QPushButton("🔄 刷新", toolbar);
    tbLayout->addWidget(refreshBtn);

    statusLabel_ = new QLabel("", toolbar);
    tbLayout->addWidget(statusLabel_);

    tbLayout->addStretch();

    // ── 表格 ──
    table_ = new QTableWidget(this);
    table_->setObjectName("syncLogTable");
    table_->setColumnCount(7);
    table_->setHorizontalHeaderLabels({
        "时间", "操作", "品种", "合约", "详情", "新增行数", "状态"
    });
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->setColumnWidth(0, 160);  // 时间
    table_->setColumnWidth(1, 110);  // 操作
    table_->setColumnWidth(2, 55);   // 品种
    table_->setColumnWidth(3, 80);   // 合约
    table_->setColumnWidth(4, 220);  // 详情
    table_->setColumnWidth(5, 70);   // 新增行数

    // ── 布局 ──
    contentLayout()->addWidget(toolbar);
    contentLayout()->addWidget(table_, 1);

    connect(refreshBtn, &QPushButton::clicked, this, &SyncLogDialog::refresh);
}

// 刷新: 从 window_registry.db 读取最近 200 条 sync_log 记录
void SyncLogDialog::refresh() {
    table_->setRowCount(0);

    // 查找 window_registry.db
    QString dbPath = QApplication::applicationDirPath() + "/../window_registry.db";
    if (!QFileInfo::exists(dbPath)) {
        dbPath = QDir::currentPath() + "/window_registry.db";
    }

    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db,
        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK || !db) {
        if (db) sqlite3_close(db);  // 失败句柄仍需关闭以免泄漏
        statusLabel_->setText("无法打开数据库");
        return;
    }

    const char* sql = "SELECT sync_time, action, variety, contract, detail, rows_added, status "
                      "FROM sync_log ORDER BY id DESC LIMIT 200";
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
        sqlite3_close(db);
        statusLabel_->setText("sync_log 表不存在（首次同步后自动创建）");
        return;
    }

    int row = 0;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        table_->insertRow(row);

        auto setCell = [&](int col, const QString& text) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table_->setItem(row, col, item);
        };

        auto colText = [stmt](int i) {
            auto* t = sqlite3_column_text(stmt, i);
            return t ? QString::fromUtf8(reinterpret_cast<const char*>(t)) : "";
        };

        setCell(0, colText(0));  // sync_time
        setCell(1, colText(1));  // action
        setCell(2, colText(2));  // variety
        setCell(3, colText(3));  // contract
        setCell(4, colText(4));  // detail
        setCell(5, QString::number(sqlite3_column_int(stmt, 5)));  // rows_added

        QString status = colText(6);
        auto* statusItem = new QTableWidgetItem(status);
        statusItem->setFlags(statusItem->flags() & ~Qt::ItemIsEditable);
        statusItem->setForeground(status == "ok" ? QColor("#60d060") : QColor("#f06060"));
        table_->setItem(row, 6, statusItem);

        row++;
    }

    sqlite3_finalize(stmt);
    sqlite3_close(db);

    statusLabel_->setText(QString("%1 条记录").arg(row));
}
