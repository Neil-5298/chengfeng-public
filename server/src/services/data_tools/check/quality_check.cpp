// ===================================================================
// quality_check.cpp — 数据质量检查实现
// ===================================================================
//
// 实现 5 项数据质量检查（NULL / 价格异常 / 日期跳空 / 重复 / 成交量峰值）。
// 第 6 项（交易时段缺失）已声明但尚未实现（作为预留项）。
//
// 检查策略：
//   - 所有检查基于 K 线流式读取，内存友好
//   - 成交量峰值检查需要两遍扫描（第一遍算均值/标准差，第二遍找峰值）
//   - 日期跳空排除周末（通过 isWeekend() 过滤）
//
// ===================================================================

#include "quality_check.h"
#include "cf/time/bjtime.h"
#include <cmath>
#include <algorithm>
#include <numeric>
#include <sstream>
#include <set>
#include <filesystem>

namespace dt {

namespace fs = std::filesystem;

// ── 构造 ──────────────────────────────────────────────────────

QualityChecker::QualityChecker(const TaskConfig& config)
    : config_(config) {}

// ═══════════════════════════════════════════════════════════════
//  主入口：检查单个数据库
// ═══════════════════════════════════════════════════════════════

QualityReport QualityChecker::check(const std::string& dbPath) {
    QualityReport report;
    report.path = dbPath;

    try {
        cf::data::MarketReader reader(dbPath);
        if (!reader.isOpen()) {
            report.isOk = false;
            report.issues.push_back({
                IssueType::NONE, 0, "",
                "无法打开数据库: " + dbPath
            });
            return report;
        }

        // 读取基础统计信息（行数、时间范围）
        report.dailyCount = static_cast<int>(reader.rowCount("daily"));
        report.min1Count  = static_cast<int>(reader.rowCount("min1"));
        report.dailyStart = reader.minDatetime("daily");
        report.dailyEnd   = reader.maxDatetime("daily");
        report.min1Start  = reader.minDatetime("min1");
        report.min1End    = reader.maxDatetime("min1");

        // ── 执行各项检查 ──
        // 顺序无关，每项检查独立运行
        checkNullValues(reader, "daily", report);
        checkNullValues(reader, "min1",  report);
        checkPriceAnomalies(reader, "daily", report);
        checkPriceAnomalies(reader, "min1",  report);
        checkDateGaps(reader, "daily", report);
        checkDuplicates(reader, "daily", report);
        checkDuplicates(reader, "min1",  report);
        checkVolumeSpikes(reader, "daily", report);

        // ── 判定整体结果 ──
        // isOk = 无 ERROR 级别问题（WARN 和 INFO 不影响判定）
        report.isOk = true;
        for (const auto& issue : report.issues) {
            if (isErrorLevel(issue.type)) {
                report.isOk = false;
                break;
            }
        }

    } catch (const std::exception& e) {
        report.isOk = false;
        report.issues.push_back({
            IssueType::NONE, 0, "",
            std::string("异常: ") + e.what()
        });
    }

    return report;
}

// ── 目录批量检查 ──────────────────────────────────────────────

std::vector<QualityReport> QualityChecker::checkDirectory(
    const std::string& dirPath)
{
    std::vector<QualityReport> results;
    if (!fs::is_directory(dirPath)) return results;

    for (const auto& entry : fs::directory_iterator(dirPath)) {
        if (entry.is_directory() && config_.recursive) {
            // ── 递归子目录（品种目录 → 合约目录） ──
            auto sub = checkDirectory(entry.path().string());
            results.insert(results.end(), sub.begin(), sub.end());
        } else if (entry.path().extension() == ".db") {
            // ── 找到 .db 文件 → 检查 ──
            results.push_back(check(entry.path().string()));
        }
    }
    return results;
}

// ═══════════════════════════════════════════════════════════════
//  检查 1：空值 / 零值
// ═══════════════════════════════════════════════════════════════
//
// 分别检查 open / high / low / close / volume 五个字段。
// volume=0 在非交易时段是正常的，此处仅记录统计。

void QualityChecker::checkNullValues(cf::data::MarketReader& reader,
                                        const std::string& table,
                                        QualityReport& report)
{
    static const char* cols[] = {"open", "high", "low", "close", "volume"};
    for (const char* col : cols) {
        int n = reader.nullCount(table, col);
        if (n > 0) {
            std::ostringstream oss;
            oss << table << "." << col << ": " << n << " 行空值/零值";
            report.issues.push_back({
                IssueType::INFO_NULL, 0, table, oss.str()
            });
        }
    }
}

// ═══════════════════════════════════════════════════════════════
//  检查 2：价格异常
// ═══════════════════════════════════════════════════════════════
//
// 检查规则：
//   - high < low：最高价低于最低价（物理不可能）
//   - high < open 或 high < close：最高价不应低于开盘/收盘
//   - low > open 或 low > close：最低价不应高于开盘/收盘

void QualityChecker::checkPriceAnomalies(cf::data::MarketReader& reader,
                                            const std::string& table,
                                            QualityReport& report)
{
    int anomalyCount = 0;

    reader.readKlines(table, [&](const cf::data::Bar& k) -> bool {
        // 规则 1: high 必须 >= low
        if (k.high < k.low)      { anomalyCount++; return true; }
        // 规则 2: high 必须 >= open && high 必须 >= close
        if (k.high < k.open || k.high < k.close)
                                  { anomalyCount++; return true; }
        // 规则 3: low 必须 <= open && low 必须 <= close
        if (k.low > k.open || k.low > k.close)
                                  { anomalyCount++; return true; }
        return true;
    });

    if (anomalyCount > 0) {
        std::ostringstream oss;
        oss << table << ": " << anomalyCount
            << " 行价格异常 (high<low 或 OHLC 不一致)";
        report.issues.push_back({
            IssueType::WARN_PRICE_ANOMALY, 0, table, oss.str()
        });
    }
}

// ═══════════════════════════════════════════════════════════════
//  检查 3：日期跳空
// ═══════════════════════════════════════════════════════════════
//
// 仅对日线表检查。间隔超过 dateGapThreshold 天视为跳空。
// 跳过周末跳空（isWeekend 过滤）。

void QualityChecker::checkDateGaps(cf::data::MarketReader& reader,
                                      const std::string& table,
                                      QualityReport& report)
{
    int gapCount = 0;
    int64_t prevTs = 0;
    const int64_t threshold = static_cast<int64_t>(config_.dateGapThreshold)
                            * 86400 * 1000;  // 毫秒（datetime 口径见 cf::time）

    reader.readKlines(table, [&](const cf::data::Bar& k) -> bool {
        if (prevTs > 0) {
            int64_t diff = k.datetime - prevTs;
            if (table == "daily" && diff > threshold) {
                // 排除周末（周六/周日的跳空是正常的）
                if (!isWeekend(k.datetime)) gapCount++;
            }
        }
        prevTs = k.datetime;
        return true;
    });

    if (gapCount > 0) {
        std::ostringstream oss;
        oss << table << ": " << gapCount << " 处日期跳空 (大于 "
            << config_.dateGapThreshold << " 天)";
        report.issues.push_back({
            IssueType::INFO_DATE_GAP, 0, table, oss.str()
        });
    }
}

// ═══════════════════════════════════════════════════════════════
//  检查 4：重复行
// ═══════════════════════════════════════════════════════════════
//
// 使用 std::set 去重，同一时间戳出现第二次即为重复。
// 重复行通常是数据导入脚本的错误所致，属于 ERROR 级别。

void QualityChecker::checkDuplicates(cf::data::MarketReader& reader,
                                       const std::string& table,
                                       QualityReport& report)
{
    std::set<int64_t> seen;
    int dupCount = 0;

    reader.readKlines(table, [&](const cf::data::Bar& k) -> bool {
        // insert().second == false → 该时间戳已存在 → 重复
        if (!seen.insert(k.datetime).second) dupCount++;
        return true;
    });

    if (dupCount > 0) {
        std::ostringstream oss;
        oss << table << ": " << dupCount << " 行重复时间戳";
        report.issues.push_back({
            IssueType::ERROR_DUPLICATE, 0, table, oss.str()
        });
    }
}

// ═══════════════════════════════════════════════════════════════
//  检查 5：成交量异常峰值
// ═══════════════════════════════════════════════════════════════
//
// 算法：
//   1. 第一遍扫描：收集所有成交量值 → 计算均值 μ 和标准差 σ
//   2. 第二遍扫描：标记 volume > μ + 5σ 的行
//   3. 5σ 阈值：极高的置信度，避免误报（正态分布下概率约 3×10^-7）
//
// 仅对日线表检查（分钟线成交量波动大，5σ 阈值不适用）。

void QualityChecker::checkVolumeSpikes(cf::data::MarketReader& reader,
                                          const std::string& table,
                                          QualityReport& report)
{
    // ── 第一遍：计算均值和标准差 ──
    std::vector<double> volumes;
    reader.readKlines(table, [&](const cf::data::Bar& k) -> bool {
        if (k.volume > 0) volumes.push_back(k.volume);
        return true;
    });

    // 样本太少无法计算有效的统计数据
    if (volumes.size() < 10) return;

    double mean = std::accumulate(volumes.begin(), volumes.end(), 0.0)
                  / volumes.size();
    double sqSum = std::inner_product(volumes.begin(), volumes.end(),
                                        volumes.begin(), 0.0);
    double variance = sqSum / volumes.size() - mean * mean;  // E[X²] - E[X]²
    double stddev   = std::sqrt(std::max(0.0, variance));     // 避免舍入误差导致的负值

    // ── 第二遍：找峰值 ──
    int spikeCount = 0;
    reader.readKlines(table, [&](const cf::data::Bar& k) -> bool {
        if (k.volume > mean + 5 * stddev) spikeCount++;
        return true;
    });

    if (spikeCount > 0) {
        std::ostringstream oss;
        oss << table << ": " << spikeCount
            << " 行成交量异常 (均值=" << static_cast<int>(mean)
            << " stddev=" << static_cast<int>(stddev) << ")";
        report.issues.push_back({
            IssueType::WARN_VOLUME_SPIKE, 0, table, oss.str()
        });
    }
}

// ── 周末判断 ──────────────────────────────────────────────────

bool QualityChecker::isWeekend(int64_t ts) const {
    // 按北京时区取星期（0=周日 … 6=周六）
    const int wday = cf::time::beijingWeekday(ts);
    return wday == 0 || wday == 6;
}

} // namespace dt
