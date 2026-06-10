// ===================================================================
// reporter.cpp — JSON 报告生成器实现
// ===================================================================
//
// 手写 JSON 序列化，不依赖外部 JSON 库。
// 这么做的原因：
//   1. data_tools 模块需要被独立编译为命令行工具（无 Qt 依赖）
//   2. 避免引入第三方 JSON 库增加编译复杂度
//   3. 质检报告的 JSON 结构简单固定，手写足够
//
// ===================================================================

#include "reporter.h"
#include "cf/time/bjtime.h"
#include <sstream>
#include <fstream>
#include <iomanip>

namespace dt {

// ── JSON 转义 ──────────────────────────────────────────────────

/// 转义 JSON 字符串中的特殊字符（双引号、反斜杠、换行、制表符）
static std::string jsonEscape(const std::string& s) {
    std::ostringstream o;
    for (char c : s) {
        switch (c) {
            case '"':  o << "\\\""; break;  // 双引号 → \"
            case '\\': o << "\\\\"; break;  // 反斜杠 → \\
            case '\n': o << "\\n";  break;  // 换行   → \n
            case '\t': o << "\\t";  break;  // 制表   → \t
            default:   o << c;              // 普通字符直接输出
        }
    }
    return o.str();
}

/// epoch 毫秒 → 北京时间 ISO JSON 字符串（带引号 "YYYY-MM-DD HH:MM:SS"）
/// 0 值输出 "null"（表示时间戳未设置）
static std::string tsToIso(int64_t ms) {
    if (ms == 0) return "null";
    return "\"" + cf::time::formatBeijing(ms) + "\"";
}

// ── 单报告 JSON ──────────────────────────────────────────────

std::string Reporter::toJson(const QualityReport& rpt) {
    std::ostringstream j;
    j << "{\n";
    j << "  \"path\": \"" << jsonEscape(rpt.path) << "\",\n";
    j << "  \"is_ok\": " << (rpt.isOk ? "true" : "false") << ",\n";
    j << "  \"daily_count\": " << rpt.dailyCount << ",\n";
    j << "  \"min1_count\": " << rpt.min1Count << ",\n";
    j << "  \"daily_range\": [" << tsToIso(rpt.dailyStart)
      << ", " << tsToIso(rpt.dailyEnd) << "],\n";
    j << "  \"min1_range\": [" << tsToIso(rpt.min1Start)
      << ", " << tsToIso(rpt.min1End) << "],\n";
    j << "  \"issue_count\": " << rpt.issues.size() << ",\n";
    j << "  \"issues\": [\n";

    for (size_t i = 0; i < rpt.issues.size(); i++) {
        const auto& issue = rpt.issues[i];
        j << "    {\n";
        j << "      \"type\": \"" << issueTypeName(issue.type) << "\",\n";
        j << "      \"table\": \"" << issue.table << "\",\n";
        j << "      \"detail\": \"" << jsonEscape(issue.detail) << "\"\n";
        j << "    }" << (i < rpt.issues.size() - 1 ? "," : "") << "\n";
    }
    j << "  ]\n";
    j << "}";
    return j.str();
}

// ── 批量报告 JSON ──────────────────────────────────────────────

std::string Reporter::toJson(const std::vector<QualityReport>& reports) {
    std::ostringstream j;
    j << "[\n";
    for (size_t i = 0; i < reports.size(); i++) {
        j << Reporter::toJson(reports[i]);
        if (i < reports.size() - 1) j << ",";
        j << "\n";
    }
    j << "]\n";

    // 追加摘要注释（JSON 中非法但人类友好，方便 grep 快速定位）
    int ok = 0, fail = 0;
    for (const auto& r : reports) {
        if (r.isOk) ok++; else fail++;
    }
    j << "// 摘要: " << reports.size() << " 个数据库, "
      << ok << " 通过, " << fail << " 有问题\n";

    return j.str();
}

// ── 终端摘要 ──────────────────────────────────────────────────

std::string Reporter::toSummary(const QualityReport& rpt) {
    std::ostringstream s;
    // ✅ = 通过，❌ = 有问题
    s << (rpt.isOk ? "✅" : "❌") << " " << rpt.path
      << " | 日线:" << rpt.dailyCount << " 分:" << rpt.min1Count;
    if (!rpt.isOk) {
        s << " | " << rpt.issues.size() << " 个问题";
    }
    return s.str();
}

std::string Reporter::toSummary(const std::vector<QualityReport>& reports) {
    int ok = 0, total = static_cast<int>(reports.size());
    for (const auto& r : reports) if (r.isOk) ok++;

    std::ostringstream s;
    s << "\n===== 质检摘要 =====\n"
      << "数据库: " << total << "\n"
      << "通过:   " << ok << "\n"
      << "有问题: " << (total - ok) << "\n"
      << "====================\n\n";

    // 只列出有问题的报告，通过的省略
    for (const auto& r : reports) {
        if (!r.isOk) s << Reporter::toSummary(r) << "\n";
    }
    return s.str();
}

// ── 写文件 ────────────────────────────────────────────────────

bool Reporter::writeFile(const std::string& path, const std::string& content) {
    std::ofstream f(path);
    if (!f.is_open()) return false;
    f << content;
    f.close();
    return true;
}

} // namespace dt
