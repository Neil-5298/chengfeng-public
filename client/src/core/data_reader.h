// ==== data_reader.h - SQLite K线数据读取器（头文件） ==========================================
//
// 模块职责:
//   提供统一的 SQLite K线数据读取接口，抽象 SQLite 底层细节。
//   支持日线（daily）、1分钟线（min1）及自定义周期表的读取。
//
// 设计原则:
//   1. PIMPL 惯用法（Impl* d）— 将 sqlite3* 句柄等平台依赖隐藏在实现层
//   2. 只读访问 — 以 SQLITE_OPEN_READONLY 打开，保护原始数据
//   3. 参数化查询 — 针对 since（时间过滤）使用预编译绑定参数防注入
//
// 数据结构:
//   KLineData     — 单根 K 线的 7 项 OHLCV + 持仓量数据
//   ContractInfo  — 合约元信息（从 contract_info 表读取）
//
// 表结构约定:
//   daily 表: datetime, open, high, low, close, volume, open_oi
//   min1  表: 同上（1分钟粒度）
//   contract_info 表: key-value 键值对（ts_code, symbol, exchange, name...）
//
// 依赖:
//   - sqlite3 (SQLite amalgamation)
//   - spdlog (日志)
//
// 架构位置:
//   client/src/core/ — 核心数据层，被 K线视图、指标计算器等模块使用
//
// ========================================================================================

#pragma once

#include <QString>
#include <QVector>
#include <QDateTime>
#include <QVariantMap>

// ── K 线数据结构 ───────────────────────────────────────────────────

/// 单根 K 线的完整数据
///
/// 包含 OHLCV 五项价格成交量数据及开盘持仓量，
/// 适用于日线、分钟线等各级别周期。
struct KLineData {
    QDateTime datetime;  ///< K线时间戳（日线不含时分秒）
    double    open   = 0; ///< 开盘价
    double    high   = 0; ///< 最高价
    double    low    = 0; ///< 最低价
    double    close  = 0; ///< 收盘价
    double    volume = 0; ///< 成交量
    double    openOi = 0; ///< 开盘持仓量 (Open Interest)
};

// ── 合约元信息结构 ─────────────────────────────────────────────────

/// 合约元信息 — 从 SQLite contract_info 表读取
///
/// 包含合约标识、乘数、最小变动价位、数据范围等完整元数据。
/// 用于显示合约信息面板、计算合约价值等。
struct ContractInfo {
    QString tsCode;       ///< TQSDK 合约代码（如 "SHFE.fu2305"）
    QString symbol;       ///< 交易代码（如 "fu2305"）
    QString exchange;     ///< 交易所（如 "SHFE"）
    QString name;         ///< 合约中文名
    QString listDate;     ///< 上市日期（yyyyMMdd 格式）
    QString delistDate;   ///< 退市日期（yyyyMMdd 格式）

    int     multiplier   = 1;   ///< 合约乘数（如螺纹钢=10吨/手）
    double  priceTick    = 1.0; ///< 最小变动价位

    // ── 数据统计（由数据采集阶段写入）──────────────────────
    int     dailyCount   = 0;   ///< 日线数据条数
    int     min1Count    = 0;   ///< 分钟数据条数
    QString dailyStart;         ///< 日线最早日期
    QString dailyEnd;           ///< 日线最晚日期
    QString min1Start;          ///< 分钟线最早时间
    QString min1End;            ///< 分钟线最晚时间
};

// ── 数据读取器类 ───────────────────────────────────────────────────

/// DataReader — SQLite K线数据读取器
///
/// 封装对单个合约 SQLite 数据库的只读访问。支持日线、1分钟线
/// 及任意周期表的读取，并提供统计和元数据查询。
///
/// 使用方式:
///   DataReader reader("/path/to/fu2305.db");
///   if (reader.isOpen()) {
///       auto daily = reader.readDaily();      // 读取全部日线
///       auto min1  = reader.readMin1(500);    // 读取最近500根1分钟线
///       auto info  = reader.readContractInfo(); // 读取合约元信息
///   }
///
/// 线程安全: 非线程安全，不要跨线程共享同一个 DataReader 实例
///
/// 生命周期: 构造打开数据库，析构关闭 — RAII 风格
class DataReader {
public:
    /// 构造并打开指定路径的 SQLite 合约数据库
    /// @param dbPath SQLite 数据库文件路径
    explicit DataReader(const QString& dbPath);

    /// 析构 — 自动关闭数据库连接
    ~DataReader();

    /// 检查数据库是否成功打开
    /// @return true 表示数据库连接有效
    bool isOpen() const;

    // ── 元数据 ───────────────────────────────────────────────

    /// 读取合约元信息
    /// @return ContractInfo 结构体，数据库未打开时返回空结构体
    ContractInfo readContractInfo();

    // ── K线数据读取 ──────────────────────────────────────────

    /// 读取日线数据（全部或最近 N 条）
    /// @param limit 最大条数，-1（默认）表示全部
    /// @return K线数据列表（按时间升序排列）
    QVector<KLineData> readDaily(int limit = -1);

    /// 读取1分钟线数据
    /// @param limit 最大条数，-1 表示全部
    /// @return K线数据列表（按时间升序排列）
    QVector<KLineData> readMin1(int limit = -1);

    /// 读取指定表名的 K线数据
    /// @param table 表名（如 "daily"、"min1"、"min5" 等）
    /// @param limit 最大条数
    /// @return K线数据列表
    QVector<KLineData> readKline(const QString& table, int limit = -1);

    /// 读取指定时间之后的 K线（用于增量加载）
    /// @param table 表名
    /// @param since 起始时间（不含此时间点）
    /// @param limit 最大条数
    /// @return K线数据列表
    QVector<KLineData> readKlineSince(const QString& table, const QDateTime& since, int limit = -1);

    // ── 统计 ─────────────────────────────────────────────────

    /// 获取指定表的数据总行数
    /// @param table 表名
    /// @return 行数，数据库未打开时返回 0
    int rowCount(const QString& table);

private:
    // PIMPL: 隐藏 SQLite3 句柄和实现细节
    struct Impl;
    Impl* d;
};
