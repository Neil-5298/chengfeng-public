// ==== server_connector.cpp - 服务端 TCP 通信客户端（实现） =====================================
//
// 实现 ServerConnector 的 TCP 连接管理和 JSON 行协议通信。
//
// 通信协议细节:
//
//   TCP 流式传输:
//     由于 TCP 是流协议，消息可能粘包（多条消息在一次 recv 中）
//     或拆包（一条消息分多次 recv 到达）。本实现通过 buffer_ 累积，
//     以 '\n' 为消息分隔符进行切割解包。
//
//     处理流程:
//       onReadyRead() → socket_->readAll() → buffer_.append()
//       → while (find('\n')) → 取出 line → parseLine(line)
//       → 未完整行保留在 buffer_ 中等待下次数据到达
//
//   JSON 行协议:
//     每条消息是紧凑的单行 JSON（QJsonDocument::Compact），
//     以 '\n' 结尾。这是 chengfeng-server 端统一的消息格式。
//
//     请求示例:
//       {"type":"sync_now","id":"req1"}\n
//       {"type":"backfill","id":"req2","data":{"variety":"fu"}}\n
//
//     响应示例:
//       {"type":"status","id":"welcome","data":{"server":"chengfeng","version":"1.0"}}\n
//       {"type":"result","id":"req1","data":{"ok":true,"detail":"同步完成"}}\n
//       {"type":"log","data":{"level":"info","message":"开始下载..."}}\n
//
//   消息路由:
//     parseLine() 根据 type 字段将 JSON 分发到不同信号:
//       type="status" + id="welcome" → 保存 serverVersion_
//       type="status"                 → emit statusReceived(data)
//       type="log"                    → emit logReceived(level, message)
//       type="result"                 → emit resultReceived + resultDataReceived
//       type="sync_progress"          → emit logReceived(进度信息)
//
// 重连机制:
//   - 首次连接: 构造函数末尾调用 tryReconnect()
//   - 断线重连: onError() 中 connected_=false → reconnectTimer_.start()
//   - 定时器: 单次触发 (setSingleShot=true)，间隔 5 秒
//   - 防重: connected_ 为 true 时直接返回
//
// ========================================================================================

#include "server_connector.h"
#include <QJsonDocument>
#include "spdlog/spdlog.h"

namespace chengfeng {

// ── 构造与初始化 ────────────────────────────────────────────────────

// 构造 TCP socket、设置信号连接、配置重连定时器，
// 并立即发起首次连接尝试
ServerConnector::ServerConnector(QObject* parent) : QObject(parent) {
    socket_ = new QTcpSocket(this);

    // 绑定 TCP 信号到处理槽
    connect(socket_, &QTcpSocket::connected, this, &ServerConnector::onConnected);
    connect(socket_, &QTcpSocket::readyRead, this, &ServerConnector::onReadyRead);
    connect(socket_, &QTcpSocket::errorOccurred, this, &ServerConnector::onError);

    // 配置重连定时器：5秒后触发单次重连
    reconnectTimer_.setInterval(5000);
    reconnectTimer_.setSingleShot(true);
    connect(&reconnectTimer_, &QTimer::timeout, this, &ServerConnector::tryReconnect);

    // 首次连接 — 异步执行，不阻塞构造函数返回
    tryReconnect();
}

// ── 指令发送 ────────────────────────────────────────────────────────

// 发送 sync_now 指令 — 触发服务端立即同步数据
QString ServerConnector::syncNow() {
    QString id = QString("req%1").arg(++reqCounter_);  // 生成唯一请求 ID
    sendMessage("sync_now", id);
    return id;
}

// 发送 get_status 指令 — 查询服务端运行状态（uptime/活跃任务等）
QString ServerConnector::getStatus() {
    QString id = QString("req%1").arg(++reqCounter_);
    sendMessage("get_status", id);
    return id;
}

// 发送 backfill 指令 — 回补指定品种的历史数据
QString ServerConnector::runBackfill(const QString& variety) {
    QString id = QString("req%1").arg(++reqCounter_);
    sendMessage("backfill", id, {{"variety", variety}});
    return id;
}

// 发送 scan_new 指令 — 扫描市场新上市的合约
QString ServerConnector::scanNew() {
    QString id = QString("req%1").arg(++reqCounter_);
    sendMessage("scan_new", id);
    return id;
}

// 发送 quality_check 指令 — 对数据目录进行质量检查
QString ServerConnector::qualityCheck(const QString& dir) {
    QString id = QString("req%1").arg(++reqCounter_);
    QJsonObject data;
    if (!dir.isEmpty()) data["dir"] = dir;  // 可选参数
    sendMessage("quality_check", id, data);
    return id;
}

// 发送 data_stats 指令 — 获取数据目录的统计信息
QString ServerConnector::getDataStats(const QString& dir) {
    QString id = QString("req%1").arg(++reqCounter_);
    QJsonObject data;
    if (!dir.isEmpty()) data["dir"] = dir;
    sendMessage("data_stats", id, data);
    return id;
}

// 发送 refresh_quality_db 指令 — 刷新质量数据库
QString ServerConnector::refreshQualityDb() {
    QString id = QString("req%1").arg(++reqCounter_);
    sendMessage("refresh_quality_db", id);
    return id;
}

// 发送 query_contract_status 指令 — 查询合约状态
// 可选按品种过滤和仅显示问题合约
QString ServerConnector::queryContractStatus(const QString& variety, bool onlyProblems) {
    QString id = QString("req%1").arg(++reqCounter_);
    QJsonObject data;
    if (!variety.isEmpty()) data["variety"] = variety;
    if (onlyProblems) data["only_problems"] = true;
    sendMessage("query_contract_status", id, data);
    return id;
}

// ── 消息序列化与发送 ───────────────────────────────────────────────

// 将消息对象序列化为紧凑 JSON 并发送
//
// 消息格式: {"type":"...","id":"..."[,"data":{...}]}
// 使用 QJsonDocument::Compact 生成单行 JSON，追加 \n 分隔符，
// 然后 flush() 立即发送（不等待缓冲区满）
void ServerConnector::sendMessage(const QString& type, const QString& id,
                                   const QJsonObject& data) {
    QJsonObject msg;
    msg["type"] = type;
    msg["id"] = id;
    if (!data.isEmpty()) msg["data"] = data;

    QJsonDocument doc(msg);
    QByteArray bytes = doc.toJson(QJsonDocument::Compact);
    socket_->write(bytes + "\n");
    socket_->flush();  // 立即发送，减少延迟
}

// ── 连接管理 ────────────────────────────────────────────────────────

// 尝试连接服务端
// 若已连接 (connected_ == true) 则直接返回，防止重复连接
void ServerConnector::tryReconnect() {
    if (connected_) return;
    spdlog::info("ServerConnector: 尝试连接 {}:{}", host_.toStdString(), port_);
    socket_->connectToHost(host_, port_);
}

// TCP 连接成功回调
// 标记连接状态、停止重连定时器、发出 connected 信号，
// 然后自动发送 get_status 获取服务端版本信息
void ServerConnector::onConnected() {
    connected_ = true;
    reconnectTimer_.stop();  // 连接成功，停止重连
    spdlog::info("ServerConnector: 已连接");
    emit connected();
    getStatus();  // 连接后自动查询状态 → 触发 welcome 消息处理
}

// TCP 错误回调
// 首次连接失败或运行时断开都会触发此回调
// 清空发送缓冲区、标记断开、启动重连定时器
void ServerConnector::onError(QAbstractSocket::SocketError err) {
    Q_UNUSED(err);
    if (connected_) {
        connected_ = false;
        spdlog::warn("ServerConnector: 连接断开");
        emit disconnected();
    }
    reconnectTimer_.start();  // 5秒后重试
}

// ── 数据接收与解析 ─────────────────────────────────────────────────

// 处理 TCP 可读数据 — 缓冲 + 行解包
//
// 粘包/拆包处理策略:
//   1. 将本次读取的所有数据追加到 buffer_
//   2. 在 buffer_ 中查找第一个 '\n' 的位置
//   3. 若找到: 取 '\n' 之前的字节作为一条完整消息，trim() 去除首尾空白
//   4. 从 buffer_ 中移除已处理的部分
//   5. 重复 2-4 直到没有完整的行
//   6. 残留的不完整行保留在 buffer_ 中等待下次 onReadyRead
void ServerConnector::onReadyRead() {
    buffer_.append(socket_->readAll());

    while (true) {
        int idx = buffer_.indexOf('\n');
        if (idx < 0) break;  // 没有完整行，等待更多数据

        QByteArray line = buffer_.left(idx).trimmed();
        buffer_.remove(0, idx + 1);  // 移除已处理的行（含 \n）

        if (!line.isEmpty()) parseLine(line);
    }
}

// 解析单行 JSON 并路由到对应信号
//
// 消息路由表:
//   type="status" + id="welcome" → 保存版本信息
//   type="status"                → statusReceived(data)
//   type="log"                   → logReceived(level, message)
//   type="result"                → resultReceived + resultDataReceived
//   type="sync_progress"         → logReceived(进度百分比)
void ServerConnector::parseLine(const QByteArray& line) {
    QJsonDocument doc = QJsonDocument::fromJson(line);
    if (!doc.isObject()) return;  // 无效 JSON，丢弃

    QJsonObject msg = doc.object();
    QString type = msg["type"].toString();
    QString id   = msg["id"].toString();
    QJsonObject data = msg["data"].toObject();

    if (type == "status" && id == "welcome") {
        // welcome 消息: 服务端首次连接后发送
        // 格式: {"type":"status","id":"welcome","data":{"server":"chengfeng","version":"1.0"}}
        serverVersion_ = data["server"].toString() + " v" + data["version"].toString();
        spdlog::info("服务端信息: {}", serverVersion_.toStdString());
    }
    else if (type == "status") {
        // 状态更新: 通用状态推送（如数据同步进度、服务健康状况）
        emit statusReceived(data);
    }
    else if (type == "log") {
        // 日志消息: 服务端转发日志到客户端
        // 格式: {"type":"log","data":{"level":"info","message":"..."}}
        emit logReceived(data["level"].toString(), data["message"].toString());
    }
    else if (type == "result") {
        // 指令执行结果: 包含操作成功/失败状态和详细信息
        // 格式: {"type":"result","id":"req1","data":{"ok":true,"detail":"完成"}}
        emit resultReceived(id, data["ok"].toBool(), data["detail"].toString());
        emit resultDataReceived(id, data);
    }
    else if (type == "sync_progress") {
        // 同步进度: 数据同步过程中的实时进度
        // 格式: {"type":"sync_progress","data":{"current":50,"total":100}}
        // 转换为日志级别 info 的消息发出
        emit logReceived("info",
            QString("同步进度 %1/%2").arg(data["current"].toInt()).arg(data["total"].toInt()));
    }
}

} // namespace chengfeng
