// ===================================================================
// daemon_client.cpp — Python daemon 的 C++ TCP 客户端实现
// ===================================================================
//
// 实现与 Python sync_daemon.py 的 JSON/TCP 通信。
//
// 响应分发逻辑（onReadyRead）：
//   根据 JSON 内容判断响应类型：
//     - 包含 "pong"   → pingResult 信号
//     - 包含 "status" → statusResult 信号
//     - 包含 "min1_added" 或 "ok" → syncResult 信号
//     - 其他          → 记录警告
//
// ===================================================================

#include "daemon_client.h"
#include <QJsonDocument>
#include "spdlog/spdlog.h"

namespace chengfeng {

// ── 构造 / 连接 ─────────────────────────────────────────────

DaemonClient::DaemonClient(QObject* parent)
    : QObject(parent)
    , socket_(new QTcpSocket(this))
    , reconnectTimer_(new QTimer(this))
{
    // 重连定时器：5 秒后重试，单次触发
    reconnectTimer_->setInterval(5000);
    reconnectTimer_->setSingleShot(true);

    // Qt 信号连接
    connect(socket_, &QTcpSocket::connected,
            this, &DaemonClient::onConnected);
    connect(socket_, &QTcpSocket::readyRead,
            this, &DaemonClient::onReadyRead);
    connect(socket_, &QTcpSocket::disconnected,
            this, &DaemonClient::onDisconnected);
    connect(socket_, &QTcpSocket::errorOccurred,
            this, &DaemonClient::onErrorOccurred);
    connect(reconnectTimer_, &QTimer::timeout,
            this, &DaemonClient::tryReconnect);

    spdlog::info("DaemonClient: 初始化完成, 目标 {}:{}", host_.toStdString(), port_);

    // 构造时立即尝试连接（异步，不阻塞）
    connectToDaemon();
}

// ── 连接状态查询 ─────────────────────────────────────────────

bool DaemonClient::isConnected() const
{
    return socket_->state() == QAbstractSocket::ConnectedState;
}

// ── 连接 daemon ──────────────────────────────────────────────

void DaemonClient::connectToDaemon()
{
    // 只在未连接状态时尝试连接，避免重复连接
    if (socket_->state() != QAbstractSocket::UnconnectedState) {
        return;
    }
    spdlog::info("DaemonClient: 正在连接 {}:{}", host_.toStdString(), port_);
    socket_->connectToHost(host_, port_);
}

// ── 公共接口 ──────────────────────────────────────────────────

void DaemonClient::sync(const QStringList& varieties)
{
    QJsonObject cmd;
    cmd["action"] = "sync";
    // 如果指定了品种列表，附加到请求中
    if (!varieties.isEmpty()) {
        QJsonArray arr;
        for (const QString& v : varieties)
            arr.append(v);
        cmd["varieties"] = arr;
    }
    sendJson(cmd);
}

void DaemonClient::ping()
{
    QJsonObject cmd;
    cmd["action"] = "ping";
    sendJson(cmd);
}

void DaemonClient::queryStatus()
{
    QJsonObject cmd;
    cmd["action"] = "status";
    sendJson(cmd);
}

// ── 内部发送 ──────────────────────────────────────────────────

void DaemonClient::sendJson(const QJsonObject& obj)
{
    if (!isConnected()) {
        spdlog::warn("DaemonClient: 未连接，无法发送指令");
        return;
    }
    // 序列化 + 换行分隔
    QJsonDocument doc(obj);
    QByteArray data = doc.toJson(QJsonDocument::Compact) + "\n";
    socket_->write(data);
    spdlog::debug("DaemonClient: → {}", QString::fromUtf8(data).trimmed().toStdString());
}

// ── 信号槽：连接事件 ────────────────────────────────────────

void DaemonClient::onConnected()
{
    spdlog::info("DaemonClient: 已连接到 daemon");

    // 连接成功后停止重连定时器（如果正在计时）
    reconnectTimer_->stop();
    emit connected();
}

void DaemonClient::onDisconnected()
{
    spdlog::info("DaemonClient: 与 daemon 断开连接");
    emit disconnected();

    // 非主动断开时启动自动重连
    if (!intentionalDisconnect_) {
        reconnectTimer_->start();
    }
}

void DaemonClient::onErrorOccurred(QAbstractSocket::SocketError err)
{
    QString msg = socket_->errorString();
    spdlog::warn("DaemonClient: Socket 错误 ({}): {}",
                 static_cast<int>(err), msg.toStdString());
    // 不重复 emit error，因为 disconnected 信号也会触发
    // 错误信息仅记录日志，主逻辑由 disconnected → 重连驱动
}

void DaemonClient::tryReconnect()
{
    spdlog::info("DaemonClient: 尝试重连...");
    // abort() 重置 socket 到 UnconnectedState，允许重新 connectToHost
    socket_->abort();
    connectToDaemon();
}

// ── 响应解析 ──────────────────────────────────────────────────

void DaemonClient::onReadyRead()
{
    // 累积数据到缓冲区
    buffer_ += QString::fromUtf8(socket_->readAll());

    // 按换行符分割，逐条处理
    while (true) {
        int idx = buffer_.indexOf('\n');
        if (idx < 0) break;  // 没有完整的行，等更多数据

        QString line = buffer_.left(idx).trimmed();
        buffer_ = buffer_.mid(idx + 1);  // 剩余数据留在缓冲区

        if (line.isEmpty()) continue;

        // ── 解析 JSON ──
        QJsonParseError parseErr;
        QJsonDocument doc = QJsonDocument::fromJson(line.toUtf8(), &parseErr);
        if (parseErr.error != QJsonParseError::NoError) {
            spdlog::warn("DaemonClient: JSON 解析失败: {} | raw: {}",
                         parseErr.errorString().toStdString(),
                         line.left(200).toStdString());
            continue;
        }

        QJsonObject obj = doc.object();
        spdlog::debug("DaemonClient: ← {}", line.left(200).toStdString());

        // ── 根据内容分发到对应信号 ──
        if (obj.contains("pong")) {
            // 心跳响应: {"pong": true}
            emit pingResult(obj);
        } else if (obj.contains("status")) {
            // 状态查询: {"status": "running", ...}
            emit statusResult(obj);
        } else if (obj.contains("min1_added") || obj.contains("ok")) {
            // 同步结果: {"ok": true, "min1_added": 1234, "daily_added": 56, ...}
            // 或错误:    {"ok": false, "error": "..."}
            emit syncResult(obj);
        } else {
            // 无法识别的响应格式
            spdlog::warn("DaemonClient: 无法识别的响应: {}",
                         line.left(100).toStdString());
        }
    }
}

} // namespace chengfeng
