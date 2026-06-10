// ==== main_launcher_server.cpp =================================================
// MainLauncher 实现之一 — 服务端生命周期管理
//
// 自 main_launcher.cpp 抽出: 连接状态回调 (onServerConnected/Disconnected/Log)、
// 服务端状态弹窗、可执行文件定位、进程启停 (startServer/stopServer, 含 SIGTERM/SIGKILL 降级)。

#include "main_launcher.h"
#include "server_control_widget.h"
#include "../network/server_connector.h"
#include <QStatusBar>
#include <QMessageBox>
#include <QProcess>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QDir>
#include <QApplication>
#include <QTimer>
#include <csignal>
#include "spdlog/spdlog.h"


// ═══════════════════════════════════════════════════════════════════════════
// ── 服务端通信 ───────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 服务端连接建立时的处理
// 更新状态栏显示"已连接"状态，并通过 serverControl_ 更新 UI 为在线状态，
// 同时显示服务端版本号。
void MainLauncher::onServerConnected() {
    statusBar()->showMessage("🟢 服务端已连接");
    serverControl_->setOnline(true, serverConn_->serverVersion());
}

// 服务端连接断开时的处理
// 如果不是正在主动关闭服务端（serverShuttingDown_），则显示断开提示。
// 同时检测记录的 PID 是否仍存活（kill(pid, 0) 不发送信号，仅检查进程存在性），
// 若进程已终止则清零 PID。
void MainLauncher::onServerDisconnected() {
    if (!serverShuttingDown_) {
        statusBar()->showMessage("🔴 服务端连接断开");
    }
    serverControl_->setOnline(false);
    // kill(pid, 0)：信号 0 表示"错误检查"，不发送实际信号，仅测试进程存在性
    if (serverPid_ > 0 && kill(serverPid_, 0) != 0)
        serverPid_ = 0;
}

// 接收服务端运行时日志消息
// 将日志内容显示在状态栏，持续 5 秒后自动消失。
// 参数 level: 日志级别（如 "info", "warn", "error"），当前未使用
void MainLauncher::onServerLog(const QString& level, const QString& msg) {
    Q_UNUSED(level);
    statusBar()->showMessage(msg, 5000);
}

// 显示服务端状态弹窗
// 根据当前连接状态，展示服务端版本、连接地址和状态指示。
void MainLauncher::showServerStatus() {
    if (serverConn_->isConnected()) {
        QMessageBox::information(this, "服务端状态",
            QString("<h3>🖥️ 服务端状态</h3>"
            "<p>%1</p>"
            "<p>状态: <span style='color:#4c4'>🟢 已连接</span></p>"
            "<p>地址: 127.0.0.1:9527</p>")
            .arg(serverConn_->serverVersion()));
    } else {
        QMessageBox::information(this, "服务端状态",
            "<h3>🖥️ 服务端状态</h3>"
            "<p>状态: <span style='color:#c44'>🔴 未连接</span></p>"
            "<p>点击左侧面板底部 [启动服务] 按钮启动服务端</p>");
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 服务端生命周期管理 ───────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════
// 服务端管理采用"独立进程 + TCP 连接"架构：
//   启动：QProcess::startDetached → 独立子进程 → ServerConnector 自动重连检测
//   关闭：优先 TCP 优雅关闭 → 超时降级 SIGTERM → 超时降级 SIGKILL
// 这种设计确保了客户端崩溃不会影响服务端，服务端崩溃也能被客户端检测到。
// ═══════════════════════════════════════════════════════════════════════════

// 查找已编译的服务端可执行文件路径
// 返回值优先级：
//   1. 应用目录相对路径（支持不同构建配置）
//   2. 编译期已知的绝对路径（最后的回退方案）
QString MainLauncher::findServerPath() const {
    // 从 QApplication::applicationDirPath() 推断项目根目录
    QString appDir = QApplication::applicationDirPath();
    QStringList candidates = {
        appDir + "/../server/out/chengfeng-server",   // out 目录（Release 构建）
        appDir + "/../server/build/chengfeng-server",  // build 目录（Debug 构建）
        appDir + "/../../server/out/chengfeng-server", // 更深的目录层级
        appDir + "/../../server/build/chengfeng-server",
    };
    for (const auto& p : candidates) {
        if (QFileInfo::exists(p)) return QFileInfo(p).absoluteFilePath();
    }
    // 回退方案：编译期已知的默认路径
    return "/opt/chengfeng/server/out/chengfeng-server";
}

// 启动服务端进程
// 使用 QProcess::startDetached 以完全独立的进程启动，返回 PID 保存到 serverPid_。
// 启动后依赖 ServerConnector 的自动重连机制检测服务上线。
// startDetached 无法提供信号通知，因此通过连接器状态变化间接感知。
void MainLauncher::startServer() {
    // 防止重复启动
    if (serverConn_->isConnected()) {
        QMessageBox::information(this, "提示", "服务端已在运行中");
        return;
    }

    // 验证可执行文件存在
    QString serverPath = findServerPath();
    if (!QFileInfo::exists(serverPath)) {
        QMessageBox::warning(this, "启动失败",
            QString("找不到服务端程序:\n%1\n\n请先编译服务端:").arg(serverPath)
            + "\ncd server && cmake -B build && cmake --build build");
        return;
    }

    // 更新 UI 状态为"启动中"
    serverControl_->setStarting(true);
    statusBar()->showMessage("正在启动服务端...");

    // startDetached: 创建独立进程，不会随客户端退出而终止
    qint64 pid = 0;
    bool ok = QProcess::startDetached(serverPath, {},
        QFileInfo(serverPath).absolutePath(), &pid);
    if (ok && pid > 0) {
        serverPid_ = pid;  // 记录 PID 用于后续终止
        statusBar()->showMessage(
            QString("服务端已启动 (PID: %1)，等待连接...").arg(pid));
    } else {
        serverControl_->setOnline(false);
        statusBar()->showMessage("❌ 服务端启动失败");
    }
}

// 停止服务端进程 — 级联关闭策略
// 阶段 1 (即时)：通过 TCP 发送 JSON 关闭指令 {"type":"server_shutdown"}
// 阶段 2 (3 秒后)：若进程仍存活，发送 SIGTERM（优雅终止信号）
// 阶段 3 (5 秒后)：若进程仍存活，发送 SIGKILL（强制终止信号）
// 这种三级级联策略确保服务端能优雅保存数据，同时避免无限等待。
void MainLauncher::stopServer() {
    if (!serverConn_->isConnected()) {
        QMessageBox::information(this, "提示", "服务端未在运行");
        return;
    }

    // 设置关闭标志，防止断开连接时触发误报
    serverShuttingDown_ = true;
    statusBar()->showMessage("正在关闭服务端...");

    // ── 阶段 1: TCP 优雅关闭 ────────────────────────────────────────────
    QJsonObject msg;
    msg["type"] = "server_shutdown";
    msg["id"] = "shutdown1";
    QJsonDocument doc(msg);
    QByteArray shutdownCmd = doc.toJson(QJsonDocument::Compact) + "\n";

    auto* shutdownSock = new QTcpSocket(this);
    shutdownSock->connectToHost("127.0.0.1", 9527);
    // 连接成功后发送关闭指令
    connect(shutdownSock, &QTcpSocket::connected,
        [shutdownSock, shutdownCmd]() {
            shutdownSock->write(shutdownCmd);
            shutdownSock->flush();
            shutdownSock->waitForBytesWritten(2000);  // 等待最多 2 秒确保数据发送
        });

    // ── 阶段 2 & 3: 超时强制终止 ──────────────────────────────────────
    QTimer::singleShot(3000, this, [this]() {
        // kill(pid, 0): 检查进程是否仍存活
        if (serverPid_ > 0 && kill(serverPid_, 0) == 0) {
            // 阶段 2: SIGTERM（让进程有机会清理资源）
            spdlog::warn("优雅关闭超时，强制终止服务端");
            kill(serverPid_, SIGTERM);
            // 阶段 3: 再等 2 秒后 SIGKILL（强制终止，不可捕获）
            QTimer::singleShot(2000, this, [this]() {
                if (serverPid_ > 0 && kill(serverPid_, 0) == 0)
                    kill(serverPid_, SIGKILL);
            });
        }
        serverShuttingDown_ = false;  // 重置关闭标志
    });
}
