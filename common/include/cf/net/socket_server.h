// ===================================================================
// cf/net/socket_server.h — 通用本地 TCP Socket 服务端
// ===================================================================
//
// 乘风系统 server / backtest 共享的 TCP 服务端实现。
// 监听 127.0.0.1:<port>，按 json_message.h 的 '\n' 分隔 JSON 协议收发。
//
// 设计特点：
//   1. 单线程事件驱动（Qt 信号/槽），无需手动管理线程
//   2. 多客户端并发连接（每个分配 "c0", "c1", ... 标识符）
//   3. '\n' 行分隔协议，自动处理粘包/拆包
//   4. 客户端断开自动清理 socket 与缓冲区
//   5. 不内嵌任何业务逻辑（如欢迎消息）——交由应用层经 clientConnected 处理
//   6. 不直接依赖具体日志后端——经 logMessage 信号上抛，由应用层接入
//
// ===================================================================

#pragma once

#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QTcpServer>
#include <QTcpSocket>

namespace cf::net {

/// 通用本地 TCP Socket 服务端。
///
/// 封装 Qt 的 QTcpServer/QTcpSocket，对外只暴露信号 + 收发接口。
/// 消息格式遵循 json_message.h 定义的 JSON 协议。
class SocketServer : public QObject {
    Q_OBJECT
public:
    /// @param port   监听端口
    /// @param parent Qt 父对象（由 Qt parent 机制管理生命周期）
    explicit SocketServer(quint16 port, QObject* parent = nullptr);

    ~SocketServer() override;

    /// 启动监听，失败返回 false（如端口被占用）。
    bool start();

    /// 停止监听并关闭所有客户端连接。
    void stop();

    /// 向指定客户端发送消息。
    /// @param connId 客户端标识符（如 "c0"）；客户端已断开时静默忽略
    void sendTo(const QString& connId, const QString& type, const QString& id,
                const QJsonObject& data = {});

    /// 向所有已连接客户端广播消息（常用于推送日志、进度）。
    void broadcast(const QString& type, const QString& id,
                   const QJsonObject& data = {});

    /// 当前监听端口。
    quint16 port() const { return port_; }

signals:
    /// 收到客户端指令（核心信号）——业务逻辑连接此信号实现命令分发。
    void commandReceived(const QString& connId, const QString& type,
                         const QString& reqId, const QJsonObject& data);

    /// 新客户端连接通知。
    void clientConnected(const QString& connId);

    /// 客户端断开通知。
    void clientDisconnected(const QString& connId);

    /// 内部日志事件（level: "info"/"warn"/"error"）——由应用层接入具体日志后端。
    void logMessage(const QString& level, const QString& message);

private slots:
    void onNewConnection();   ///< QTcpServer::newConnection
    void onReadyRead();       ///< QTcpSocket::readyRead（行协议解包）
    void onDisconnected();    ///< QTcpSocket::disconnected（资源清理）

private:
    /// 反查 socket 对应的 connId；未找到返回空串。
    QString connIdOf(QTcpSocket* sock) const;

    QTcpServer*                   server_;   ///< Qt TCP 服务端对象
    QMap<QString, QTcpSocket*>    clients_;  ///< connId → socket
    QMap<QTcpSocket*, QByteArray> buffers_;  ///< socket → 接收缓冲区
    quint16                       port_;     ///< 监听端口
    int                           nextId_ = 0; ///< 连接 ID 自增计数器
};

} // namespace cf::net
