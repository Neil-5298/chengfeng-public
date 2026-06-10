// ═══════════════════════════════════════════════════════════════
// client/src/views/server_control_widget.h
// ═══════════════════════════════════════════════════════════════
// 服务端控制组件 — 状态指示 + 启停按钮
//
// Qt 组件体系位置:
//   应用层 (Views) → ServerControlWidget : QWidget → 嵌入主窗口底部
//
// 核心设计:
//   - 三态显示: 在线(绿) / 离线(红) / 启动中(黄)
//   - 按钮切换: 在线时显示「停止服务」→ emit stopRequested()
//               离线时显示「启动服务」→ emit startRequested()
//   - 版本信息: 在线时显示服务端版本字符串
// ═══════════════════════════════════════════════════════════════

#pragma once

#include <QWidget>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

/// @brief 服务端控制组件
///
/// 继承自 QWidget, 嵌入主窗口底部, 提供服务端状态显示和启停控制。
///
/// 信号接口:
///   - startRequested() — 用户点击「启动服务」, 由父窗口处理进程启动
///   - stopRequested()  — 用户点击「停止服务」, 由父窗口处理进程终止
///
/// 状态枚举:
///   - 离线 (online=false, starting=false) → 🔴 服务端离线 [启动服务]
///   - 启动中 (starting=true)               → 🟡 正在启动... [启动中...]
///   - 在线 (online=true)                   → 🟢 服务端在线 [停止服务] + 版本
///
/// UI 布局结构:
///   ┌──────────────────────────────────────┐
///   │ ⚫ 服务端状态文字                      │
///   │    版本信息                           │
///   │ [    启动服务 / 停止服务 / 启动中...  ] │
///   └──────────────────────────────────────┘
class ServerControlWidget : public QWidget {
    Q_OBJECT
public:
    explicit ServerControlWidget(QWidget* parent = nullptr);

    /// @brief 设置为在线/离线状态
    /// @param online  是否在线
    /// @param version 服务端版本字符串 (在线时显示)
    void setOnline(bool online, const QString& version = "");

    /// @brief 设置为启动中状态 (显示「正在启动...」, 禁用按钮)
    void setStarting(bool starting);

signals:
    /// @brief 用户请求启动服务端
    void startRequested();
    /// @brief 用户请求停止服务端
    void stopRequested();

private:
    /// @brief 根据 online_/starting_ 状态更新所有控件
    void updateUi();

    QLabel*      statusDot_;     ///< 状态指示灯 (⚫/🟢/🔴/🟡)
    QLabel*      statusText_;    ///< 状态文字
    QLabel*      versionText_;   ///< 版本信息 (在线时可见)
    QPushButton* actionBtn_;     ///< 操作按钮 (启动/停止)
    bool         online_ = false;   ///< 是否在线
    bool         starting_ = false; ///< 是否启动中
    QString      version_;          ///< 版本字符串
};
