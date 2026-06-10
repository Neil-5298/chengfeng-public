// ===================================================================
// protocol.h — 服务端-客户端通信协议（JSON over TCP）
// ===================================================================
//
// 消息格式：
//   {"type":"<命令类型>", "id":"<消息ID>", "data":{...}}\n
//
// 命令/响应类型速查表：
//   ┌────────────────────────┬──────────────────────────────────┐
//   │ 命令                    │ 说明                             │
//   ├────────────────────────┼──────────────────────────────────┤
//   │ sync_now               │ 立即触发一轮数据同步              │
//   │ get_status             │ 查询服务运行状态                  │
//   │ backfill               │ 回补指定品种数据（预留）          │
//   │ scan_new               │ 扫描新合约（预留）                │
//   │ server_shutdown        │ 优雅关闭服务端                    │
//   │ quality_check          │ 执行数据质量检查                  │
//   │ data_stats             │ 获取数据统计概览                  │
//   │ refresh_quality_db     │ 刷新质量汇总库 (manager.db)       │
//   │ query_contract_status  │ 查询合约状态                      │
//   │ build_synth_tables     │ 构建/更新预合成分钟表              │
//   ├────────────────────────┼──────────────────────────────────┤
//   │ status                 │ 状态响应                          │
//   │ sync_progress          │ 同步进度推送                      │
//   │ log                    │ 实时日志推送                      │
//   │ result                 │ 指令结果                          │
//   └────────────────────────┴──────────────────────────────────┘
//
// ===================================================================

// 消息封包/解包见 common 的 cf/net/json_message.h；本文件只定义领域命令词表。

#pragma once

#include <QString>

namespace chengfeng {
namespace protocol {

// ── 命令类型 ──────────────────────────────────────────────────

namespace cmd {
    /// 立即触发数据同步（日线 + 分钟线增量拉取）
    inline const QString SYNC_NOW   = "sync_now";

    /// 查询服务运行状态（运行时间、最后同步时间、合约数等）
    inline const QString GET_STATUS = "get_status";

    /// 回补指定品种历史数据（预留，当前使用 Python 脚本手动回补）
    inline const QString BACKFILL   = "backfill";

    /// 扫描新增合约（预留，当前使用 Python 脚本手动扫描）
    inline const QString SCAN_NEW   = "scan_new";

    /// 优雅关闭服务端（确保 daemon 和所有连接正常清理）
    inline const QString SERVER_SHUTDOWN = "server_shutdown";

    /// 执行数据质量检查（空值、价格异常、跳空、重复、成交量峰值）
    inline const QString QUALITY_CHECK      = "quality_check";

    /// 获取全部合约的数据统计（品种、合约数、行数、时间范围）
    inline const QString DATA_STATS         = "data_stats";

    /// 刷新质量汇总库 manager.db（遍历所有合约 .db 提取元数据）
    inline const QString REFRESH_QUALITY_DB = "refresh_quality_db";

    /// 查询 contract_status 表（支持按品种 / 仅异常过滤）
    inline const QString QUERY_CONTRACT_STATUS = "query_contract_status";

    /// 构建预合成分钟表（min3/min5/min15/min30/min60）
    inline const QString BUILD_SYNTH_TABLES = "build_synth_tables";
}

// ── 响应类型 ──────────────────────────────────────────────────

namespace resp {
    /// 状态信息响应（对应 get_status）
    inline const QString STATUS   = "status";

    /// 同步进度推送（阶段 + 详情，实时流式推送到客户端）
    inline const QString PROGRESS = "sync_progress";

    /// 实时日志推送（info / warn / error 级别）
    inline const QString LOG      = "log";

    /// 命令执行结果（ok + detail / error 字段）
    inline const QString RESULT   = "result";
}

} // namespace protocol
} // namespace chengfeng
