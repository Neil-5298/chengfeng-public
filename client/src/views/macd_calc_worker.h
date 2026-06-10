// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_calc_worker.h
// ═══════════════════════════════════════════════════════════════
// MACD 计算工作线程
//
// 在独立 QThread 中执行全周期 MACD 计算, 避免阻塞 UI。
// 支持: ① 全量计算 (首次无缓存) ② 增量计算 (参数不变, 只追加新 K 线)
// 流程: 遍历所有周期 → 读 K 线 → computeMacd() → MacdStorage::saveResults()
// ═══════════════════════════════════════════════════════════════

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

/// MACD 全周期计算工作线程 (配合 QThread::moveToThread 使用)。
class MacdCalcWorker : public QObject {
    Q_OBJECT
public:
    // @param dbPath       合约 .db 数据库路径
    // @param tsCode       合约代码
    // @param variety      品种目录名
    // @param tfs          要计算的周期列表 ("1min"~"周线")
    // @param fast/slow/sig EMA 参数
    // @param macdDbPath   macd.db 缓存数据库路径
    MacdCalcWorker(const QString& dbPath, const QString& tsCode,
                   const QString& variety,
                   const QStringList& tfs,
                   int fast, int slow, int sig,
                   const QString& macdDbPath)
        : dbPath_(dbPath), tsCode_(tsCode), variety_(variety), tfs_(tfs),
          fast_(fast), slow_(slow), sig_(sig), macdDbPath_(macdDbPath) {}

public slots:
    /// @brief 入口槽: 遍历周期列表, 逐个读取/计算/保存
    void process();

signals:
    /// @brief 每个周期计算完毕后发出 (用于更新进度条)
    void periodProgress(const QString& tf, int current, int total);
    /// @brief 全部周期计算完毕
    void allDone();
    /// @brief 发生错误 (如数据库打开失败)
    void errorOccurred(const QString& msg);

private:
    QString dbPath_, tsCode_, variety_;  // 输入参数
    QStringList tfs_;                       // 要计算的周期列表
    int fast_, slow_, sig_;               // EMA 参数
    QString macdDbPath_;                    // 缓存数据库路径
};
