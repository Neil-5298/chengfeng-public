// ===================================================================
// data_sync_service.cpp — 数据同步服务实现
// ===================================================================
//
// 通过 DaemonClient 与 Python sync_daemon.py 通信，按交易时段智能调度。
//
// 时段判断逻辑（currentScheduleMode）：
//   中国期货市场交易时间（北京时间）：
//     日盘：09:00-11:30, 13:30-15:00（周一至周五）
//     夜盘：21:00-次日02:30（周一至周四夜间、周日夜间）
//     （周五不设夜盘，周六周日全天休息）
//
//   特殊边界处理：
//     - 周一 00:00-02:30 属于周日夜盘的延续
//     - 周五 21:00 后无夜盘
//     - 周日 21:00 后夜盘开始（周一凌晨结束）
//
// ===================================================================

#include "data_sync_service.h"
#include "network/daemon_client.h"
#include <QCoreApplication>
#include <QRegularExpression>
#include <QJsonArray>
#include "spdlog/spdlog.h"
#include <QTime>
#include <QDate>

namespace chengfeng {

// ── 常量 ──────────────────────────────────────────────────────

/// 北京时间 = UTC + 8h = 28800 秒
static const int UTC_OFFSET_BEIJING = 8 * 3600;

// ── 构造 / 析构 ────────────────────────────────────────────────

DataSyncService::DataSyncService(QObject* parent)
    : QObject(parent)
    , scheduler_(new QTimer(this))
    , daemon_(new DaemonClient(this))
{
    // 调度器初始为单次触发，首次由 onSchedulerTick 处理
    // 之后 applySchedule() 会根据当前时段切换为循环模式
    scheduler_->setSingleShot(true);
    connect(scheduler_, &QTimer::timeout, this, &DataSyncService::onSchedulerTick);

    // ── DaemonClient 信号连接 ───────────────────────────

    // daemon 连接成功 → 自动触发首次同步
    connect(daemon_, &DaemonClient::connected, this, [this]() {
        spdlog::info("DataSyncService: daemon 已连接");
        if (autoSyncEnabled_ && !running_) {
            spdlog::info("DataSyncService: daemon 就绪, 触发首次同步");
            doSync();
        }
    });

    // daemon 断开连接 → 标记错误并恢复调度
    connect(daemon_, &DaemonClient::disconnected, this, [this]() {
        spdlog::info("DataSyncService: daemon 断开连接");
        if (running_) {
            // 同步进行中断连 → 标记为错误但不死锁
            running_ = false;
            emit syncError("daemon 连接断开");
            applySchedule();  // 恢复定时器，等待重连
        }
    });

    // ── daemon 同步结果回调 ─────────────────────────────
    //
    // daemon 返回的 JSON 格式：
    //   {"ok": true,  "min1_added": 1234, "daily_added": 56,
    //    "updated_contracts": [{"variety":"fu","name":"FU2605","min1":5,"daily":0}, ...]}
    //   {"ok": false, "error": "..."}
    connect(daemon_, &DaemonClient::syncResult, this, [this](const QJsonObject& result) {
        bool ok = result["ok"].toBool();
        if (!ok) {
            QString errMsg = result["error"].toString("daemon 返回错误");
            spdlog::warn("DataSyncService: 同步失败 — {}", errMsg.toStdString());
            emit syncProgress("error", errMsg);
            emit syncError(errMsg);
            running_ = false;
            applySchedule();
            return;
        }

        // 累计统计
        int min1Added  = result["min1_added"].toInt();
        int dailyAdded = result["daily_added"].toInt();
        totalMin1_  += min1Added;
        totalDaily_ += dailyAdded;

        // 逐合约日志
        QJsonArray contracts = result["updated_contracts"].toArray();
        if (!contracts.isEmpty()) {
            spdlog::info("DataSyncService: 同步完成 — {} 个合约更新", contracts.size());
            for (const auto& c : contracts) {
                QJsonObject co = c.toObject();
                spdlog::info("  {} / {}: +{}分 +{}日",
                             co["variety"].toString().toStdString(),
                             co["name"].toString().toStdString(),
                             co["min1"].toInt(),
                             co["daily"].toInt());
            }
        }

        // 记录完成时间
        lastSyncTime_ = beijingNow();
        running_ = false;

        spdlog::info("DataSyncService: 累计 +{} 日线 +{} 分钟线", totalDaily_, totalMin1_);

        emit syncFinished(dailyAdded, min1Added);

        // 重新评估调度间隔（可能跨过了交易时段边界）
        applySchedule();
    });

    // daemon 连接错误
    connect(daemon_, &DaemonClient::error, this, [this](const QString& msg) {
        spdlog::warn("DataSyncService: daemon 错误 — {}", msg.toStdString());
        emit syncError(msg);
    });

    spdlog::info("DataSyncService: 初始化完成 (DaemonClient 模式)");
}

DataSyncService::~DataSyncService()
{
    // DaemonClient 由 Qt parent 机制自动析构，无需手动 delete
}

// ── 公共查询接口 ─────────────────────────────────────────────

bool DataSyncService::isRunning() const           { return running_; }
QDateTime DataSyncService::lastSyncTime() const   { return lastSyncTime_; }
int DataSyncService::totalDailyAdded() const      { return totalDaily_; }
int DataSyncService::totalMin1Added() const       { return totalMin1_; }
bool DataSyncService::isAutoSyncEnabled() const   { return autoSyncEnabled_; }

// ── 公共操作接口 ─────────────────────────────────────────────

void DataSyncService::startAutoSync()
{
    if (autoSyncEnabled_) {
        spdlog::info("DataSyncService: 自动同步已处于开启状态");
        return;
    }
    autoSyncEnabled_ = true;
    spdlog::info("DataSyncService: 自动同步已开启");
    applySchedule();

    // 如果 daemon 已经在线，立即触发首次同步
    if (daemon_->isConnected() && !running_) {
        spdlog::info("DataSyncService: daemon 已连接, 立即触发首次同步");
        doSync();
    }
}

void DataSyncService::stopAutoSync()
{
    if (!autoSyncEnabled_) {
        spdlog::info("DataSyncService: 自动同步已处于关闭状态");
        return;
    }
    autoSyncEnabled_ = false;
    scheduler_->stop();
    spdlog::info("DataSyncService: 自动同步已关闭");
}

void DataSyncService::syncNow()
{
    // 防止重复触发：如果已有同步在运行则跳过
    if (running_) {
        spdlog::info("DataSyncService: 同步已在运行中，跳过立即同步请求");
        return;
    }
    spdlog::info("DataSyncService: 收到立即同步请求");
    doSync();
}

// ── 定时器调度 ───────────────────────────────────────────────

void DataSyncService::onSchedulerTick()
{
    if (!autoSyncEnabled_) return;
    doSync();
}

void DataSyncService::applySchedule()
{
    if (!autoSyncEnabled_) return;

    // 根据当前北京时间确定调度模式
    ScheduleMode mode       = currentScheduleMode();
    int          intervalMs = intervalForMode(mode);

    // 日志输出当前模式
    const char* modeName = nullptr;
    switch (mode) {
    case ScheduleMode::TRADING_DAY:   modeName = "日盘"; break;
    case ScheduleMode::TRADING_NIGHT: modeName = "夜盘"; break;
    case ScheduleMode::OFF_HOURS:     modeName = "非交易时段"; break;
    case ScheduleMode::WEEKEND:       modeName = "周末"; break;
    }

    spdlog::info("DataSyncService: 调度模式 = {} 间隔 = {} 分钟",
                 modeName, (intervalMs / 60000));

    // 重新配置定时器（先停再设）
    scheduler_->stop();
    scheduler_->setInterval(intervalMs);
    scheduler_->setSingleShot(false);  // 切换为循环模式
    scheduler_->start();
}

// ── 北京时间获取 ─────────────────────────────────────────────

QDateTime DataSyncService::beijingNow() const
{
    // UTC 当前时间 + 8 小时偏移 = 北京时间
    return QDateTime::currentDateTimeUtc().addSecs(UTC_OFFSET_BEIJING);
}

// ═════════════════════════════════════════════════════════════
//  时段判断 — currentScheduleMode
// ═════════════════════════════════════════════════════════════

DataSyncService::ScheduleMode DataSyncService::currentScheduleMode() const
{
    QDateTime now = beijingNow();
    QDate     today = now.date();
    QTime     time  = now.time();
    int       dow   = today.dayOfWeek();  // Qt: 1=周一, 2=周二 ... 7=周日

    // ── 周末 ──
    if (dow >= 6) return ScheduleMode::WEEKEND;  // 周六 or 周日

    // ── 日盘时段（周一至周五） ──
    // 上午：09:00-11:30
    // 下午：13:30-15:00
    if ((time >= QTime(9, 0)  && time < QTime(11, 30)) ||
        (time >= QTime(13, 30) && time < QTime(15, 0)))
    {
        return ScheduleMode::TRADING_DAY;
    }

    // ── 夜盘时段判断 ──
    // 夜盘时间：21:00 - 次日 02:30
    // 规则：
    //   周一至周四：有夜盘（21:00-次日02:30）
    //   周五：无夜盘
    //   周日：有夜盘（21:00-次日02:30，即周一凌晨）
    bool isNightSession = false;

    if (time >= QTime(21, 0) || time < QTime(2, 30)) {
        if (dow >= 1 && dow <= 4) {
            // 周一至周四 → 有夜盘
            isNightSession = true;
        } else if (dow == 5 && time >= QTime(21, 0)) {
            // 周五晚上 → 不开夜盘
            isNightSession = false;
        } else if (dow == 7 && time >= QTime(21, 0)) {
            // 周日晚 21:00 后 → 夜盘开始
            isNightSession = true;
        } else if (dow == 1 && time < QTime(2, 30)) {
            // 周一凌晨 0:00-2:30 → 延续周日夜盘
            isNightSession = true;
        }
    }

    if (isNightSession) return ScheduleMode::TRADING_NIGHT;

    // ── 其余时间为非交易时段 ──
    return ScheduleMode::OFF_HOURS;
}

// ── 间隔换算 ─────────────────────────────────────────────────

int DataSyncService::intervalForMode(ScheduleMode mode) const
{
    switch (mode) {
    case ScheduleMode::TRADING_DAY:   return 5 * 60 * 1000;      // 5 分钟 → 盘中对实时性要求高
    case ScheduleMode::TRADING_NIGHT: return 10 * 60 * 1000;     // 10 分钟 → 夜盘数据变化相对慢
    case ScheduleMode::OFF_HOURS:     return 60 * 60 * 1000;     // 60 分钟 → 基本无新数据
    case ScheduleMode::WEEKEND:       return 4 * 3600 * 1000;    // 4 小时 → 周末市场关闭
    }
    return 60 * 60 * 1000;  // fallback: 60 分钟
}

// ── 同步执行 ─────────────────────────────────────────────────

void DataSyncService::doSync()
{
    // 防重复：上一次同步还没完成
    if (running_) {
        spdlog::info("DataSyncService: 上次同步仍在运行，跳过本次调度");
        return;
    }

    // daemon 未连接 → 等待下次调度（DaemonClient 会自动重连）
    if (!daemon_->isConnected()) {
        spdlog::warn("DataSyncService: daemon 未连接，等待重连...");
        // 不 block，下次定时器触发时会再次尝试
        return;
    }

    running_ = true;
    emit syncStarted();

    spdlog::info("DataSyncService: 发送同步指令到 daemon...");

    // 空列表 → daemon 使用内置默认品种列表
    daemon_->sync({});
}

} // namespace chengfeng
