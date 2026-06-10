// ==== kline_data_loader.h - K线数据后台加载器（头文件） ======================================
//
// 模块职责:
//   提供 K 线数据的异步后台加载能力。通过将加载器移动到独立工作线程，
//   使 SQLite 的阻塞 I/O 不影响 GUI 主线程响应。
//
// 设计原则:
//   1. 异步加载 — KlineDataLoader 工作在独立 QThread 中，通过信号槽与主线程通信
//   2. 按需加载 — 首次打开合约只加载日线，其余周期由用户切换时按需触发
//   3. 周期缓存 — 已加载的周期数据缓存于 cache_ 中，避免重复读取 SQLite
//   4. 两段式加载（分钟线） — 先加载尾部少量数据快速显示，再后台补全完整数据
//
// 架构关系:
//   KlineLoaderThread ─拥有→ QThread ─承载→ KlineDataLoader
//   KlineDataLoader 通过 dataReady() 信号派发 K线数据到主线程
//
// 周期合成:
//   日线 → 周线：通过 PeriodSynthesizer::weeklyFromDaily() 合成
//   1分钟线 → N分钟/小时线：通过 PeriodSynthesizer::synthesize() 合成
//   预合成表（min3/min5/min15/min30/min60）优先使用，比从 min1 合成快
//
// 性能优化:
//   - SQLite PRAGMA synchronous=OFF / journal_mode=OFF: 只读场景跳过写同步
//   - PRAGMA mmap_size=67108864 (64MB): 利用 mmap 加速大文件读取
//   - 预合成表存在时直接读取，无需实时合成
//   - 两段式: 尾部 200 条用于秒级首屏展示
//
// 依赖:
//   - klinechart 库 — 提供 Bar 类型、Period 枚举、PeriodSynthesizer 合成器
//   - sqlite3
//
// 架构位置:
//   client/src/core/ — 核心数据层，被 K线视图通过 KlineLoaderThread 访问
//
// ========================================================================================

#pragma once

#include <QObject>
#include <QThread>
#include <QMap>
#include <QSet>
#include <QVector>
#include <QString>
#include <QMutex>
#include <sqlite3.h>
#include <klinechart_global.h>

namespace chengfeng {

// ── K线数据加载器（工作线程内对象）────────────────────────────────

/// KlineDataLoader — 在后台线程中异步加载 K线数据
///
/// 不应直接在工作线程外创建此对象。应该通过 KlineLoaderThread
/// 获取，该类管理线程生命周期并将加载器移动到线程上下文。
///
/// 加载流程:
///   1. loadContract(dbPath) — 切换合约，清空缓存，异步加载默认周期（日线）
///   2. loadPeriod(period)   — 按需加载指定周期（优先队列，避免重复）
///   3. dataReady() 信号 — 每次加载完成时发出
///
/// 并发控制:
///   mutex_ 保护 cache_、queuedPeriods_、loading_、pendingDbPath_
///   同一时间只有一个加载任务在执行（通过 loading_ 标志）
///
/// 线程模型:
///   调用方线程 — loadContract()/loadPeriod() 设置任务
///   工作线程   — doLoad() 执行 SQLite 读取（通过 QueuedConnection 触发）
///   主线程     — 接收 dataReady() 信号并更新图表
class KlineDataLoader : public QObject {
    Q_OBJECT
public:
    /// 构造函数 — 通常只在 KlineLoaderThread 内部使用
    explicit KlineDataLoader(QObject* parent = nullptr);
    ~KlineDataLoader() override;

    // ── 入口方法（调用方线程调用）─────────────────────────────

    /// 切换合约并触发异步加载
    ///
    /// 清空所有缓存、取消队列中的待加载周期，开始加载新合约。
    /// 默认优先加载日线（DAILY），后续周期需通过 loadPeriod() 按需请求。
    ///
    /// @param dbPath 合约 SQLite 数据库路径
    /// @note 同一时间只能有一个合约在加载，若前一个未完成则忽略本次调用
    void loadContract(const QString& dbPath);

    /// 按需加载指定周期（优先）
    ///
    /// 若该周期已在缓存中则跳过；否则标记为优先任务并异步加载。
    /// 可多次调用积累多个待加载周期，逐一遍历处理。
    ///
    /// @param period 目标周期（klc::Period 枚举值）
    void loadPeriod(klc::Period period);

    /// 检查指定周期数据是否已缓存
    /// @param period 周期
    /// @return true 表示缓存命中，可直接使用
    bool hasData(klc::Period period) const;

signals:
    /// 数据加载完成信号 — 从工作线程发出，主线程槽接收
    /// @param period 刚加载的周期
    /// @param bars   该周期的 K线数据（时间升序）
    void dataReady(klc::Period period, QVector<klc::Bar> bars);

    /// 所有请求周期均已加载完成
    void allLoaded();

public slots:
    /// 在工作线程上下文中执行实际加载任务
    /// 通过 QMetaObject::invokeMethod + Qt::QueuedConnection 触发
    void doLoad();

private:
    /// 加载指定周期的内部实现（在 doLoad() 中按序调用）
    void loadPeriodInternal(klc::Period period);

    // ── 成员变量 ──────────────────────────────────────────────

    mutable QMutex mutex_;                             ///< 保护以下所有成员
    QString pendingDbPath_;                            ///< 当前合约数据库路径
    QMap<klc::Period, QVector<klc::Bar>> cache_;       ///< 周期 → K线数据缓存
    QSet<klc::Period> queuedPeriods_;                  ///< 待加载的周期队列（去重）
    bool loading_ = false;                             ///< 是否有加载任务正在执行
};

// ── 加载器线程包装 ─────────────────────────────────────────────────

/// KlineLoaderThread — 管理 KlineDataLoader 的工作线程
///
/// RAII 风格: 构造时创建线程并将加载器移入，析构时等待线程结束。
/// 这是外部使用加载器的唯一入口。
///
/// 使用方式:
///   KlineLoaderThread loaderThread;
///   auto* loader = loaderThread.loader();
///   connect(loader, &KlineDataLoader::dataReady, ...);
///   loader->loadContract("/path/to/fu2305.db");
class KlineLoaderThread : public QObject {
    Q_OBJECT
public:
    /// 构造线程并将加载器移入工作线程上下文
    /// @note 线程在构造时立即启动
    KlineLoaderThread();

    /// 析构 — 发送 quit 并等待最多 3 秒
    ~KlineLoaderThread();

    /// 获取加载器指针（用于连接信号、调用入口方法）
    KlineDataLoader* loader() const { return loader_; }

private:
    QThread* thread_;           ///< 工作线程
    KlineDataLoader* loader_;   ///< 加载器实例（归属线程）
};

} // namespace chengfeng
