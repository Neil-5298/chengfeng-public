// ===================================================================
// data_sync_service.h — 数据同步服务（定时调度 + daemon 通信）
// ===================================================================
//
// 根据当前北京时间智能调整同步调度间隔：
//
//   ┌─────────────────┬────────────────────────────────────┐
//   │ 时段             │ 调度间隔                           │
//   ├─────────────────┼────────────────────────────────────┤
//   │ TRADING_DAY     │ 日盘 09:00-11:30 / 13:30-15:00     │
//   │                  │ 每 5 分钟同步一次                  │
//   │ TRADING_NIGHT   │ 夜盘 21:00-02:30                   │
//   │                  │ 每 10 分钟同步一次                 │
//   │ OFF_HOURS       │ 非交易时段（周一~周五其余时间）     │
//   │                  │ 每 60 分钟同步一次                 │
//   │ WEEKEND         │ 周末（周六/周日）                   │
//   │                  │ 每 4 小时同步一次                  │
//   └─────────────────┴────────────────────────────────────┘
//
// 工作流程：
//   1. DaemonClient 连接成功 → 自动触发首次同步
//   2. 定时器触发 → doSync() → DaemonClient::sync()
//   3. daemon 返回结果 → syncResult 信号 → 累计统计 + 更新调度
//   4. 每次同步完成后重新评估调度间隔（可能跨过时段边界）
//
// ===================================================================

#pragma once

#include <QObject>
#include <QTimer>
#include <QDateTime>
#include <QJsonObject>

namespace chengfeng {

class DaemonClient;  // 前向声明，避免循环依赖

/// 数据同步调度服务
///
/// 核心设计：根据期货交易时段动态调整同步频率。
/// 盘中对数据实时性要求高（5分钟一次），非交易时段降低频率以节省资源。
class DataSyncService : public QObject {
    Q_OBJECT

public:
    /// 调度模式枚举
    enum class ScheduleMode {
        TRADING_DAY,    ///< 日盘 09:00-11:30 / 13:30-15:00，每 5 分钟
        TRADING_NIGHT,  ///< 夜盘 21:00-02:30，每 10 分钟
        OFF_HOURS,      ///< 非交易时段（周一~周五其余时间），每 60 分钟
        WEEKEND         ///< 周末，每 4 小时
    };

    explicit DataSyncService(QObject* parent = nullptr);
    ~DataSyncService() override;

    // ── 公共查询接口 ──────────────────────────────────────────

    /// 是否有同步任务正在运行中
    bool isRunning() const;

    /// 上次同步完成时间（北京时间）
    QDateTime lastSyncTime() const;

    /// 累计同步的日线数据行数
    int totalDailyAdded() const;

    /// 累计同步的分钟线数据行数
    int totalMin1Added() const;

    /// 是否启用了自动定时同步
    bool isAutoSyncEnabled() const;

public slots:
    // ── 公共操作接口 ──────────────────────────────────────────

    /// 启动自动定时同步（开始按交易时段调度）
    void startAutoSync();

    /// 停止自动定时同步（暂停调度器）
    void stopAutoSync();

    /// 立即执行一次同步（不改变调度器状态）
    /// 如果当前有同步正在运行则忽略
    void syncNow();

signals:
    // ── 同步事件信号 ──────────────────────────────────────────

    /// 同步开始（与 daemon 通信已发出）
    void syncStarted();

    /// 同步进度更新（阶段名 + 详情）
    void syncProgress(const QString& phase, const QString& detail);

    /// 同步完成
    /// @param dailyAdded 本次新增日线行数
    /// @param min1Added  本次新增分钟线行数
    void syncFinished(int dailyAdded, int min1Added);

    /// 同步失败
    /// @param error 错误描述
    void syncError(const QString& error);

private slots:
    /// 调度器定时触发
    void onSchedulerTick();

private:
    // ── 内部辅助方法 ─────────────────────────────────────────

    /// 根据当前北京时间判断属于哪个调度模式
    ScheduleMode currentScheduleMode() const;

    /// 调度模式 → 毫秒间隔
    int intervalForMode(ScheduleMode mode) const;

    /// 获取当前北京时间（UTC + 8 小时）
    QDateTime beijingNow() const;

    /// 重新评估并应用调度间隔（每次同步完成后调用）
    void applySchedule();

    /// 通过 DaemonClient 触发数据同步
    void doSync();

    // ── 状态变量 ─────────────────────────────────────────────

    QTimer*       scheduler_;         ///< 调度定时器
    DaemonClient* daemon_;            ///< daemon 通信客户端
    QDateTime     lastSyncTime_;      ///< 上次同步完成时间
    int           totalDaily_ = 0;    ///< 累计日线新增行数
    int           totalMin1_  = 0;    ///< 累计分钟线新增行数
    bool          autoSyncEnabled_ = true;  ///< 是否启用自动同步
    bool          running_ = false;         ///< 是否有同步正在运行
};

} // namespace chengfeng
