// ==== macd_storage.h - MACD 计算结果持久化缓存（头文件） =======================================
//
// 模块职责:
//   将 MACD 指标的计算结果持久化到独立的 SQLite 缓存数据库中，
//   支持跨会话复用计算结果，避免重复计算。
//
// 设计原则:
//   1. 计算结果缓存 — MACD 计算（尤其是长周期）耗时较大，缓存可显著加速二次打开
//   2. 参数化缓存键 — 以 (ts_code, timeframe, fast/slow/signal period) 为唯一键
//   3. 事务写入 — 批量保存使用事务包裹，大幅提升写入速度
//   4. WAL 模式 — 使用 Write-Ahead Logging，支持并发读写
//   5. 跨线程可见 — WAL checkpoint 确保写入对其他 SQLite 连接立即可见
//
// 存储结构:
//   数据库: macd_results 表（自定义路径，默认与应用程序同目录）
//   唯一约束: UNIQUE(ts_code, timeframe, datetime, fast_period, slow_period, signal_period)
//
// 增量计算支持:
//   通过 lastCachedTime() 获取已缓存数据的最新时间，计算仅需覆盖
//   缓存时间之后的新增数据，实现增量更新
//
// 依赖:
//   - sqlite3 (SQLite amalgamation)
//   - spdlog (日志)
//
// 架构位置:
//   client/src/core/ — 核心数据层，被 MACD 计算面板使用
//
// ========================================================================================

#pragma once

#include <QString>
#include <QVector>
#include <QDateTime>

// ── MACD 行数据结构 ─────────────────────────────────────────────────

/// MACD 单行计算结果 — 对应数据面板表格的一行
///
/// 每条记录包含一根 K 线的 MACD 全套计算值。
/// signal 字段标识该位置的金叉/死叉信号。
struct MacdRow {
    QDateTime datetime;   ///< K线时间戳（日线/周线仅日期，分钟线含时分）
    double    close   = 0; ///< 收盘价（引用值，便于表格显示）
    double    dif     = 0; ///< DIF = EMA(close, fast) - EMA(close, slow)
    double    dea     = 0; ///< DEA = EMA(DIF, signal_period)
    double    macd    = 0; ///< MACD 柱 = 2 × (DIF - DEA)
    int       signal  = 0; ///< 信号类型: 1=金叉(DIF上穿DEA), -1=死叉(DIF下穿DEA), 0=无信号
};

// ── MACD 缓存存储类 ─────────────────────────────────────────────────

/// MacdStorage — MACD 计算结果持久化到 SQLite
///
/// 使用独立的 SQLite 数据库（与合约数据分离）存储 MACD 计算结果。
/// 实现增量计算的核心支持: 通过 lastCachedTime 确定已缓存范围。
///
/// 使用方式:
///   MacdStorage storage("/path/to/macd_cache.db");
///   storage.init();  // 建表、启动 WAL
///
///   // 保存
///   storage.saveResults(tsCode, variety, timeframe, fast, slow, sig, rows);
///
///   // 加载（带缓存命中检查）
///   if (storage.hasResults(...)) {
///       auto rows = storage.loadResults(...);
///       // 增量计算: 从 lastCachedTime 之后开始
///       auto lastTime = storage.lastCachedTime(...);
///   }
///
/// 线程安全: 通过 sqlite3 WAL 模式提供有限的跨连接读取，
///           但单个 MacdStorage 实例自身非线程安全
class MacdStorage {
public:
    /// 构造 — 设置数据库路径（不立即创建/打开）
    /// @param dbPath SQLite 缓存数据库完整路径
    explicit MacdStorage(const QString& dbPath);

    /// 析构 — 关闭数据库连接
    ~MacdStorage();

    /// 初始化数据库 — 创建目录、打开连接、建表、启用 WAL
    /// @return true 表示初始化成功
    /// @note 必须在其他方法之前调用
    bool init();

    // ── 数据操作 ──────────────────────────────────────────────

    /// 批量保存 MACD 计算结果（事务写入）
    ///
    /// 使用 BEGIN TRANSACTION ... COMMIT 包裹批量插入，
    /// 性能远优于逐行提交。插入完成后执行 WAL checkpoint
    /// 确保数据对其他连接可见。
    ///
    /// @param tsCode       TQSDK 合约代码（如 "SHFE.fu2305"）
    /// @param variety      品种短码
    /// @param timeframe    周期标识（"日线"/"周线"/"1分钟"等）
    /// @param fastPeriod   EMA 快线周期（典型值 12）
    /// @param slowPeriod   EMA 慢线周期（典型值 26）
    /// @param signalPeriod 信号线周期（典型值 9）
    /// @param rows         计算结果行列表
    /// @return true 表示事务提交成功
    bool saveResults(const QString& tsCode, const QString& variety,
                     const QString& timeframe, int fastPeriod,
                     int slowPeriod, int signalPeriod,
                     const QVector<MacdRow>& rows);

    /// 加载已缓存的 MACD 结果
    /// @return 按时间升序排列的结果行，未找到返回空向量
    QVector<MacdRow> loadResults(const QString& tsCode, const QString& timeframe,
                                  int fastPeriod, int slowPeriod, int signalPeriod);

    /// 检查是否已有缓存数据
    /// @return true 表示至少存在一行缓存结果
    bool hasResults(const QString& tsCode, const QString& timeframe,
                    int fastPeriod, int slowPeriod, int signalPeriod);

    /// 获取已缓存数据的最新时间戳（用于增量计算）
    /// @return 最新 datetime，无缓存时返回未初始化 QDateTime
    QDateTime lastCachedTime(const QString& tsCode, const QString& timeframe,
                              int fastPeriod, int slowPeriod, int signalPeriod);

    // ── 维护操作 ──────────────────────────────────────────────

    /// 强制执行 WAL checkpoint（被动模式）
    ///
    /// 在不阻塞读写的前提下尽可能多地同步 WAL 日志到主数据库文件。
    /// 确保从其他 SQLite 连接可以立即读取到最新写入的数据。
    void checkpoint();

    /// 删除指定条件的缓存结果
    ///
    /// 使用场景: 当用户更改 MACD 参数或数据源更新后，需要强制重新计算。
    /// 删除后 hasResults() 将返回 false，触发全量重新计算。
    ///
    /// @return true 表示删除成功
    bool deleteResults(const QString& tsCode, const QString& timeframe,
                       int fastPeriod, int slowPeriod, int signalPeriod);

private:
    // PIMPL: 隐藏 SQLite3 实现细节
    struct Impl;
    Impl* d;
};

// 注册 MacdRow 为 Qt 元类型（支持信号槽传递）
Q_DECLARE_METATYPE(MacdRow)
