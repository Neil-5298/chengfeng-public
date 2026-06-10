// ===================================================================
// data_tools_service.h — 数据工具服务（质检 + 统计 + 合约状态）
// ===================================================================
//
// 直接调用 dt 命名空间的 C++ 代码（qt-free），不通过 QProcess 调用外部脚本。
// 提供以下功能：
//   1. 质量检查（空值、价格异常、跳空、重复、成交量峰值）
//   2. 数据统计（品种、合约数、行数、时间范围）
//   3. 质量汇总库刷新（manager.db）
//   4. 合约状态查询（按品种/仅异常过滤）
//
// ===================================================================

#pragma once

#include <QObject>
#include <QString>
#include <QJsonObject>
#include "core/types.h"

namespace chengfeng {

/// 数据工具服务
///
/// 封装 dt 命名空间的底层 C++ 代码，提供 Qt 信号/槽接口。
/// 所有方法都是同步的（在当前线程执行），耗时操作由调用方决定是否放后台线程。
class DataToolsService : public QObject {
    Q_OBJECT
public:
    /// 构造函数
    /// @param dataDir 数据根目录
    /// @param parent  Qt 父对象
    explicit DataToolsService(const QString& dataDir, QObject* parent = nullptr);

    // ── 质量检查 ──────────────────────────────────────────────

    /// 执行数据质量检查，返回 JSON 结果
    /// @param dir 要检查的目录（空则使用构造时指定的 dataDir）
    QJsonObject runQualityCheck(const QString& dir = QString());

    // ── 数据统计 ──────────────────────────────────────────────

    /// 获取数据统计概览（品种数、合约数、行数、时间范围）
    QJsonObject getDataStats(const QString& dir = QString());

    // ── 汇总库管理 ────────────────────────────────────────────

    /// 刷新 manager.db 汇总库
    /// 遍历所有品种目录的 .db 文件，提取合约元数据写入汇总表
    /// @param dataDir 合约数据目录（如 data/tqsdk/contracts/）
    void refreshQualityDb(const QString& dataDir);

    // ── 合约状态查询 ──────────────────────────────────────────

    /// 从 manager.db 查询合约状态
    /// @param dataDir      合约数据目录
    /// @param variety      品种过滤（空则查全部）
    /// @param onlyProblems 仅返回有问题的合约（min1Count == 0 或 < 20000）
    /// @return JSON 结果（total + items 数组）
    QJsonObject queryContractStatus(const QString& dataDir,
        const QString& variety = QString(), bool onlyProblems = false);

signals:
    /// 检查开始
    void checkStarted();

    /// 检查进度
    void checkProgress(const QString& phase, const QString& detail);

    /// 检查完成
    void checkFinished(const QJsonObject& result);

    /// 检查出错
    void checkError(const QString& error);

private:
    // ── 内部辅助方法 ─────────────────────────────────────────

    /// dt::QualityReport → QJsonObject 转换
    QJsonObject qualityReportToJson(const dt::QualityReport& rpt) const;

    /// 递归扫描目录，统计合约数据
    void scanDirectory(const QString& dir, int& totalContracts,
                       qint64& totalDailyRows, qint64& totalMin1Rows,
                       QString& earliestDate, QString& latestDate,
                       QJsonArray& varieties) const;

    QString dataDir_;  ///< 数据根目录
};

} // namespace chengfeng
