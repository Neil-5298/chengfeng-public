// ═══════════════════════════════════════════════════════════════
// client/src/views/sync_log_dialog.h
// ═══════════════════════════════════════════════════════════════
// 同步日志查看器 — 显示每日数据同步操作的记录
//
// Qt 组件体系位置:
//   应用层 (Views) → SyncLogDialog : FramelessWindow → 独立弹窗
//
// 核心设计:
//   - 从 window_registry.db 的 sync_log 表读取最近 200 条同步记录
//   - QTableWidget 展示: 时间/操作/品种/合约/详情/新增行数/状态
//   - 状态着色: 成功(绿) / 失败(红)
//   - 手动刷新按钮
// ═══════════════════════════════════════════════════════════════

#pragma once

#include "frameless_window.h"
#include <QTableWidget>
#include <QLabel>

/// @brief 同步日志查看器
///
/// 继承自 FramelessWindow, 从 SQLite 数据库读取数据同步日志。
///
/// 信号/槽: 无对外信号, 内部仅 refresh() 绑定到刷新按钮
///
/// UI 布局结构:
///   ┌──────────────────────────────────────────┐
///   │ [状态栏]                                   │
///   ├──────────────────────────────────────────┤
///   │ [🔄刷新]  N 条记录                         │
///   ├──────────────────────────────────────────┤
///   │ QTableWidget (7 列)                      │
///   │ 时间|操作|品种|合约|详情|新增行数|状态       │
///   └──────────────────────────────────────────┘
class SyncLogDialog : public FramelessWindow {
    Q_OBJECT
public:
    explicit SyncLogDialog(QWidget* parent = nullptr);

private:
    /// @brief 搭建 UI 控件和布局
    void setupUi();
    /// @brief 从 window_registry.db 重新读取 sync_log 表
    void refresh();

    QTableWidget* table_;       ///< 7 列同步日志表格
    QLabel*       statusLabel_;  ///< 状态/记录数标签
};
