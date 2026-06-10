// ===================================================================
// data_tools_service.cpp — 数据工具服务实现
// ===================================================================
//
// 实现质量检查、数据统计、汇总库刷新、合约状态查询四项核心功能。
// 内部调用 dt 命名空间的纯 C++ 代码（DbReader、QualityChecker、Reporter）。
//
// refreshQualityDb 的设计：
//   遍历所有品种目录下的 .db 文件，提取合约元数据（上市日、退市日、
//   日线/分钟线行数和时间范围），批量写入 manager.db 的 contract_status 表。
//   支持 50 条/批的事务提交以控制内存。
//
// ===================================================================

#include "data_tools_service.h"
#include "core/reporter.h"
#include "check/quality_check.h"
#include "cf/data/market_reader.h"
#include "cf/time/bjtime.h"

#include <sqlite3.h>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include "spdlog/spdlog.h"

namespace chengfeng {

// ── 构造 ──────────────────────────────────────────────────────

DataToolsService::DataToolsService(const QString& dataDir, QObject* parent)
    : QObject(parent)
    , dataDir_(dataDir)
{
    spdlog::info("DataToolsService: 初始化, 数据目录: {}", dataDir_.toStdString());
}

// ═══════════════════════════════════════════════════════════════
//  质量检查
// ═══════════════════════════════════════════════════════════════

QJsonObject DataToolsService::runQualityCheck(const QString& dir)
{
    emit checkStarted();

    QString targetDir = dir.isEmpty() ? dataDir_ : dir;

    // ── 配置质检任务 ──
    dt::TaskConfig config;
    config.inputDir    = targetDir.toStdString();
    config.recursive     = true;       // 递归子目录
    config.threadCount  = 1;          // 单线程（Qt 事件循环内运行）

    emit checkProgress("scanning", QString("扫描目录: %1").arg(targetDir));

    dt::QualityChecker checker(config);
    QJsonObject result;

    try {
        auto reports = checker.checkDirectory(config.inputDir);

        if (reports.empty()) {
            emit checkProgress("done", "未找到数据库文件");
            result["ok"]     = false;
            result["total"]  = 0;
            result["passed"] = 0;
            result["failed"] = 0;
            result["detail"] = QString("目录 %1 中未找到 .db 文件").arg(targetDir);
            emit checkFinished(result);
            return result;
        }

        // ── 统计汇总 ──
        int total          = static_cast<int>(reports.size());
        int passed         = 0;
        int totalIssueCount = 0;
        int totalDailyCount = 0;
        int totalMin1Count  = 0;

        QJsonArray items;
        for (const auto& rpt : reports) {
            if (rpt.isOk) passed++;
            totalIssueCount += static_cast<int>(rpt.issues.size());
            totalDailyCount += rpt.dailyCount;
            totalMin1Count  += rpt.min1Count;
            items.append(qualityReportToJson(rpt));
        }

        int failed = total - passed;

        // ── 构建结果 JSON ──
        result["ok"]           = (failed == 0);
        result["total"]        = total;
        result["passed"]       = passed;
        result["failed"]       = failed;
        result["total_issues"] = totalIssueCount;
        result["total_daily"]  = totalDailyCount;
        result["total_min1"]   = totalMin1Count;
        result["items"]        = items;

        QString summary = QString("质检完成: %1 数据库, %2 通过, %3 有问题, %4 个问题")
                              .arg(total).arg(passed).arg(failed).arg(totalIssueCount);
        result["detail"] = summary;

        emit checkProgress("done", summary);
    } catch (const std::exception& e) {
        result["ok"]     = false;
        result["total"]  = 0;
        result["passed"] = 0;
        result["failed"] = 0;
        result["detail"] = QString("质检异常: %1").arg(e.what());
        emit checkError(QString::fromUtf8(e.what()));
    }

    emit checkFinished(result);
    return result;
}

// ── QualityReport → JSON 转换 ────────────────────────────────

QJsonObject DataToolsService::qualityReportToJson(const dt::QualityReport& rpt) const
{
    QJsonObject obj;
    obj["path"]         = QString::fromStdString(rpt.path);
    obj["is_ok"]        = rpt.isOk;
    obj["daily_count"]  = rpt.dailyCount;
    obj["min1_count"]   = rpt.min1Count;
    obj["daily_start"]  = static_cast<qint64>(rpt.dailyStart);
    obj["daily_end"]    = static_cast<qint64>(rpt.dailyEnd);
    obj["min1_start"]   = static_cast<qint64>(rpt.min1Start);
    obj["min1_end"]     = static_cast<qint64>(rpt.min1End);
    obj["issue_count"]  = static_cast<int>(rpt.issues.size());

    // 问题明细列表
    QJsonArray issues;
    for (const auto& issue : rpt.issues) {
        QJsonObject iss;
        iss["type"]     = QString::fromUtf8(dt::issueTypeName(issue.type));
        iss["table"]    = QString::fromStdString(issue.table);
        iss["datetime"] = static_cast<qint64>(issue.datetime);
        iss["detail"]   = QString::fromStdString(issue.detail);
        issues.append(iss);
    }
    obj["issues"] = issues;

    return obj;
}

// ═══════════════════════════════════════════════════════════════
//  数据统计
// ═══════════════════════════════════════════════════════════════

QJsonObject DataToolsService::getDataStats(const QString& dir)
{
    QString targetDir = dir.isEmpty() ? dataDir_ : dir;

    int     totalContracts  = 0;
    qint64  totalDailyRows  = 0;
    qint64  totalMin1Rows   = 0;
    QString earliestDate, latestDate;
    QJsonArray varieties;

    // 递归扫描目录，累积统计
    scanDirectory(targetDir, totalContracts, totalDailyRows, totalMin1Rows,
                  earliestDate, latestDate, varieties);

    QJsonObject result;
    result["ok"]               = true;
    result["total_contracts"]  = totalContracts;
    result["total_daily_rows"] = totalDailyRows;
    result["total_min1_rows"]  = totalMin1Rows;
    result["earliest_date"]    = earliestDate;
    result["latest_date"]      = latestDate;
    result["varieties"]        = varieties;

    QString summary = QString("统计完成: %1 品种, %2 合约, %3 日线, %4 分钟线")
                          .arg(varieties.size()).arg(totalContracts)
                          .arg(totalDailyRows).arg(totalMin1Rows);
    result["detail"] = summary;

    return result;
}

// ── 目录扫描（递归统计） ────────────────────────────────────

void DataToolsService::scanDirectory(const QString& dir, int& totalContracts,
                                      qint64& totalDailyRows, qint64& totalMin1Rows,
                                      QString& earliestDate, QString& latestDate,
                                      QJsonArray& varieties) const
{
    QDir topDir(dir);
    if (!topDir.exists()) return;

    // 遍历品种目录（每个品种是一个子目录，如 fu/, ma/, sc/ ...）
    for (const auto& entry : topDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                QDir::Name)) {
        QString varietyPath = topDir.absoluteFilePath(entry);
        QDir    vd(varietyPath);

        QJsonObject varietyObj;
        varietyObj["code"] = entry;  // 品种代码（如 "fu", "ma"）

        int     vContracts = 0;
        qint64  vDaily     = 0;
        qint64  vMin1      = 0;
        QString vEarliest, vLatest;

        // 扫描合约 .db 文件（如 FU2605.db）
        QStringList dbs = vd.entryList({"*.db"}, QDir::Files, QDir::Name);
        for (const auto& dbFile : dbs) {
            QString dbPath = vd.absoluteFilePath(dbFile);
            try {
                cf::data::MarketReader reader(dbPath.toStdString());
                if (!reader.isOpen()) continue;

                vContracts++;
                int dailyCount = static_cast<int>(reader.rowCount("daily"));
                int min1Count  = static_cast<int>(reader.rowCount("min1"));
                vDaily += dailyCount;
                vMin1  += min1Count;

                // 获取日线数据的时间范围（datetime 为真 UTC 毫秒，按北京时区取日期）
                int64_t dMin = reader.minDatetime("daily");
                int64_t dMax = reader.maxDatetime("daily");

                if (dMin > 0) {
                    QString d = QString::fromStdString(cf::time::formatBeijing(dMin, "%Y-%m-%d"));
                    if (vEarliest.isEmpty() || d < vEarliest) vEarliest = d;
                }
                if (dMax > 0) {
                    QString d = QString::fromStdString(cf::time::formatBeijing(dMax, "%Y-%m-%d"));
                    if (vLatest.isEmpty() || d > vLatest) vLatest = d;
                }
            } catch (const std::exception& e) {
                spdlog::warn("数据统计: 无法读取 {}: {}",
                             dbPath.toStdString(), e.what());
            }
        }

        varietyObj["contracts"]   = vContracts;
        varietyObj["daily_rows"]  = vDaily;
        varietyObj["min1_rows"]   = vMin1;
        varietyObj["earliest"]    = vEarliest.isEmpty() ? "-" : vEarliest;
        varietyObj["latest"]      = vLatest.isEmpty() ? "-" : vLatest;

        // 简单状态判断
        if (vContracts == 0) {
            varietyObj["status"] = "无合约";
        } else if (vDaily == 0 && vMin1 == 0) {
            varietyObj["status"] = "空数据";
        } else {
            varietyObj["status"] = "正常";
        }

        varieties.append(varietyObj);

        // 累加到全局统计
        totalContracts += vContracts;
        totalDailyRows += vDaily;
        totalMin1Rows  += vMin1;
        if (!vEarliest.isEmpty() &&
            (earliestDate.isEmpty() || vEarliest < earliestDate))
            earliestDate = vEarliest;
        if (!vLatest.isEmpty() &&
            (latestDate.isEmpty() || vLatest > latestDate))
            latestDate = vLatest;
    }
}

// ═══════════════════════════════════════════════════════════════
//  刷新质量汇总库（manager.db）
// ═══════════════════════════════════════════════════════════════
//
// 遍历所有品种目录的 .db 文件，提取合约元数据，批量写入 manager.db。
//
// contract_status 表结构：
//   variety, contract, variety_name, list_date, delist_date,
//   daily_count, daily_start, daily_end, min1_count, min1_start, min1_end,
//   updated_at（自动填充当前时间）

void DataToolsService::refreshQualityDb(const QString& dataDir) {
    spdlog::info("refreshQualityDb: 开始扫描...");

    // ── 目标汇总库路径 ──
    QString qdbPath = dataDir + "/../../data/manager.db";
    {
        QFileInfo fi(qdbPath);
        qdbPath = fi.absoluteFilePath();
    }

    // 打开汇总库
    sqlite3* qdb = nullptr;
    if (sqlite3_open(qdbPath.toUtf8().constData(), &qdb) != SQLITE_OK) {
        spdlog::warn("refreshQualityDb: 无法打开汇总库 {}",
                     qdbPath.toStdString());
        sqlite3_close(qdb);  // 打开失败时句柄仍被分配，必须关闭以免泄漏
        return;
    }

    // ── 确保 contract_status 表存在 ──
    const char* createSql =
        "CREATE TABLE IF NOT EXISTS contract_status ("
        "  variety      TEXT NOT NULL,"
        "  contract     TEXT NOT NULL,"
        "  variety_name TEXT,"
        "  list_date    TEXT,"       // 上市日期
        "  delist_date  TEXT,"       // 退市日期
        "  daily_count  INTEGER DEFAULT 0,"
        "  daily_start  TEXT,"
        "  daily_end    TEXT,"
        "  min1_count   INTEGER DEFAULT 0,"
        "  min1_start   TEXT,"
        "  min1_end     TEXT,"
        "  updated_at   TEXT,"       // 最后更新时间
        "  PRIMARY KEY (variety, contract)"  // 品种+合约唯一
        ")";
    sqlite3_exec(qdb, createSql, nullptr, nullptr, nullptr);

    // ── 品种名映射 ──
    // 将英文品种代码映射为中文名称（硬编码，当前覆盖 12 个品种）
    static QMap<QString, QString> vNames = {
        {"fu","燃料油"},{"ma","甲醇"},{"sc","原油"},{"rb","螺纹钢"},
        {"hc","热卷"},{"bu","沥青"},{"ao","氧化铝"},{"cf","棉花"},
        {"sa","纯碱"},{"fg","玻璃"},{"c","玉米"},{"pp","聚丙烯"}
    };

    // 开始事务（批量写入）
    sqlite3_exec(qdb, "BEGIN TRANSACTION", nullptr, nullptr, nullptr);

    const char* insertSql =
        "INSERT OR REPLACE INTO contract_status "
        "(variety, contract, variety_name, list_date, delist_date, "
        " daily_count, daily_start, daily_end, min1_count, min1_start, "
        " min1_end, updated_at) "
        "VALUES (?,?,?,?,?,?,?,?,?,?,?,datetime('now','localtime'))";

    // 遍历品种目录
    QDir topDir(dataDir);
    int totalContracts = 0;
    int batchCount     = 0;

    for (const auto& entry : topDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                                QDir::Name)) {
        QString varietyName = vNames.value(entry, entry);  // 查中文名，没有则用代码
        QDir    vd(topDir.absoluteFilePath(entry));

        QStringList dbs = vd.entryList({"*.db"}, QDir::Files, QDir::Name);
        for (const auto& dbFile : dbs) {
            QString contract = QFileInfo(dbFile).baseName();  // "FU2605"
            QString dbPath   = vd.absoluteFilePath(dbFile);

            // 以只读方式打开合约数据库
            sqlite3* cdb = nullptr;
            if (sqlite3_open_v2(dbPath.toUtf8().constData(), &cdb,
                                SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX,
                                nullptr) != SQLITE_OK) {
                sqlite3_close(cdb);  // 失败句柄仍需关闭（循环内, 否则逐个泄漏）
                continue;  // 打不开则跳过
            }

            // ── 读取合约元数据 ──
            QString listDate, delistDate;
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(cdb,
                    "SELECT key, value FROM contract_info",
                    -1, &stmt, nullptr) == SQLITE_OK) {
                while (sqlite3_step(stmt) == SQLITE_ROW) {
                    QString key = QString::fromUtf8(
                        reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
                    QString val = QString::fromUtf8(
                        reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
                    if (key == "list_date")        listDate = val;
                    else if (key == "delist_date") delistDate = val;
                }
                sqlite3_finalize(stmt);
            }

            // ── 日线统计 ──
            int     dailyCount = 0;
            QString dailyStart, dailyEnd;
            stmt = nullptr;
            if (sqlite3_prepare_v2(cdb,
                    "SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM daily",
                    -1, &stmt, nullptr) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    dailyCount = sqlite3_column_int(stmt, 0);
                    auto readTxt = [stmt](int col) {
                        auto* t = reinterpret_cast<const char*>(
                            sqlite3_column_text(stmt, col));
                        return t ? QString::fromUtf8(t) : QString();
                    };
                    dailyStart = readTxt(1);
                    dailyEnd   = readTxt(2);
                }
                sqlite3_finalize(stmt);
            }

            // ── 分钟线统计 ──
            int     min1Count = 0;
            QString min1Start, min1End;
            stmt = nullptr;
            if (sqlite3_prepare_v2(cdb,
                    "SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1",
                    -1, &stmt, nullptr) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    min1Count = sqlite3_column_int(stmt, 0);
                    auto readTxt = [stmt](int col) {
                        auto* t = reinterpret_cast<const char*>(
                            sqlite3_column_text(stmt, col));
                        return t ? QString::fromUtf8(t) : QString();
                    };
                    min1Start = readTxt(1);
                    min1End   = readTxt(2);
                }
                sqlite3_finalize(stmt);
            }

            sqlite3_close(cdb);

            // ── 写入汇总库 ──
            sqlite3_stmt* istmt = nullptr;
            sqlite3_prepare_v2(qdb, insertSql, -1, &istmt, nullptr);
            sqlite3_bind_text(istmt, 1,  entry.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 2,  contract.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 3,  varietyName.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 4,  listDate.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 5,  delistDate.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(istmt,  6,  dailyCount);
            sqlite3_bind_text(istmt, 7,  dailyStart.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 8,  dailyEnd.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_int(istmt,  9,  min1Count);
            sqlite3_bind_text(istmt, 10, min1Start.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_bind_text(istmt, 11, min1End.toUtf8().constData(),
                              -1, SQLITE_TRANSIENT);
            sqlite3_step(istmt);
            sqlite3_finalize(istmt);

            totalContracts++;
            batchCount++;

            // ── 每 50 个合约提交一次事务 ──
            // 避免单次事务过大导致内存膨胀或长时间锁表
            if (batchCount >= 50) {
                sqlite3_exec(qdb, "COMMIT", nullptr, nullptr, nullptr);
                sqlite3_exec(qdb, "BEGIN TRANSACTION", nullptr, nullptr, nullptr);
                batchCount = 0;
            }
        }
    }

    // 提交最后一批
    sqlite3_exec(qdb, "COMMIT", nullptr, nullptr, nullptr);
    sqlite3_close(qdb);

    spdlog::info("refreshQualityDb: 完成, 共写入 {} 个合约", totalContracts);
}

// ═══════════════════════════════════════════════════════════════
//  查询合约状态
// ═══════════════════════════════════════════════════════════════

QJsonObject DataToolsService::queryContractStatus(const QString& dataDir,
    const QString& variety, bool onlyProblems)
{
    QJsonObject result;

    // 确定汇总库路径
    QString qdbPath = dataDir + "/../../data/manager.db";
    {
        QFileInfo fi(qdbPath);
        qdbPath = fi.absoluteFilePath();
    }

    // 只读模式打开
    sqlite3* qdb = nullptr;
    if (sqlite3_open_v2(qdbPath.toUtf8().constData(), &qdb,
                        SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX,
                        nullptr) != SQLITE_OK) {
        sqlite3_close(qdb);  // 打开失败时句柄仍被分配，必须关闭以免泄漏
        result["ok"]     = false;
        result["total"]  = 0;
        result["detail"] = QStringLiteral("无法打开汇总库: %1").arg(qdbPath);
        return result;
    }

    // ── 构建查询 SQL ──
    QString sql = "SELECT variety, contract, variety_name, list_date, delist_date, "
                  "daily_count, daily_start, daily_end, min1_count, min1_start, "
                  "min1_end, updated_at FROM contract_status";

    QStringList conditions;
    if (!variety.isEmpty()) {
        conditions << QString("variety = '%1'").arg(variety);
    }
    if (onlyProblems) {
        // 异常判断：分钟线为空或数据量不足（少于 2 万根）
        conditions << "(min1_count = 0 OR min1_count < 20000)";
    }
    if (!conditions.isEmpty()) {
        sql += " WHERE " + conditions.join(" AND ");
    }
    sql += " ORDER BY variety, contract";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(qdb, sql.toUtf8().constData(), -1,
                           &stmt, nullptr) != SQLITE_OK) {
        sqlite3_close(qdb);
        result["ok"]     = false;
        result["total"]  = 0;
        result["detail"] = QStringLiteral("查询失败");
        return result;
    }

    // ── 遍历结果 ──
    QJsonArray items;
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        QJsonObject item;
        auto readTxt = [stmt](int col) -> QString {
            auto* t = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
            return t ? QString::fromUtf8(t) : QString();
        };
        item["variety"]      = readTxt(0);
        item["contract"]     = readTxt(1);
        item["variety_name"] = readTxt(2);
        item["list_date"]    = readTxt(3);
        item["delist_date"]  = readTxt(4);
        item["daily_count"]  = sqlite3_column_int(stmt, 5);
        item["daily_start"]  = readTxt(6);
        item["daily_end"]    = readTxt(7);
        item["min1_count"]   = sqlite3_column_int(stmt, 8);
        item["min1_start"]   = readTxt(9);
        item["min1_end"]     = readTxt(10);
        item["updated_at"]   = readTxt(11);
        items.append(item);
    }
    sqlite3_finalize(stmt);
    sqlite3_close(qdb);

    result["ok"]     = true;
    result["total"]  = items.size();
    result["items"]  = items;
    result["detail"] = QStringLiteral("查询完成: %1 个合约").arg(items.size());

    return result;
}

} // namespace chengfeng
