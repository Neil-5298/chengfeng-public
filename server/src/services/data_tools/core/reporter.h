// ===================================================================
// reporter.h — 报告生成器（质检结果 → JSON/文本）
// ===================================================================
//
// 将质检结果输出为人类可读或程序可解析的格式。
// 手写 JSON 序列化，不依赖任何第三方 JSON 库。
//
// 输出格式：
//   - JSON：结构化报告，适合程序解析和存储
//   - Summary：终端友好的彩色摘要，适合人类快速浏览
//   - File：写入磁盘文件
//
// ===================================================================

#pragma once

#include "types.h"
#include <string>
#include <vector>

namespace dt {

/// 质检报告生成器
///
/// 所有方法均为静态方法（无状态），可并发调用。
class Reporter {
public:
    /// 单份报告 → JSON 字符串（格式化，带缩进）
    static std::string toJson(const QualityReport& report);

    /// 批量报告 → JSON 数组字符串
    /// 末尾自动追加摘要注释行
    static std::string toJson(const std::vector<QualityReport>& reports);

    /// 单份报告 → 终端友好的摘要（✅/❌ + 统计信息）
    static std::string toSummary(const QualityReport& report);

    /// 批量报告 → 终端友好的汇总摘要
    /// 输出：总数/通过/失败 + 每个失败报告的详情
    static std::string toSummary(const std::vector<QualityReport>& reports);

    /// 写内容到文件
    /// @param path    输出文件路径
    /// @param content 文件内容
    /// @return true 表示写入成功
    static bool writeFile(const std::string& path, const std::string& content);
};

} // namespace dt
