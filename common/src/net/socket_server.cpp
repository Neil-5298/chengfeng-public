// ===================================================================
// cf/net/socket_server.cpp — 通用本地 TCP Socket 服务端实现
// ===================================================================
//
// 粘包处理算法（onReadyRead）：
//   缓冲区累积数据 → 查找 '\n' → 切出行 → 解析 JSON → 发射信号
//   → 剩余数据留在缓冲区 → 继续查找 '\n'，直到没有完整的行。
//
// ===================================================================

#include "cf/net/socket_server.h"

#include "cf/net/json_message.h"

namespace cf::net {

// ── 构造 / 析构 ──────────────────────────────────────────────

SocketServer::SocketServer(quint16 port, QObject* parent)
    : QObject(parent), server_(new QTcpServer(this)), port_(port)
{
    connect(server_, &QTcpServer::newConnection,
            this, &SocketServer::onNewConnection);
}

SocketServer::~SocketServer() {
    stop();
}

// ── 启停控制 ──────────────────────────────────────────────────

bool SocketServer::start() {
    // 仅监听本地回环地址（127.0.0.1），不暴露公网，避免远程攻击
    if (!server_->listen(QHostAddress::LocalHost, port_)) {
        emit logMessage("warn", QStringLiteral("监听失败: %1").arg(server_->errorString()));
        return false;
    }
    emit logMessage("info", QStringLiteral("监听 127.0.0.1:%1").arg(port_));
    return true;
}

void SocketServer::stop() {
    // close() 会触发 disconnected 信号 → onDisconnected 自动清理
    for (auto* s : clients_) {
        s->close();
    }
    server_->close();
}

// ── 客户端连接处理 ──────────────────────────────────────────

void SocketServer::onNewConnection() {
    // 队列中可能有多个等待连接
    while (server_->hasPendingConnections()) {
        auto* sock = server_->nextPendingConnection();

        const QString connId = QStringLiteral("c%1").arg(nextId_++);
        clients_[connId] = sock;
        buffers_[sock]   = QByteArray();

        connect(sock, &QTcpSocket::readyRead,    this, &SocketServer::onReadyRead);
        connect(sock, &QTcpSocket::disconnected, this, &SocketServer::onDisconnected);

        emit logMessage("info", QStringLiteral("客户端连接: %1").arg(connId));
        emit clientConnected(connId);
    }
}

void SocketServer::onDisconnected() {
    auto* sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;

    const QString connId = connIdOf(sock);
    if (!connId.isEmpty()) clients_.remove(connId);
    buffers_.remove(sock);

    // deleteLater：将析构推迟到事件循环末尾，避免信号处理中的悬垂指针
    sock->deleteLater();

    if (!connId.isEmpty()) {
        emit logMessage("info", QStringLiteral("客户端断开: %1").arg(connId));
        emit clientDisconnected(connId);
    }
}

// ── 数据接收与粘包处理 ──────────────────────────────────────

void SocketServer::onReadyRead() {
    auto* sock = qobject_cast<QTcpSocket*>(sender());
    if (!sock) return;

    QByteArray& buf = buffers_[sock];
    buf.append(sock->readAll());

    // 循环提取完整行
    for (int idx; (idx = buf.indexOf('\n')) >= 0; ) {
        const QByteArray line = buf.left(idx).trimmed();
        buf.remove(0, idx + 1);
        if (line.isEmpty()) continue;

        const QJsonObject msg   = parseMessage(line);
        const QString     type  = msg["type"].toString();
        const QString     reqId = msg["id"].toString();
        const QJsonObject data  = msg["data"].toObject();
        const QString     connId = connIdOf(sock);

        emit logMessage("info", QStringLiteral("收到指令: %1 from %2").arg(type, connId));
        emit commandReceived(connId, type, reqId, data);
    }
}

// ── 消息发送 ──────────────────────────────────────────────────

void SocketServer::sendTo(const QString& connId, const QString& type,
                          const QString& id, const QJsonObject& data) {
    auto it = clients_.constFind(connId);
    if (it == clients_.constEnd()) return;  // 客户端可能已断线

    QTcpSocket* sock = it.value();
    sock->write(buildMessage(type, id, data));
    sock->flush();  // 立即刷出，低延迟
}

void SocketServer::broadcast(const QString& type, const QString& id,
                             const QJsonObject& data) {
    // 消息只需构建一次，发送给所有客户端
    const QByteArray msg = buildMessage(type, id, data);
    for (auto* sock : clients_) {
        sock->write(msg);
        sock->flush();
    }
}

// ── 内部工具 ──────────────────────────────────────────────────

QString SocketServer::connIdOf(QTcpSocket* sock) const {
    for (auto it = clients_.constBegin(); it != clients_.constEnd(); ++it) {
        if (it.value() == sock) return it.key();
    }
    return {};
}

} // namespace cf::net
