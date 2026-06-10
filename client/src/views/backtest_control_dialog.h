// ═══════════════════════════════════════════════════════════════
// client/src/views/backtest_control_dialog.h
// ═══════════════════════════════════════════════════════════════
// 回测服务控制弹窗 — 启动/停止/重启 + 状态监控
//
// Qt 组件体系位置:
//   应用层 (Views) → BacktestControlDialog : QDialog → 模态/非模态弹窗
//
// 核心设计:
//   - 服务进程管理: 通过 QProcess 启动/终止回测引擎进程 (serverPath_)
//   - TCP 心跳探测: 每 3 秒向 127.0.0.1:9528 发送 JSON ping 命令,
//     通过 onPingOk/onPingFail 更新在线状态
//   - 优雅关闭: 停止时先通过 TCP 发送 shutdown 命令,
//     失败时回退到 QProcess::terminate/kill
//   - 状态显示: 在线(绿)/离线(红)/启动中(黄), 带 PID 和运行时长
//
// 回测策略与参数:
//   - 策略选择由回测引擎内部管理, 本工具仅负责进程生命周期
//   - 参数通过引擎的配置文件 (JSON/Toml) 传入
//   - 结果展示由引擎通过 WebSocket/TCP 推送到其他组件
// ═══════════════════════════════════════════════════════════════

#pragma once

#include <QDialog>
#include <QLabel>
#include <QPushButton>
#include <QProcess>
#include <QTcpSocket>
#include <QTimer>
#include <QDateTime>

/// @brief 回测服务控制弹窗
///
/// 继承自 QDialog, 提供回测引擎进程的生命周期管理:
///   启动 → 探测 → (在线) → 停止/重启
///
/// 信号/槽接口:
///   - 无对外信号, 内部闭环 (按钮→QProcess→QTimer)
///   - startServer() — 创建 QProcess 启动回测引擎
///   - stopServer()  — 通过 TCP shutdown 命令优雅关闭
///   - restartServer() — 先停后启
///   - pingServer() — 定时 TCP 探测 (3s 间隔)
///
/// UI 布局结构:
///   ┌─────────────────────────────────────┐
///   │  QGroupBox "服务状态"                │
///   │  🟢/🔴  在线/离线                    │
///   │  端口:9528 | PID:xxx | 运行:xx时xx分  │
///   ├─────────────────────────────────────┤
///   │  QGroupBox "操作"                    │
///   │  [启动]  [停止]  [重启]              │
///   └─────────────────────────────────────┘
class BacktestControlDialog : public QDialog {
    Q_OBJECT
public:
    /// @param serverPath 回测引擎可执行文件路径
    explicit BacktestControlDialog(const QString& serverPath, QWidget* parent = nullptr);
    ~BacktestControlDialog() override;

private slots:
    /// @brief 「启动」按钮 — 通过 QProcess 启动回测引擎
    void startServer();
    /// @brief 「停止」按钮 — 先 TCP shutdown, 失败则 kill 进程
    void stopServer();
    /// @brief 「重启」按钮 — 先停止再启动
    void restartServer();
    /// @brief 定时 ping 探测 (3s 间隔)
    void pingServer();
    /// @brief ping 连接成功 — 发送 {"type":"ping"} 并等待 pong 响应
    void onPingOk();
    /// @brief ping 失败 — 标记离线, 更新 UI
    void onPingFail();
    /// @brief QProcess 启动成功回调
    void onProcessStarted();
    /// @brief QProcess 退出回调
    void onProcessFinished(int exitCode);
    /// @brief QProcess 启动失败回调
    void onProcessError(QProcess::ProcessError err);

private:
    /// @brief 根据 online_ 状态更新所有控件的显示和启用状态
    void updateUi();
    /// @return 格式化的运行时长字符串 (如 "3 时 25 分")
    QString formatUptime() const;

    QString serverPath_;          ///< 回测引擎可执行文件路径
    QProcess* process_ = nullptr; ///< 回测引擎进程
    QTimer* pingTimer_;           ///< 定时 ping 定时器 (3s)
    QTcpSocket* pingSock_ = nullptr; ///< ping 连接 socket

    QLabel* statusDot_;     ///< 状态指示灯 (🟢/🔴/🟡)
    QLabel* statusText_;    ///< 状态文字 (在线/离线/启动中...)
    QLabel* infoText_;      ///< 详情文字 (端口/PID/运行时长)
    QPushButton* startBtn_;   ///< 启动按钮
    QPushButton* stopBtn_;    ///< 停止按钮
    QPushButton* restartBtn_; ///< 重启按钮

    bool online_ = false;       ///< 当前是否在线
    int pingPid_ = 0;           ///< 回测引擎进程 PID (通过 pong 获取)
    QDateTime startedAt_;       ///< 启动时间 (用于计算运行时长)
};
