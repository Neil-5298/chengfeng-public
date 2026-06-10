// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_calc_worker.cpp
// ═══════════════════════════════════════════════════════════════
// MACD 计算工作线程实现 + MACD 计算引擎 (EMA 递推)
//
// 核心公式 (指数平滑异同移动平均线):
//   DIF  = EMA(close, fast) - EMA(close, slow)
//   DEA  = EMA(DIF, signal)                     — DIF 的 signal 周期 EMA
//   MACD = 2 × (DIF - DEA)                      — 红绿柱
// 金叉/死叉 = DIF 向上/下穿越 DEA 零线
// ═══════════════════════════════════════════════════════════════

#include "macd_calc_worker.h"

#include "../core/data_reader.h"
#include "../core/macd_storage.h"
#include "period_synthesizer.h"
#include "klinechart_global.h"

#include <QDateTime>
#include <QElapsedTimer>
#include "spdlog/spdlog.h"

// ═══════════════════════════════════════════
// MACD 计算引擎
// ═══════════════════════════════════════════

// EMA 递推公式: EMA(t) = price × k + EMA(t-1) × (1-k), k = 2/(N+1)
// 第 0 根 K 线时 EMA 初始化为收盘价
static double ema(double price, double prevEma, int period) {
    double k = 2.0 / (period + 1);
    return price * k + prevEma * (1.0 - k);
}

// 对给定 K 线序列计算 MACD 三线 (DIF/DEA/MACD柱) 及金叉/死叉信号
// @param klines  K 线序列 (正序: 最早→最新)
// @param fast    快线 EMA 周期 (如 6)
// @param slow    慢线 EMA 周期 (如 7) — 必须 > fast
// @param sig     信号线 EMA 周期 (如 4), 对 DIF 做平滑
// @return        MACD 序列, 与 klines 一一对应
static QVector<MacdRow> computeMacd(const QVector<KLineData>& klines,
                                    int fast, int slow, int sig) {
    QVector<MacdRow> result;
    if (klines.size() < slow) return result;  // 数据不足慢线周期 → 无法计算

    result.reserve(klines.size());

    double emaFast = 0, emaSlow = 0, emaDea = 0;

    for (int i = 0; i < klines.size(); ++i) {
        const auto& k = klines[i];
        MacdRow row;
        row.datetime = k.datetime;
        row.close    = k.close;

        // 递推 EMA
        if (i == 0) {
            emaFast = emaSlow = k.close;  // 首根 K 线: EMA = 收盘价
        } else {
            emaFast = ema(k.close, emaFast, fast);
            emaSlow = ema(k.close, emaSlow, slow);
        }

        row.dif = emaFast - emaSlow;

        // DEA: DIF 的 signal 周期 EMA, 从第 slow 根开始有效
        if (i == slow - 1) {
            emaDea = row.dif;  // 首值初始化
        } else if (i >= slow) {
            emaDea = ema(row.dif, emaDea, sig);
        }

        row.dea  = (i >= slow - 1) ? emaDea : 0;
        row.macd = 2.0 * (row.dif - row.dea);  // 标准系数 2

        // 金叉/死叉判断: DIF 穿越 DEA 的零线
        // signal=1 (金叉/买入), signal=-1 (死叉/卖出), signal=0 (无信号)
        if (i >= slow) {
            double prevDif = result[i - 1].dif;
            double prevDea = result[i - 1].dea;
            if (prevDif <= prevDea && row.dif > row.dea)
                row.signal = 1;   // 金叉: DIF 上穿 DEA
            else if (prevDif >= prevDea && row.dif < row.dea)
                row.signal = -1;  // 死叉: DIF 下穿 DEA
            else
                row.signal = 0;
        }

        result.append(row);
    }
    return result;
}

// ═══════════════════════════════════════════
// KLineData ↔ klc::Bar 转换 (周线合成用)
// ═══════════════════════════════════════════

// KLineData → klc::Bar (用于周线合成输入)
static QVector<klc::Bar> toBars(const QVector<KLineData>& klines) {
    QVector<klc::Bar> bars;
    bars.reserve(klines.size());
    for (const auto& k : klines) {
        klc::Bar b;
        b.datetime = k.datetime;
        b.open     = k.open;
        b.high     = k.high;
        b.low      = k.low;
        b.close    = k.close;
        b.volume   = k.volume;
        b.openOi   = k.openOi;
        bars.append(b);
    }
    return bars;
}

static QVector<KLineData> fromBars(const QVector<klc::Bar>& bars) {
    QVector<KLineData> klines;
    klines.reserve(bars.size());
    for (const auto& b : bars) {
        KLineData k;
        k.datetime = b.datetime;
        k.open     = b.open;
        k.high     = b.high;
        k.low      = b.low;
        k.close    = b.close;
        k.volume   = b.volume;
        k.openOi   = b.openOi;
        klines.append(k);
    }
    return klines;
}

// ═══════════════════════════════════════════
// worker 主流程
// ═══════════════════════════════════════════
// 遍历所有周期, 逐个读取 K 线 → 计算 MACD → 写缓存
void MacdCalcWorker::process() {
    QElapsedTimer totalTimer;
    totalTimer.start();

    // 初始化独立的 MacdStorage (子线程自己的 SQLite 连接, 避免并发冲突)
    MacdStorage storage(macdDbPath_);
    if (!storage.init()) {
        emit errorOccurred(QStringLiteral("MACD 存储初始化失败"));
        return;
    }

    int total = tfs_.size();
    for (int i = 0; i < total; ++i) {
        QElapsedTimer tfTimer;
        tfTimer.start();

        const QString& tf = tfs_[i];
        emit periodProgress(tf, i + 1, total);  // 通知主线程更新进度条

        // ── 读取 K 线数据 (支持增量) ──
        QVector<KLineData> klines;
        bool incremental = false;

        // 检查 macd.db 中是否已有相同参数的缓存
        if (storage.hasResults(tsCode_, tf, fast_, slow_, sig_)) {
            // 参数相同 → 尝试增量更新 (只读上次缓存时间之后的新 K 线)
            QDateTime lastTime = storage.lastCachedTime(tsCode_, tf, fast_, slow_, sig_);
            if (lastTime.isValid() && tf != QStringLiteral("周线")) {  // 周线由日线合成, 不做增量
                DataReader reader(dbPath_);
                if (reader.isOpen()) {
                    // 读取 > lastTime 的新 K 线 (从合约数据库)
                    QVector<KLineData> newKlines;
                    if (tf == QStringLiteral("日线")) {
                        newKlines = reader.readKlineSince("daily", lastTime);
                    } else {
                        // 分钟线表名: e.g. "1min" → 表名 "min1"
                        QString tbl = QStringLiteral("min") + tf.left(tf.length() - 3);
                        newKlines = reader.readKlineSince(tbl, lastTime);
                    }

                    if (!newKlines.isEmpty()) {
                        // 有增量数据: 加载已有缓存 K 线 + 拼接新 K 线
                        auto cached = storage.loadResults(tsCode_, tf, fast_, slow_, sig_);
                        // 已有缓存转 KLineData (只需要 close + datetime 用于 EMA 递推种子)
                        for (const auto& row : cached) {
                            KLineData k;
                            k.datetime = row.datetime;
                            k.close = row.close;
                            klines.append(k);
                        }
                        // 拼接新数据到末尾
                        klines.append(newKlines);
                        incremental = true;
                        spdlog::debug("MACD {} 增量计算(+{}行)", tf.toStdString(), newKlines.size());
                    }
                }
            }
        }

        // ── 没有增量数据 → 全量从合约数据库读取 ──
        if (klines.isEmpty()) {
            DataReader reader(dbPath_);
            if (!reader.isOpen()) {
                emit errorOccurred(QStringLiteral("❌ 无法打开数据库: ") + dbPath_);
                return;
            }
            if (tf == QStringLiteral("日线")) {
                klines = reader.readDaily();
            } else if (tf == QStringLiteral("周线")) {
                // 周线由日线合成: 使用 klinechart 库的 PeriodSynthesizer
                auto daily = reader.readDaily();
                klines = fromBars(klc::PeriodSynthesizer::weeklyFromDaily(toBars(daily)));
            } else {
                // 分钟线: 表名 "min1", "min3", "min5", "min15", "min60"
                QString tbl = QStringLiteral("min") + tf.left(tf.length() - 3);
                klines = reader.readKline(tbl);
            }
            incremental = false;
        }

        if (klines.isEmpty()) {
            spdlog::debug("MACD {} 无K线数据, 跳过", tf.toStdString());
            continue;
        }

        // ── 计算 MACD: EMA 递推, 始终对全量数据重算 (确保数值准确) ──
        QElapsedTimer compTimer;
        compTimer.start();
        auto macdData = computeMacd(klines, fast_, slow_, sig_);
        qint64 compMs = compTimer.elapsed();

        // ── 保存结果到 macd.db (INSERT OR REPLACE, 增量模式下全量替换旧缓存) ──
        QElapsedTimer saveTimer;
        saveTimer.start();
        storage.saveResults(tsCode_, variety_, tf, fast_, slow_, sig_, macdData);
        qint64 saveMs = saveTimer.elapsed();

        qint64 tfMs = tfTimer.elapsed();
        spdlog::debug("MACD {} 行数:{} 模式:{} 计算:{}ms 保存:{}ms 总计:{}ms",
                  tf.toStdString(), klines.size(), incremental ? "增量" : "全量",
                  compMs, saveMs, tfMs);
    }

    qint64 totalMs = totalTimer.elapsed();
    spdlog::debug("MACD 全周期计算完成, 总耗时:{}ms", totalMs);

    emit allDone();  // 通知主线程计算完毕
}
