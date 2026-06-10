// ==== market_scan_task.cpp ======================================================
// 模块: 视图层 — 合约行情快照 并行扫描任务 (实现)
//
// MarketScanTask::run — QRunnable 并行扫描核心逻辑
//
// 每个文件执行:
//   1. 打开 SQLite (只读 + NOMUTEX)
//   2. 读 daily 表 ORDER BY datetime DESC LIMIT 2
//   3. 读 contract_info 表 (multiplier, delist_date, exchange)
//   4. 计算衍生字段 + 交易状态
//   5. 加锁写入共享 results

#include "market_scan_task.h"

#include "contract_info_format.h"
#include "core/data_reader.h"
#include "sqlite3.h"

#include <QFileInfo>
#include <QDir>
#include <QDateTime>

void MarketScanTask::run() {
    int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX;

    for (const auto& dbPath : dbFiles_) {
        // 检查取消标志 (原子 load, 避免发布中值被忽略)
        if (cancelled_->loadAcquire()) break;

        QFileInfo fi(dbPath);
        QString contract = fi.baseName();     // 文件名去 .db → 合约代码
        QString variety  = fi.dir().dirName(); // 父目录名 → 品种代码

        MarketSnapshot s;
        s.contract = contract;
        s.variety  = variety;
        s.name     = names_.value(variety, variety) + contract.mid(variety.size());

        // 打开 SQLite 数据库 (只读模式)
        sqlite3* db = nullptr;
        int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db, flags, nullptr);
        if (rc != SQLITE_OK) {
            if (db) sqlite3_close(db);
            QMutexLocker lock(mutex_);
            results_->append(s);  // 即使无数据也添加空快照
            progress_->fetchAndAddRelaxed(1);
            continue;
        }

        // 性能优化: 关闭同步和日志 (只读操作, 不需要)
        sqlite3_exec(db, "PRAGMA synchronous=OFF", nullptr, nullptr, nullptr);
        sqlite3_exec(db, "PRAGMA journal_mode=OFF", nullptr, nullptr, nullptr);

        // ── 读 daily 表最后 2 行 ──
        const char* dailySql =
            "SELECT datetime, open, high, low, close, volume, open_oi "
            "FROM daily ORDER BY datetime DESC LIMIT 2";
        sqlite3_stmt* stmt = nullptr;
        int dailyCount = 0;
        KLineData row0, row1;

        if (sqlite3_prepare_v2(db, dailySql, -1, &stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW && dailyCount < 2) {
                auto readRow = [&](KLineData& k) {
                    const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
                    if (dt) k.datetime = QDateTime::fromString(
                        QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
                    k.open   = sqlite3_column_double(stmt, 1);
                    k.high   = sqlite3_column_double(stmt, 2);
                    k.low    = sqlite3_column_double(stmt, 3);
                    k.close  = sqlite3_column_double(stmt, 4);
                    k.volume = sqlite3_column_double(stmt, 5);
                    k.openOi = sqlite3_column_double(stmt, 6);
                };
                if (dailyCount == 0) readRow(row0);
                else                 readRow(row1);
                dailyCount++;
            }
            sqlite3_finalize(stmt);
        }

        // ── 读 contract_info 表 ──
        const char* infoSql = "SELECT key, value FROM contract_info";
        if (sqlite3_prepare_v2(db, infoSql, -1, &stmt, nullptr) == SQLITE_OK) {
            while (sqlite3_step(stmt) == SQLITE_ROW) {
                QString key = QString::fromUtf8(
                    reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
                QString val = QString::fromUtf8(
                    reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
                if (key == "multiplier")   s.multiplier = val.toInt();
                if (key == "delist_date")  s.delistDate = val;
                if (key == "exchange")     s.exchange   = val;
            }
            sqlite3_finalize(stmt);
        }

        sqlite3_close(db);

        if (s.multiplier <= 0) s.multiplier = 1;

        // ── 计算衍生字段 ──
        s.tradingHours  = exchangeTradingHours(s.exchange);
        s.tradingStatus = computeTradingStatus(s.delistDate, s.exchange);

        // dailyCount >= 1 → 有最新行情数据
        if (dailyCount >= 1) {
            s.hasData    = true;
            s.latestDate = row0.datetime.toString("yyyy-MM-dd");
            s.latest     = row0.close;
            s.volume     = row0.volume;
            s.dayOi      = row0.openOi;
            s.openOi     = row0.openOi;
            s.open       = row0.open;
            s.high       = row0.high;
            s.low        = row0.low;
            // 沉淀资金 (亿元) = 持仓 × 价格 × 乘数 / 1亿
            s.fund = s.openOi * s.latest * s.multiplier / 10000.0;
        }

        // dailyCount >= 2 → 有昨收数据, 可计算涨跌
        if (dailyCount >= 2) {
            s.hasPreData = true;
            s.preDate    = row1.datetime.toString("yyyy-MM-dd");
            s.preClose   = row1.close;
            s.preSettle  = row1.close;
            s.change     = s.latest - s.preClose;
            if (s.preClose > 0)
                s.changePct = (s.latest - s.preClose) / s.preClose * 100.0;
        }

        // 加锁写入共享结果
        {
            QMutexLocker lock(mutex_);
            results_->append(s);
        }
        progress_->fetchAndAddRelaxed(1);  // 原子递增进度
    }
}
