// ===================================================================
// cf/net/json_message.h — JSON-over-TCP 消息封包 / 解包
// ===================================================================
//
// 乘风系统各服务（server / backtest）共享的通信底座。
//
// 线协议：以 '\n' 为消息边界的紧凑 JSON：
//   {"type":"<类型>","id":"<消息ID>","data":{...}}\n
//
// 本头文件只负责**封包/解包**，与具体命令词表无关；
// 各服务在自身的 protocol.h 中定义领域命令常量（cmd/resp）。
//
// ===================================================================

#pragma once

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>

namespace cf::net {

/// 将消息字段序列化为一帧字节（末尾自动追加 '\n' 分隔符）。
///
/// @param type 消息类型（来自各服务 protocol::cmd / protocol::resp 常量）
/// @param id   消息 ID，用于请求/响应关联
/// @param data JSON 数据体，空对象时不写入 "data" 字段
/// @return     紧凑格式 JSON + '\n'
inline QByteArray buildMessage(const QString& type, const QString& id,
                               const QJsonObject& data = {}) {
    QJsonObject msg;
    msg["type"] = type;
    msg["id"]   = id;
    if (!data.isEmpty()) msg["data"] = data;
    // 紧凑格式：无缩进空格，减小网络传输量
    return QJsonDocument(msg).toJson(QJsonDocument::Compact) + "\n";
}

/// 从单帧原始字节解析 JSON 消息（调用方需已剥离末尾 '\n'）。
///
/// @param bytes 单条消息的原始字节
/// @return      解析后的 JSON 对象；解析失败返回空对象
inline QJsonObject parseMessage(const QByteArray& bytes) {
    return QJsonDocument::fromJson(bytes).object();
}

} // namespace cf::net
