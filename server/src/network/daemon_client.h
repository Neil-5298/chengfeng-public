// ===================================================================
// daemon_client.h — Python daemon 的 C++ TCP 客户端
// ===================================================================
//
// 连接 Python sync_daemon.py（监听 127.0.0.1:19528），发送 JSON 指令
// 并接收 JSON 响应。支持断线自动重连。
//
// 通信协议（JSON/TCP，换行分隔）：
//   → {"action": "sync",   "varieties": ["fu","ma","sc"]}
//   → {"action": "ping"}
//   → {"action": "status"}
//   ← {"ok": true, "min1_added": 1234, "daily_added": 56, ...}
//   ← {"pong": true}
//   ← {"status": "running", ...}
//
// 重连机制：
//   断线后 5 秒自动重连（exponential backoff 简化版）
//   主动 disconnect 时不重连（intentionalDisconnect_ 标志）
//
// ===================================================================

#pragma once

#include <QObject>
#include <QTcpSocket>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>
#include <QDateTime>

namespace chengfeng {

/// Python sync_daemon 的 C++ 客户端
///
/// 服务端通过此类与 Python daemon 通信，触发数据同步。
/// 所有操作都是异步的（不阻塞 Qt 事件循环）。
class DaemonClient : public QObject {
    Q_OBJECT
public:
    explicit DaemonClient(QObject* parent = nullptr);

    /// 发送同步指令
    /// @param varieties 要同步的品种列表（空列表 = 使用 daemon 默认品种）
    void sync(const QStringList& varieties = {});

    /// 发送心跳探测
    void ping();

    /// 查询 daemon 运行状态
    void queryStatus();

    /// 当前是否已连接到 daemon
    bool isConnected() const;

signals:
    /// 连接建立
    void connected();

    /// 连接断开
    void disconnected();

    /// 同步结果返回（sync 指令的响应）
    void syncResult(const QJsonObject& result);

    /// 心跳响应
    void pingResult(const QJsonObject& result);

    /// 状态查询响应
    void statusResult(const QJsonObject& result);

    /// 连接错误
    void error(const QString& msg);

private slots:
    // ── Socket 事件处理 ──

    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void onErrorOccurred(QAbstractSocket::SocketError err);

    /// 定时器触发重连
    void tryReconnect();

private:
    // ── 内部方法 ──

    /// 发送 JSON 消息（自动追加换行符）
    void sendJson(const QJsonObject& obj);

    /// 连接到 daemon（异步，不阻塞）
    void connectToDaemon();

    // ── 成员 ──

    QTcpSocket* socket_;             ///< TCP socket 对象
    QTimer*     reconnectTimer_;     ///< 重连定时器（5 秒间隔）
    QString     buffer_;             ///< 接收缓冲区（累积不完整的行）
    QString     host_ = QStringLiteral("127.0.0.1");
    int         port_ = 19528;       ///< daemon 监听端口

    /// 主动断开标志 — 为 true 时断线不触发自动重连
    bool intentionalDisconnect_ = false;
};

} // namespace chengfeng
