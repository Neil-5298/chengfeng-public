// ===================================================================
// protocol.h — 回测引擎 TCP 通信协议
// ===================================================================
//
// JSON over TCP，以 '\n' 为消息分隔符。
// 对标 chengfeng-server 的通信协议风格。
//
// 消息格式：
//   {"type":"<命令类型>", "id":"<消息ID>", "data":{...}}\n
//
// 命令/响应类型枚举：
//   ┌──────────────┬──────────────────────────────────┐
//   │ 命令          │ 说明                             │
//   ├──────────────┼──────────────────────────────────┤
//   │ run_backtest │ 启动回测（携带策略/数据参数）      │
//   │ ping         │ 健康检查 → 返回 pong              │
//   │ shutdown     │ 优雅关闭服务                      │
//   ├──────────────┼──────────────────────────────────┤
//   │ result       │ 回测结果响应                      │
//   │ pong         │ 心跳响应                          │
//   │ log          │ 服务端日志推送                    │
//   └──────────────┴──────────────────────────────────┘
//
// ===================================================================

// 消息封包/解包见 common 的 cf/net/json_message.h；本文件只定义领域命令词表。

#pragma once

#include <QString>

namespace backtest {
namespace protocol {

// ── 命令类型 ──────────────────────────────────────────────────

namespace cmd {
    /// 启动回测
    /// data 字段应包含：db, strategy, params, balance, table
    inline const QString RUN_BACKTEST = "run_backtest";

    /// 心跳检测（客户端 → 服务端）
    inline const QString PING = "ping";

    /// 优雅关闭服务端
    inline const QString SHUTDOWN = "shutdown";
}

// ── 响应类型 ──────────────────────────────────────────────────

namespace resp {
    /// 回测结果
    inline const QString RESULT = "result";

    /// 心跳响应
    inline const QString PONG = "pong";

    /// 实时日志推送（进度、警告、错误）
    inline const QString LOG = "log";
}

} // namespace protocol
} // namespace backtest
