// ==== market_scan_task.h ========================================================
// 模块: 视图层 — 合约行情快照 并行扫描任务 + 快照数据结构
//
// 自 contract_info_dialog.h 抽出:
//   - MarketSnapshot: 单个合约的完整行情快照 (扫描结果元素)
//   - MarketScanTask: QRunnable 并行扫描任务, 批量读取 .db 文件行情
//
// 由 ContractInfoDialog 调度执行 (QThreadPool)。

#pragma once

#include <QRunnable>
#include <QStringList>
#include <QVector>
#include <QMutex>
#include <QAtomicInt>
#include <QMap>
#include <QString>

// ── 行情快照数据结构 ──────────────────────────────────────────

/// @struct MarketSnapshot
/// @brief 单个合约的完整行情快照
///
/// 字段来源:
///   行情字段  ← daily 表最后 2 行 (最新 + 昨收)
///   元数据    ← contract_info 表 (multiplier, delist_date, exchange)
///   计算字段  ← 收盘价 × 持仓 × 乘数 / 1e8 (沉淀资金)
struct MarketSnapshot {
    // ── 标识字段 ──
    QString contract;        ///< 合约代码 (如 "FU2605")
    QString variety;         ///< 品种代码 (如 "fu")
    QString name;            ///< 合约显示名 (如 "燃料油2605")

    // ── 行情字段 ──
    double latest     = 0;   ///< 最新价 (收盘价)
    double change     = 0;   ///< 涨跌 (最新 - 昨收)
    double volume     = 0;   ///< 成交量 (手)
    double changePct  = 0;   ///< 涨跌百分比
    double dayOi      = 0;   ///< 日持仓
    double openOi     = 0;   ///< 总持仓量
    double open       = 0;   ///< 开盘价
    double preSettle  = 0;   ///< 昨结算 (= 昨收)
    double preClose   = 0;   ///< 昨收盘价
    double fund       = 0;   ///< 沉淀资金 (亿元) = openOi × latest × multiplier / 1e8
    double high       = 0;   ///< 最高价
    double low        = 0;   ///< 最低价

    // ── 元数据 ──
    QString latestDate;      ///< 最新行情日期 (yyyy-MM-dd)
    QString preDate;         ///< 昨收行情日期
    int     multiplier = 1;  ///< 合约乘数 (默认 1 吨/手)
    QString delistDate;      ///< 退市日期
    QString exchange;        ///< 交易所代码 (INE/SHFE/DCE/CZCE)
    QString tradingHours;    ///< 交易时间段描述
    QString tradingStatus;   ///< 交易状态 ("交易中"/"休市"/"已退市")
    bool    hasData    = false;   ///< daily 表至少有 1 行数据
    bool    hasPreData = false;   ///< daily 表至少有 2 行 (昨收有效)
};

// ── 并行扫描任务 ──────────────────────────────────────────────

/// @class MarketScanTask
/// @brief QRunnable 并行扫描任务 — 批量读取 .db 文件的行情数据
///
/// 每个任务负责一个批次的 .db 文件:
///   1. 遍历批次内每个文件, 打开 SQLite (只读 + NOMUTEX)
///   2. 执行 SQL: daily 表最后 2 行 (ORDER BY datetime DESC LIMIT 2)
///   3. 执行 SQL: contract_info 表 key/value 对
///   4. 计算衍生字段: 沉淀资金、涨跌、交易状态
///   5. 加锁写入共享 results 向量, 原子递增进度计数器
///
/// 线程安全:
///   - results_ 写入受 QMutex 保护
///   - progress_ 使用 QAtomicInt (fetchAndAddRelaxed)
///   - cancelled_ 使用 QAtomicInt (loadAcquire)
class MarketScanTask : public QRunnable {
public:
    /// @param dbFiles   本批次的数据库文件路径列表
    /// @param results   共享的结果向量 (全局, 受 mutex 保护)
    /// @param mutex     保护 results 的互斥锁
    /// @param progress  进度计数器 (原子操作)
    /// @param cancelled 取消标志 (原子操作)
    /// @param names     品种名映射表 (fu→燃料油, 等)
    MarketScanTask(const QStringList& dbFiles,
                   QVector<MarketSnapshot>* results,
                   QMutex* mutex,
                   QAtomicInt* progress,
                   QAtomicInt* cancelled,
                   const QMap<QString, QString>& names)
        : dbFiles_(dbFiles), results_(results), mutex_(mutex),
          progress_(progress), cancelled_(cancelled), names_(names)
    {
        setAutoDelete(true);  // 执行完毕后自动释放
    }

    void run() override;  ///< 核心扫描逻辑

private:
    QStringList dbFiles_;                   ///< 本批次文件列表
    QVector<MarketSnapshot>* results_;      ///< 共享结果 (非拥有)
    QMutex* mutex_;                         ///< 结果互斥锁 (非拥有)
    QAtomicInt* progress_;                  ///< 进度计数器 (非拥有)
    QAtomicInt* cancelled_;                 ///< 取消标志 (非拥有)
    QMap<QString, QString> names_;          ///< 品种名映射 (副本)
};
