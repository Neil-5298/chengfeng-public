// ==== server_connector.h - 服务端 TCP 通信客户端（头文件） =====================================
//
// 模块职责:
//   管理与 chengfeng-server 后端服务的长连接 TCP 通信，
//   提供指令发送、状态接收、日志转发等功能。
//
// 设计原则:
//   1. 长连接 — 客户端启动时建立 TCP 连接，保持到程序退出
//   2. 断线自动重连 — 连接断开后每 5 秒尝试重连
//   3. 行协议 — 每条消息为一行 JSON（\n 分隔），简化解析
//   4. 请求-响应模式 — 每条指令带唯一 ID，通过信号返回结果
//   5. 异步非阻塞 — QTcpSocket 的 readyRead/connected 信号驱动
//
// 通信协议（与 chengfeng-server 对标）:
//   ┌──────────────────────────────────────────────────────┐
//   │  请求格式（客户端 → 服务端）                          │
//   │  {"type":"<指令>","id":"<请求ID>","data":{...}}\n     │
//   │                                                      │
//   │  响应格式（服务端 → 客户端）                          │
//   │  {"type":"status","id":"welcome","data":{...}}\n     │
//   │  {"type":"status","id":"<请求ID>","data":{...}}\n    │
//   │  {"type":"result","id":"<请求ID>","data":{...}}\n    │
//   │  {"type":"log","data":{"level":"...","message":"..."}}│
//   │  {"type":"sync_progress","data":{...}}\n             │
//   └──────────────────────────────────────────────────────┘
//
// 连接地址:
//   host_: 127.0.0.1 (本地回环)
//   port_: 9527
//
// 支持的指令:
//   - sync_now            → 立即触发数据同步
//   - get_status          → 查询服务端运行状态
//   - backfill            → 回补指定品种的历史数据
//   - scan_new            → 扫描新上市合约
//   - quality_check       → 数据质量检查
//   - data_stats          → 数据统计
//   - refresh_quality_db  → 刷新质量数据库
//   - query_contract_status → 查询合约状态
//
// 依赖:
//   - Qt Network (QTcpSocket)
//   - spdlog (日志)
//
// 架构位置:
//   client/src/network/ — 网络层，被 main.cpp 全局持有
//
// ========================================================================================

#pragma once

#include <QObject>
#include <QTcpSocket>
#include <QJsonObject>
#include <QTimer>

namespace chengfeng {

/// ServerConnector — 与服务端的 TCP 长连接客户端
///
/// 管理 127.0.0.1:9527 的长连接，提供发送指令和接收响应的完整封装。
/// 全局持有唯一实例即可。
///
/// 使用方式:
///   auto* connector = new ServerConnector(this);
///   connect(connector, &ServerConnector::connected, ...);
///   connect(connector, &ServerConnector::resultReceived, ...);
///   QString reqId = connector->syncNow();  // 发送同步指令
///
/// 连接管理:
///   - 构造时自动发起首次连接尝试
///   - 断线后自动每 5 秒重试
///   - 连接成功后自动查询服务端状态
class ServerConnector : public QObject {
    Q_OBJECT
public:
    /// 构造 — 创建 TCP socket 并自动发起首次连接
    explicit ServerConnector(QObject* parent = nullptr);

    // ── 状态查询 ──────────────────────────────────────────────

    /// 检查当前是否连接到服务端
    bool isConnected() const { return connected_; }

    /// 获取服务端版本字符串（如 "chengfeng-server v1.2.0"）
    /// 在收到 welcome 消息后自动填充
    QString serverVersion() const { return serverVersion_; }

    // ── 指令发送（每个方法返回请求 ID 用于关联响应）──────

    /// 立即触发数据同步 — 对标 sync_now 指令
    QString syncNow();

    /// 查询服务端运行状态 — 对标 get_status 指令
    QString getStatus();

    /// 回补指定品种的历史数据 — 对标 backfill 指令
    /// @param variety 品种短码（如 "fu"、"sc"）
    QString runBackfill(const QString& variety);

    /// 扫描新上市合约 — 对标 scan_new 指令
    QString scanNew();

    /// 数据质量检查 — 对标 quality_check 指令
    /// @param dir 可选的数据目录（空字符串表示使用默认目录）
    QString qualityCheck(const QString& dir = QString());

    /// 获取数据统计 — 对标 data_stats 指令
    /// @param dir 可选的数据目录
    QString getDataStats(const QString& dir = QString());

    /// 刷新质量数据库 — 对标 refresh_quality_db 指令
    QString refreshQualityDb();

    /// 查询指定品种的合约状态 — 对标 query_contract_status 指令
    /// @param variety 品种短码（空字符串表示所有品种）
    /// @param onlyProblems 仅显示有问题的合约
    QString queryContractStatus(const QString& variety = QString(), bool onlyProblems = false);

signals:
    // ── 连接状态信号 ──────────────────────────────────────────

    /// 连接成功建立
    void connected();

    /// 连接断开（含首次连接失败）
    void disconnected();

    // ── 数据信号 ──────────────────────────────────────────────

    /// 收到服务端状态更新
    /// @param status 状态 JSON 对象（含 service、uptime、sync 等字段）
    void statusReceived(const QJsonObject& status);

    /// 收到服务端日志消息（通常转发到客户端日志系统）
    /// @param level 日志级别（info/warn/error）
    /// @param msg   日志内容
    void logReceived(const QString& level, const QString& msg);

    /// 收到指令执行结果
    /// @param reqId  关联的请求 ID
    /// @param ok     操作是否成功
    /// @param detail 结果详情文本
    void resultReceived(const QString& reqId, bool ok, const QString& detail);

    /// 收到指令执行的附加数据
    /// @param reqId 关联的请求 ID
    /// @param data  数据 JSON 对象
    void resultDataReceived(const QString& reqId, const QJsonObject& data);

    /// 连接错误（用于 UI 层显示错误提示）
    void error(const QString& message);

private slots:
    // ── 内部槽函数（处理 TCP 事件）──────────────────────────

    /// 处理 TCP 连接成功
    void onConnected();

    /// 处理可读数据 — 累积 buffer 并按行解析
    void onReadyRead();

    /// 处理 TCP 错误 — 标记断开并启动重连定时器
    void onError(QAbstractSocket::SocketError err);

    /// 定时器触发 — 尝试重新连接
    void tryReconnect();

private:
    // ── 内部方法 ──────────────────────────────────────────────

    /// 发送 JSON 消息（序列化 + 添加 \n 分隔符 + flush）
    /// @param type 指令类型字符串
    /// @param id   请求唯一 ID
    /// @param data 可选的附加数据
    void sendMessage(const QString& type, const QString& id,
                     const QJsonObject& data = {});

    /// 解析单行 JSON 并路由到对应信号
    /// @param line 完整的单行 JSON（不含 \n）
    void parseLine(const QByteArray& line);

    // ── 成员变量 ──────────────────────────────────────────────

    QTcpSocket* socket_;       ///< TCP socket
    QByteArray  buffer_;       ///< 接收缓冲区（用于粘包/拆包处理）
    QTimer      reconnectTimer_; ///< 重连定时器（单次触发，5秒间隔）
    bool        connected_ = false;  ///< 连接状态标志
    QString     host_ = "127.0.0.1"; ///< 服务端主机（本地回环）
    quint16     port_ = 9527;        ///< 服务端端口
    QString     serverVersion_;      ///< 服务端版本字符串
    int         reqCounter_ = 0;     ///< 请求计数器（用于生成唯一 req{id}）
};

} // namespace chengfeng
