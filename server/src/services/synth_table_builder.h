#pragma once
// ===================================================================
// synth_table_builder.h — 预合成分钟表构建器
// ===================================================================
//
// 从 min1 表（1分钟K线）合成更高周期的 K 线表：
//   min3, min5, min15, min30, min60
//
// 合成算法（synthesize）：
//   1. 按 periodMinutes 将 min1 行划分到时间桶（bucket）
//   2. 桶内聚合：
//      open  = 桶内第一条的 open
//      high  = max(桶内所有 high)
//      low   = min(桶内所有 low)
//      close = 桶内最后一条的 close
//      volume = sum(桶内所有 volume)
//      open_oi = 桶内最后一条的 open_oi
//   3. 时间对齐：桶的时间戳 = 整分钟边界对齐
//      例：periodMinutes=5，09:03 → bucket 09:00
//
// 增量更新逻辑（buildTable）：
//   - 表不存在 → 全量构建
//   - 表已存在 → 检查 lastSynthDt vs lastMin1Dt
//     - 已是最新 → 跳过
//     - 需要更新 → 读取增量 min1 + lookback → 合成 → DELETE+INSERT
//
// ===================================================================

#include <QObject>
#include <QString>
#include <QVector>
#include <QDateTime>

/// 预合成周期定义
struct SynthPeriod {
    QString tableName;  ///< 目标表名（min3, min5, min15, min30, min60）
    int     minutes;    ///< 合成周期（3, 5, 15, 30, 60 分钟）
};

/// 预合成分钟表构建器
///
/// 使用 sqlite3 C API 直接操作数据库（不使用 Qt SQL 模块），
/// 与 data_tools 代码风格保持一致。
class SynthTableBuilder : public QObject {
    Q_OBJECT
public:
    explicit SynthTableBuilder(QObject* parent = nullptr);

    /// 为单个合约数据库构建/更新所有合成周期表
    /// @param dbPath SQLite 数据库文件路径
    /// @return 构建的表数量（0~5）
    int buildForDb(const QString& dbPath);

    /// 为指定品种目录的所有合约构建
    /// @param varietyDir 品种目录路径（如 data/tqsdk/contracts/fu/）
    /// @return 构建的表总数
    int buildForVariety(const QString& varietyDir);

    /// 为所有品种构建（遍历 contracts/ 下所有子目录）
    /// @param contractsDir 合约根目录（如 data/tqsdk/contracts/）
    /// @return 构建的表总数
    int buildAll(const QString& contractsDir);

signals:
    /// 进度通知
    void progress(const QString& phase, const QString& detail);

    /// 单个合约完成
    void contractDone(const QString& name, int tablesBuilt);

    /// 全部完成
    void allDone(int contracts, int tables);

private:
    /// min1 内存行结构（用于合成计算）
    struct Bar {
        QString datetime;  ///< "YYYY-MM-DD HH:MM:SS" 格式
        double open, high, low, close, volume, openOi;
    };

    /// 从 min1 行序列合成指定周期的 OHLC bars
    /// @param min1          min1 数据行（必须按时间升序）
    /// @param periodMinutes 目标周期（分钟数）
    /// @return 合成后的 K 线序列
    QVector<Bar> synthesize(const QVector<Bar>& min1, int periodMinutes);

    /// 为数据库中的单个表构建（全量或增量）
    /// @param db            sqlite3* 数据库句柄
    /// @param tableName     目标表名
    /// @param periodMinutes 合成周期
    /// @return 1 表示构建成功，0 表示跳过
    int buildTable(void* db, const QString& tableName, int periodMinutes);

    /// 预合成周期列表
    QVector<SynthPeriod> periods_ = {
        {"min3", 3}, {"min5", 5}, {"min15", 15}, {"min30", 30}, {"min60", 60}
    };
};
