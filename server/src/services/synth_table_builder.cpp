// ===================================================================
// synth_table_builder.cpp — 预合成分钟表构建器实现
// ===================================================================
//
// 从 min1 表合成 3/5/15/30/60 分钟 K 线。
// 纯 C++ 实现，使用 sqlite3 C API，无 Python 依赖。
//
// 替换了早期的 Python 脚本（server/scripts/build_synth_tables.py），
// C++ 版本的性能是 Python 的 3-5 倍。
//
// ===================================================================

#include "synth_table_builder.h"
#include <sqlite3.h>
#include <QFileInfo>
#include <QDir>
#include "spdlog/spdlog.h"
#include <cstring>

SynthTableBuilder::SynthTableBuilder(QObject* parent)
    : QObject(parent)
{
}

// ═══════════════════════════════════════════════════════════════
//  synthesize — 时间桶聚合算法
// ═══════════════════════════════════════════════════════════════
//
// 算法步骤：
//   1. 遍历 min1 行序列
//   2. 计算每行的桶键：bucketKey = floor(minuteOfDay / periodMinutes) * periodMinutes
//   3. 同一桶内的行：更新 high/low/close/volume
//   4. 新桶开始：保存上一个桶的结果，开始新桶
//   5. 循环结束：保存最后一个桶
//
// 时间复杂度：O(n)，单次遍历

QVector<SynthTableBuilder::Bar> SynthTableBuilder::synthesize(
    const QVector<Bar>& min1, int periodMinutes)
{
    QVector<Bar> result;
    if (min1.isEmpty()) return result;

    // ── 桶状态变量 ──
    QDateTime bucketStart;
    double bucketOpen   = 0.0;
    double bucketHigh   = -1e300;  // 负极小值 → 任何值都更大
    double bucketLow    =  1e300;  // 正极大值 → 任何值都更小
    double bucketClose  = 0.0;
    double bucketVolume = 0.0;
    double bucketOi     = 0.0;
    bool   bucketHasData = false;

    for (const auto& row : min1) {
        // ── 解析时间 ──
        QDateTime dt = QDateTime::fromString(row.datetime, "yyyy-MM-dd HH:mm:ss");
        if (!dt.isValid()) continue;

        // ── 计算桶键（按分钟数向下对齐） ──
        // 例：periodMinutes=5，09:03 → 09:00，09:07 → 09:05
        int minuteOfDay = dt.time().hour() * 60 + dt.time().minute();
        int bucketKey   = (minuteOfDay / periodMinutes) * periodMinutes;
        int bucketHour  = bucketKey / 60;
        int bucketMin   = bucketKey % 60;
        QDateTime bucketDt(dt.date(), QTime(bucketHour, bucketMin, 0));

        if (!bucketHasData) {
            // 第一个桶：初始化
            bucketStart  = bucketDt;
            bucketOpen   = row.open;
            bucketHigh   = row.high;
            bucketLow    = row.low;
            bucketClose  = row.close;
            bucketVolume = row.volume;
            bucketOi     = row.openOi;
            bucketHasData = true;
        } else if (bucketDt == bucketStart) {
            // ── 同一桶内：更新聚合值 ──
            bucketHigh   = qMax(bucketHigh, row.high);
            bucketLow    = qMin(bucketLow,  row.low);
            bucketClose  = row.close;       // 收盘价始终取最新值
            bucketVolume += row.volume;     // 成交量累加
            bucketOi     = row.openOi;      // 持仓量取最新值
        } else {
            // ── 新桶开始：先保存上一个桶的结果 ──
            Bar bar;
            bar.datetime = bucketStart.toString("yyyy-MM-dd HH:mm:ss");
            bar.open     = bucketOpen;
            bar.high     = bucketHigh;
            bar.low      = bucketLow;
            bar.close    = bucketClose;
            bar.volume   = bucketVolume;
            bar.openOi   = bucketOi;
            result.append(bar);

            // 初始化新桶
            bucketStart  = bucketDt;
            bucketOpen   = row.open;
            bucketHigh   = row.high;
            bucketLow    = row.low;
            bucketClose  = row.close;
            bucketVolume = row.volume;
            bucketOi     = row.openOi;
        }
    }

    // ── 保存最后一个桶 ──
    if (bucketHasData) {
        Bar bar;
        bar.datetime = bucketStart.toString("yyyy-MM-dd HH:mm:ss");
        bar.open     = bucketOpen;
        bar.high     = bucketHigh;
        bar.low      = bucketLow;
        bar.close    = bucketClose;
        bar.volume   = bucketVolume;
        bar.openOi   = bucketOi;
        result.append(bar);
    }

    return result;
}

// ── buildTable: 为单个数据库的单个周期表构建 ──────────────────
//
// 支持两种模式：
//   1. 全量构建：表不存在时从 min1 全部读取 → 合成 → CREATE TABLE → INSERT
//   2. 增量更新：表已存在时检查 lastSynthDt vs lastMin1Dt
//      → 仅合成增量部分 → DELETE 旧行 → INSERT 新行

int SynthTableBuilder::buildTable(void* dbPtr, const QString& tableName, int periodMinutes)
{
    sqlite3* db = static_cast<sqlite3*>(dbPtr);
    if (!db) return 0;

    char* errMsg = nullptr;

    // ── 检查表是否存在 ──
    bool exists = false;
    {
        const char* checkSql =
            "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name=?";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, checkSql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, tableName.toUtf8().constData(), -1, SQLITE_STATIC);
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                exists = (sqlite3_column_int(stmt, 0) > 0);
            }
            sqlite3_finalize(stmt);
        }
    }

    QVector<Bar> bars;

    if (!exists) {
        // =====================================================
        //  全量构建（新表）
        // =====================================================

        QVector<Bar> min1Rows;
        const char* readSql =
            "SELECT datetime, open, high, low, close, volume, open_oi "
            "FROM min1 ORDER BY datetime";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, readSql, -1, &stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                Bar b;
                const char* dtText = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
                if (dtText) b.datetime = QString::fromUtf8(dtText);
                b.open    = sqlite3_column_double(stmt, 1);
                b.high    = sqlite3_column_double(stmt, 2);
                b.low     = sqlite3_column_double(stmt, 3);
                b.close   = sqlite3_column_double(stmt, 4);
                b.volume  = sqlite3_column_double(stmt, 5);
                b.openOi  = sqlite3_column_double(stmt, 6);
                min1Rows.append(b);
            }
            sqlite3_finalize(stmt);
        }

        bars = synthesize(min1Rows, periodMinutes);
        if (bars.isEmpty()) return 0;

        // 创建表（字段与 min1 完全一致）
        QString createSql = QString(
            "CREATE TABLE \"%1\" ("
            "\"datetime\" TIMESTAMP, "
            "\"open\" REAL, "
            "\"high\" REAL, "
            "\"low\" REAL, "
            "\"close\" REAL, "
            "\"volume\" REAL, "
            "\"open_oi\" REAL)"
        ).arg(tableName);
        sqlite3_exec(db, createSql.toUtf8().constData(), nullptr, nullptr, &errMsg);

        // 创建 datetime 索引（加速时间范围查询）
        QString indexSql = QString(
            "CREATE INDEX IF NOT EXISTS \"idx_%1_dt\" ON \"%1\"(\"datetime\")"
        ).arg(tableName);
        sqlite3_exec(db, indexSql.toUtf8().constData(), nullptr, nullptr, &errMsg);

    } else {
        // =====================================================
        //  增量更新（已有表）
        // =====================================================

        // ── 获取合成表最后时间 ──
        QDateTime lastSynthDt;
        {
            QString maxSql = QString("SELECT MAX(datetime) FROM \"%1\"").arg(tableName);
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db, maxSql.toUtf8().constData(), -1,
                                   &stmt, nullptr) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    const char* text = reinterpret_cast<const char*>(
                        sqlite3_column_text(stmt, 0));
                    if (text) {
                        lastSynthDt = QDateTime::fromString(
                            QString::fromUtf8(text), "yyyy-MM-dd HH:mm:ss");
                    }
                }
                sqlite3_finalize(stmt);
            }
        }

        // ── 获取 min1 最后时间 ──
        QDateTime lastMin1Dt;
        {
            const char* maxSql = "SELECT MAX(datetime) FROM min1";
            sqlite3_stmt* stmt = nullptr;
            if (sqlite3_prepare_v2(db, maxSql, -1, &stmt, nullptr) == SQLITE_OK) {
                if (sqlite3_step(stmt) == SQLITE_ROW) {
                    const char* text = reinterpret_cast<const char*>(
                        sqlite3_column_text(stmt, 0));
                    if (text) {
                        lastMin1Dt = QDateTime::fromString(
                            QString::fromUtf8(text), "yyyy-MM-dd HH:mm:ss");
                    }
                }
                sqlite3_finalize(stmt);
            }
        }

        // 已是最新，无需更新
        if (!lastSynthDt.isValid() || !lastMin1Dt.isValid()) return 0;
        if (lastSynthDt >= lastMin1Dt) return 0;

        // ── lookback：向前多取一段，确保桶边界对齐 ──
        // 例如从 lastSynthDt=09:55 往前取 5 分钟 → 09:50
        // 这样 09:50-09:54 的 min1 数据会被重新合成，与旧表无缝衔接
        QDateTime lookbackDt  = lastSynthDt.addSecs(-periodMinutes * 60);
        QString   lookbackStr = lookbackDt.toString("yyyy-MM-dd HH:mm:ss");

        // ── 读取增量 min1 ──
        QVector<Bar> min1Rows;
        const char* readSql =
            "SELECT datetime, open, high, low, close, volume, open_oi "
            "FROM min1 WHERE datetime >= ? ORDER BY datetime";
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, readSql, -1, &stmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(stmt, 1, lookbackStr.toUtf8().constData(),
                              -1, SQLITE_STATIC);
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                Bar b;
                const char* dtText = reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 0));
                if (dtText) b.datetime = QString::fromUtf8(dtText);
                b.open    = sqlite3_column_double(stmt, 1);
                b.high    = sqlite3_column_double(stmt, 2);
                b.low     = sqlite3_column_double(stmt, 3);
                b.close   = sqlite3_column_double(stmt, 4);
                b.volume  = sqlite3_column_double(stmt, 5);
                b.openOi  = sqlite3_column_double(stmt, 6);
                min1Rows.append(b);
            }
            sqlite3_finalize(stmt);
        }

        if (min1Rows.isEmpty()) return 0;

        bars = synthesize(min1Rows, periodMinutes);
        if (bars.isEmpty()) return 0;

        // ── 删除旧表中与新 bar 重叠的行 ──
        QString firstNewDt = bars.first().datetime;
        QString deleteSql  = QString("DELETE FROM \"%1\" WHERE datetime >= ?").arg(tableName);
        sqlite3_stmt* delStmt = nullptr;
        if (sqlite3_prepare_v2(db, deleteSql.toUtf8().constData(), -1,
                               &delStmt, nullptr) == SQLITE_OK) {
            sqlite3_bind_text(delStmt, 1, firstNewDt.toUtf8().constData(),
                              -1, SQLITE_STATIC);
            sqlite3_step(delStmt);
            sqlite3_finalize(delStmt);
        }
    }

    // ── 批量 INSERT（事务包裹，提升性能） ──
    sqlite3_exec(db, "BEGIN TRANSACTION", nullptr, nullptr, &errMsg);

    QString insertSql = QString(
        "INSERT INTO \"%1\" (datetime, open, high, low, close, volume, open_oi) "
        "VALUES (?, ?, ?, ?, ?, ?, ?)"
    ).arg(tableName);

    sqlite3_stmt* insertStmt = nullptr;
    int rc = sqlite3_prepare_v2(db, insertSql.toUtf8().constData(), -1,
                                &insertStmt, nullptr);
    if (rc != SQLITE_OK) {
        sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr);
        return 0;
    }

    for (const auto& bar : bars) {
        sqlite3_bind_text(insertStmt, 1, bar.datetime.toUtf8().constData(),
                          -1, SQLITE_STATIC);
        sqlite3_bind_double(insertStmt, 2, bar.open);
        sqlite3_bind_double(insertStmt, 3, bar.high);
        sqlite3_bind_double(insertStmt, 4, bar.low);
        sqlite3_bind_double(insertStmt, 5, bar.close);
        sqlite3_bind_double(insertStmt, 6, bar.volume);
        sqlite3_bind_double(insertStmt, 7, bar.openOi);
        sqlite3_step(insertStmt);
        sqlite3_reset(insertStmt);  // 重置绑定以便复用
    }
    sqlite3_finalize(insertStmt);
    sqlite3_exec(db, "COMMIT", nullptr, nullptr, &errMsg);

    // ── 更新 contract_info 元数据 ──
    // 记录 count / start / end，方便后续查询
    {
        // count
        QString countSql = QString("SELECT COUNT(*) FROM \"%1\"").arg(tableName);
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, countSql.toUtf8().constData(), -1,
                               &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                int cnt = sqlite3_column_int(stmt, 0);
                QString upsertSql = QString(
                    "INSERT OR REPLACE INTO contract_info (key, value) "
                    "VALUES ('%1_count', '%2')"
                ).arg(tableName).arg(cnt);
                sqlite3_exec(db, upsertSql.toUtf8().constData(),
                             nullptr, nullptr, nullptr);
            }
            sqlite3_finalize(stmt);
        }

        // start (最小 datetime)
        QString minSql = QString("SELECT MIN(datetime) FROM \"%1\"").arg(tableName);
        stmt = nullptr;
        if (sqlite3_prepare_v2(db, minSql.toUtf8().constData(), -1,
                               &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                const char* text = reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 0));
                if (text) {
                    QString upsertSql = QString(
                        "INSERT OR REPLACE INTO contract_info (key, value) "
                        "VALUES ('%1_start', '%2')"
                    ).arg(tableName).arg(QString::fromUtf8(text));
                    sqlite3_exec(db, upsertSql.toUtf8().constData(),
                                 nullptr, nullptr, nullptr);
                }
            }
            sqlite3_finalize(stmt);
        }

        // end (最大 datetime)
        QString maxSql = QString("SELECT MAX(datetime) FROM \"%1\"").arg(tableName);
        stmt = nullptr;
        if (sqlite3_prepare_v2(db, maxSql.toUtf8().constData(), -1,
                               &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                const char* text = reinterpret_cast<const char*>(
                    sqlite3_column_text(stmt, 0));
                if (text) {
                    QString upsertSql = QString(
                        "INSERT OR REPLACE INTO contract_info (key, value) "
                        "VALUES ('%1_end', '%2')"
                    ).arg(tableName).arg(QString::fromUtf8(text));
                    sqlite3_exec(db, upsertSql.toUtf8().constData(),
                                 nullptr, nullptr, nullptr);
                }
            }
            sqlite3_finalize(stmt);
        }
    }

    return 1;
}

// ── buildForDb: 为单个数据库构建所有合成周期表 ──────────────

int SynthTableBuilder::buildForDb(const QString& dbPath)
{
    // 以读写模式打开数据库
    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db,
        SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        spdlog::warn("SynthTableBuilder: 无法打开数据库 {}", dbPath.toStdString());
        if (db) sqlite3_close(db);
        return 0;
    }

    // ── 性能优化 ──
    // WAL 日志模式 + 关闭同步 → 大幅提升写入速度
    sqlite3_exec(db, "PRAGMA journal_mode=WAL", nullptr, nullptr, nullptr);
    sqlite3_exec(db, "PRAGMA synchronous=OFF", nullptr, nullptr, nullptr);

    // 检查 min1 表是否有数据
    int min1Count = 0;
    {
        sqlite3_stmt* stmt = nullptr;
        if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM min1", -1,
                               &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                min1Count = sqlite3_column_int(stmt, 0);
            }
            sqlite3_finalize(stmt);
        }
    }

    if (min1Count == 0) {
        sqlite3_close(db);
        return 0;  // 无 min1 数据，跳过
    }

    // 为每个周期构建表
    int built = 0;
    for (const auto& period : periods_) {
        int ret = buildTable(db, period.tableName, period.minutes);
        if (ret > 0) built++;
    }

    sqlite3_close(db);
    return built;
}

// ── buildForVariety: 为品种目录的所有合约构建 ───────────────

int SynthTableBuilder::buildForVariety(const QString& varietyDir)
{
    QDir dir(varietyDir);
    if (!dir.exists()) {
        spdlog::warn("SynthTableBuilder: 品种目录不存在 {}", varietyDir.toStdString());
        return 0;
    }

    // 列出所有 .db 文件
    QStringList dbs = dir.entryList({"*.db"}, QDir::Files, QDir::Name);
    if (dbs.isEmpty()) return 0;

    int totalBuilt = 0;
    for (const auto& dbFile : dbs) {
        QString dbPath = dir.filePath(dbFile);
        int built = buildForDb(dbPath);
        if (built > 0) {
            totalBuilt += built;
            emit contractDone(dbFile, built);
        }
    }
    return totalBuilt;
}

// ── buildAll: 为所有品种构建 ─────────────────────────────────

int SynthTableBuilder::buildAll(const QString& contractsDir)
{
    QDir root(contractsDir);
    if (!root.exists()) {
        spdlog::warn("SynthTableBuilder: contracts 目录不存在 {}",
                     contractsDir.toStdString());
        return 0;
    }

    // 列出所有品种子目录（如 fu/, ma/, sc/ ...）
    QStringList varieties = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot,
                                            QDir::Name);

    int totalTables   = 0;
    int contractCount = 0;

    emit progress("start", QString("开始构建预合成表，共 %1 个品种").arg(varieties.size()));

    for (const auto& variety : varieties) {
        QString vdir  = root.filePath(variety);
        int     built = buildForVariety(vdir);
        if (built > 0) {
            totalTables += built;
            contractCount++;
        }
    }

    emit allDone(contractCount, totalTables);
    emit progress("done", QString("预合成表构建完成: %1 合约, %2 表")
                             .arg(contractCount).arg(totalTables));

    return totalTables;
}
