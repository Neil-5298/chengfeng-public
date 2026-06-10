// ===================================================================
// types.h — 数据工具模块核心数据结构定义
// ===================================================================
//
// 所有数据工具模块（db_reader / reporter / quality_check）共享的类型系统。
//
// 设计原则:
//   - 值语义（POD/trivial），方便拷贝和传递，适合多线程
//   - 时间统一为北京时间 Unix timestamp（秒），避免时区歧义
//   - 与 SQLite 表结构对齐（daily/min1 字段命名一致）
//   - 向后兼容：新增字段只追加，不删除
//
// 命名空间：dt（data-tools 缩写）
// 编译单元：header-only（无 .cpp 依赖），可被其他模块直接 include
//
// ===================================================================

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace dt {

// ── 质检结果 ──────────────────────────────────────────────────

/// 问题严重程度分级
///
/// INFO 级别通常不影响回测（节假日跳空等正常现象）
/// WARN 级别需要关注但可接受（价格异常可能是极端行情）
/// ERROR 级别表示数据损坏（重复行、缺失时段）
enum class IssueType {
    NONE = 0,
    INFO_NULL,          ///< 空值（低成交量时段正常现象）
    INFO_DATE_GAP,      ///< 日期跳空（节假日，正常）
    WARN_PRICE_ANOMALY, ///< 价格异常（high<low 或 OHLC 不一致，需关注）
    WARN_VOLUME_SPIKE,  ///< 成交量异常（超过均值 + 5σ，需关注）
    ERROR_DUPLICATE,    ///< 重复行（同一时间戳多行，数据损坏）
    ERROR_MISSING,      ///< 缺失时段（交易时间内无数据）
};

/// 单条质量问题记录
struct QualityIssue {
    IssueType   type     = IssueType::NONE;  ///< 问题类型
    int64_t     datetime = 0;                ///< 问题位置的时间戳
    std::string table;                       ///< 哪个表（daily / min1）
    std::string detail;                      ///< 人类可读的描述
};

/// 单个数据库的质检报告
struct QualityReport {
    std::string path;                       ///< 数据库文件路径
    int         dailyCount = 0;            ///< 日线数据行数
    int         min1Count  = 0;            ///< 分钟线数据行数
    int64_t     dailyStart = 0;            ///< 日线起始时间戳
    int64_t     dailyEnd   = 0;            ///< 日线结束时间戳
    int64_t     min1Start  = 0;            ///< 分钟线起始时间戳
    int64_t     min1End    = 0;            ///< 分钟线结束时间戳
    std::vector<QualityIssue> issues;       ///< 问题列表
    bool        isOk = true;               ///< 整体是否通过（无 ERROR 级别问题）
};

// ── 批量任务配置 ──────────────────────────────────────────────

/// 质检任务的运行参数
struct TaskConfig {
    std::string inputDir;               ///< 输入目录（品种或合约）
    std::string outputFile;             ///< 输出报告路径（JSON，可选）
    bool        recursive  = true;       ///< 是否递归扫描子目录
    bool        fix         = false;     ///< 是否自动修复（预留，当前未实现）
    int         threadCount = 4;        ///< 并发线程数
    int         dateGapThreshold = 5;  ///< 日期跳空阈值（天），超过此值才报告
};

// ── 工具函数 ──────────────────────────────────────────────────

/// IssueType → 字符串名称（用于 JSON 输出）
inline const char* issueTypeName(IssueType t) {
    switch (t) {
        case IssueType::INFO_NULL:          return "INFO_NULL";
        case IssueType::INFO_DATE_GAP:      return "INFO_DATE_GAP";
        case IssueType::WARN_PRICE_ANOMALY: return "WARN_PRICE_ANOMALY";
        case IssueType::WARN_VOLUME_SPIKE:  return "WARN_VOLUME_SPIKE";
        case IssueType::ERROR_DUPLICATE:    return "ERROR_DUPLICATE";
        case IssueType::ERROR_MISSING:      return "ERROR_MISSING";
        default:                            return "UNKNOWN";
    }
}

/// 判断是否为错误级别（非 INFO 级别，即 WARN 或 ERROR）
inline bool isErrorLevel(IssueType t) {
    return t >= IssueType::WARN_PRICE_ANOMALY;
}

} // namespace dt
