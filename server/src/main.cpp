// ===================================================================
// main.cpp — 乘风系统服务端入口
// ===================================================================
//
// 无 GUI 控制台程序，集成了 TCP 通信、数据同步调度、质检统计等功能。
//
// 启动流程：
//   1. 清理 daemon 端口残留进程（确保 19528 端口可用）
//   2. 启动 Python sync_daemon.py 子进程（天勤数据拉取）
//   3. 注册退出钩子（aboutToQuit → 终止 daemon）
//   4. 创建 SocketServer，监听 127.0.0.1:9527
//   5. 初始化 DataSyncService / DataToolsService / SynthTableBuilder
//   6. 绑定命令分发器（8 种指令 → 对应服务）
//   7. 2 秒后触发首次自动同步
//   8. app.exec() 进入事件循环
//
// 支持命令（通过 JSON/TCP 发送）：
//   get_status         — 查询服务运行状态
//   sync_now           — 立即触发数据同步
//   server_shutdown    — 优雅关闭服务
//   quality_check      — 执行数据质量检查
//   data_stats         — 获取数据统计概览
//   refresh_quality_db — 刷新质量汇总库
//   build_synth_tables — 构建预合成分钟表
//   query_contract_status — 查询合约状态
//
// 编译 & 运行：
//   cmake .. && make -j backtest-server
//   ./bin/server [port] [data_dir]
//
// ===================================================================

#include <QCoreApplication>
#include <QTimer>
#include <QDateTime>
#include <QJsonObject>
#include <QProcess>
#include "cf/net/socket_server.h"
#include "network/protocol.h"
#include "services/data_sync_service.h"
#include "services/data_tools/data_tools_service.h"
#include "services/synth_table_builder.h"
#include "spdlog/spdlog.h"

using namespace chengfeng;
using cf::net::SocketServer;

// ═══════════════════════════════════════════════════════════════
//  main — 服务端入口
// ═══════════════════════════════════════════════════════════════

int main(int argc, char* argv[]) {
    // ── 日志初始化 ──
    // spdlog: header-only 高性能日志库，替代 qDebug
    // 格式：[日期 时间.毫秒] [级别] 消息
    spdlog::set_level(spdlog::level::debug);
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");

    // ── Qt 应用初始化 ──
    // QCoreApplication 用于控制台程序（不需要 GUI）
    QCoreApplication app(argc, argv);
    app.setApplicationName("乘风系统-服务端");
    app.setApplicationVersion("1.0.0");

    // ── 命令行参数 ──
    quint16 port    = 9527;   // 默认监听端口（与 client 端 9528 区分）
    QString dataDir = QStringLiteral("/opt/chengfeng/data");
    if (argc > 1) port    = QString(argv[1]).toUShort();
    if (argc > 2) dataDir = QString(argv[2]);

    // ── 确保 daemon 端口可用 ──
    // 服务端重启时可能残留旧的 sync_daemon 进程占用 19528 端口
    // 使用 lsof + kill 强制清理（粗暴但有效）
    QString cleanupCmd = QStringLiteral(
        "lsof -ti:19528 2>/dev/null | xargs kill -9 2>/dev/null; sleep 0.5");
    QProcess::execute(QStringLiteral("/bin/bash"), {"-c", cleanupCmd});

    // ── 启动 Python sync_daemon 子进程 ──
    //
    // sync_daemon.py 负责：
    //   - 连接天勤量化 SDK 拉取实时行情
    //   - 监听 127.0.0.1:19528 接收 C++ 端指令
    //   - 执行增量同步（日线 + 分钟线）
    //
    // 通信方式：JSON/TCP，换行分隔
    const QString projectRoot  = QStringLiteral("/opt/chengfeng");
    const QString daemonScript = projectRoot + QStringLiteral("/server/scripts/tqsdk/sync_daemon.py");

    QProcess daemonProcess;
    daemonProcess.setProcessChannelMode(QProcess::ForwardedChannels); // daemon 的 stdout/stderr 直接输出
    daemonProcess.setProgram(QStringLiteral("python3"));
    daemonProcess.setArguments({daemonScript});
    daemonProcess.setWorkingDirectory(projectRoot);
    daemonProcess.start();

    // 等待 daemon 启动（最多 10 秒）
    if (!daemonProcess.waitForStarted(10000)) {
        spdlog::error("无法启动 sync_daemon: {}", daemonProcess.errorString().toStdString());
        return 2;
    }
    spdlog::info("sync_daemon 已启动 PID={}", daemonProcess.processId());

    // ── 注册退出钩子 ──
    // 无论正常退出还是异常崩溃，确保 daemon 被终止，避免僵尸进程
    QObject::connect(&app, &QCoreApplication::aboutToQuit, [&]() {
        spdlog::info("正在终止 sync_daemon (PID={})...", daemonProcess.processId());

        // 先尝试优雅终止（SIGTERM）
        daemonProcess.terminate();
        if (!daemonProcess.waitForFinished(5000)) {
            // 5 秒后仍不退出 → 强制 kill（SIGKILL）
            daemonProcess.kill();
            daemonProcess.waitForFinished(3000);
        }

        // 二次确认端口已释放
        QProcess::execute(QStringLiteral("/bin/bash"),
            {"-c", "lsof -ti:19528 2>/dev/null | xargs kill -9 2>/dev/null"});
        spdlog::info("sync_daemon 已终止");
    });

    // ── 创建服务组件 ──
    SocketServer      server(port);      // TCP 通信服务
    DataSyncService   dataSync;          // 数据同步调度
    DataToolsService  dataTools(dataDir); // 数据工具（质检/统计）
    SynthTableBuilder synthBuilder;       // 预合成分钟表

    // ── SocketServer 内部日志 → spdlog ──
    QObject::connect(&server, &SocketServer::logMessage,
        [](const QString& level, const QString& message) {
            const std::string m = message.toStdString();
            if      (level == "error") spdlog::error("SocketServer: {}", m);
            else if (level == "warn")  spdlog::warn("SocketServer: {}", m);
            else                       spdlog::info("SocketServer: {}", m);
        });

    // ── 新客户端连接 → 发送欢迎消息 ──
    // 让客户端一连上就确认连接到正确的服务端并获知版本信息
    QObject::connect(&server, &SocketServer::clientConnected,
        [&](const QString& connId) {
            server.sendTo(connId, protocol::resp::STATUS, "welcome",
                {{"server", "乘风系统服务端"}, {"version", "1.0.0"}});
        });

    // ── 连接 DataSyncService 信号 → SocketServer 广播 ──
    //
    // 将数据同步的进度事件实时推送给所有连接的客户端，
    // 实现类似"服务器日志流"的效果。

    QObject::connect(&dataSync, &DataSyncService::syncStarted,
        [&]() {
            server.broadcast(protocol::resp::LOG, "sync",
                {{"level", "info"}, {"message", "数据同步开始..."}});
        });

    QObject::connect(&dataSync, &DataSyncService::syncProgress,
        [&](const QString& phase, const QString& detail) {
            server.broadcast(protocol::resp::PROGRESS, "sync",
                {{"phase", phase}, {"detail", detail}});
        });

    QObject::connect(&dataSync, &DataSyncService::syncFinished,
        [&, contractsDir = dataDir](int dailyAdded, int min1Added) {
            QString msg = QString("同步完成: +%1日线 +%2分钟线")
                              .arg(dailyAdded).arg(min1Added);
            server.broadcast(protocol::resp::LOG, "sync",
                {{"level", "info"}, {"message", msg}});

            // ── 分钟线有增量 → 自动触发预合成表更新 ──
            // 预合成表（min3/min5/min15/min30/min60）依赖 min1 数据，
            // 如果 min1 有新数据，需要重新合成以保证所有周期数据一致。
            if (min1Added > 0) {
                QString contractsPath = contractsDir + "/tqsdk/contracts";
                server.broadcast(protocol::resp::LOG, "synth",
                    {{"level", "info"}, {"message", "分钟线有增量，开始更新预合成表..."}});

                int contracts = synthBuilder.buildAll(contractsPath);
                server.broadcast(protocol::resp::LOG, "synth",
                    {{"level", "info"},
                     {"message", QString("预合成表更新完成: %1 合约").arg(contracts)}});
            }
        });

    QObject::connect(&dataSync, &DataSyncService::syncError,
        [&](const QString& error) {
            server.broadcast(protocol::resp::LOG, "sync",
                {{"level", "error"}, {"message", error}});
        });

    // ═════════════════════════════════════════════════════════
    //  命令分发器 — 处理客户端指令
    // ═════════════════════════════════════════════════════════

    QObject::connect(&server, &SocketServer::commandReceived,
        [&](const QString& connId, const QString& type,
            const QString& reqId, const QJsonObject& data)
    {
        spdlog::info("处理指令: {} 请求ID: {}", type.toStdString(), reqId.toStdString());

        // ── 状态查询 ──
        if (type == protocol::cmd::GET_STATUS) {
            QJsonObject status;
            status["running"]    = true;
            status["last_sync"]  = dataSync.lastSyncTime().isValid()
                ? dataSync.lastSyncTime().toString("yyyy-MM-dd HH:mm:ss")
                : QString("从未同步");
            status["contracts"]  = 907;  // 当前系统覆盖的合约数
            status["auto_sync"]  = dataSync.isAutoSyncEnabled();
            status["total_daily"] = dataSync.totalDailyAdded();
            status["total_min1"]  = dataSync.totalMin1Added();
            status["sync_running"] = dataSync.isRunning();
            server.sendTo(connId, protocol::resp::RESULT, reqId, status);
        }
        // ── 立即同步 ──
        else if (type == protocol::cmd::SYNC_NOW) {
            server.sendTo(connId, protocol::resp::LOG, reqId,
                         {{"level", "info"}, {"message", "同步任务已加入队列"}});
            dataSync.syncNow();
            QJsonObject result;
            result["ok"]     = true;
            result["detail"] = QString("同步已触发%1")
                .arg(dataSync.isRunning() ? "" : "（脚本未启动，可能已运行或出错）");
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
        }
        // ── 服务关闭 ──
        else if (type == protocol::cmd::SERVER_SHUTDOWN) {
            QJsonObject result;
            result["ok"]     = true;
            result["detail"] = "服务端正在关闭...";
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
            spdlog::info("收到关闭指令，正在退出...");
            // 延迟 500ms 退出，确保响应消息发送完成
            QTimer::singleShot(500, &app, &QCoreApplication::quit);
        }
        // ── 质量检查 ──
        else if (type == protocol::cmd::QUALITY_CHECK) {
            QString dir = data.value("dir").toString();
            if (dir.isEmpty()) dir = dataDir;
            QJsonObject result = dataTools.runQualityCheck(dir);
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
        }
        // ── 数据统计 ──
        else if (type == protocol::cmd::DATA_STATS) {
            QString dir = data.value("dir").toString();
            if (dir.isEmpty()) dir = dataDir;
            QJsonObject result = dataTools.getDataStats(dir);
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
        }
        // ── 刷新质量汇总库 ──
        else if (type == protocol::cmd::REFRESH_QUALITY_DB) {
            QString dir = data.value("dir").toString();
            if (dir.isEmpty()) dir = dataDir + "/tqsdk/contracts";
            dataTools.refreshQualityDb(dir);
            server.sendTo(connId, protocol::resp::RESULT, reqId,
                {{"ok", true}, {"detail", "质量汇总库已刷新"}});
        }
        // ── 构建预合成表 ──
        else if (type == protocol::cmd::BUILD_SYNTH_TABLES) {
            QString contractsPath = dataDir + "/tqsdk/contracts";
            int contracts = synthBuilder.buildAll(contractsPath);
            server.sendTo(connId, protocol::resp::RESULT, reqId,
                {{"ok", true}, {"detail", QString("预合成表更新完成: %1 合约").arg(contracts)}});
        }
        // ── 查询合约状态 ──
        else if (type == protocol::cmd::QUERY_CONTRACT_STATUS) {
            QString variety     = data.value("variety").toString();
            bool    onlyProblems = data.value("only_problems").toBool(false);
            QString dir         = dataDir + "/tqsdk/contracts";
            QJsonObject result  = dataTools.queryContractStatus(dir, variety, onlyProblems);
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
        }
        // ── 未知指令 ──
        else {
            server.sendTo(connId, protocol::resp::RESULT, reqId,
                         {{"ok", false}, {"detail", QString("未知指令: %1").arg(type)}});
        }
    });

    // ── 启动 TCP 监听 ──
    if (!server.start()) {
        spdlog::error("无法启动服务端");
        return 1;
    }

    // ── 延迟触发首次自动同步 ──
    // daemon 连接是异步的，给 2 秒时间建立连接
    // 连接成功后 DataSyncService 会自动检测并触发同步
    QTimer::singleShot(2000, &dataSync, [&dataSync]() {
        dataSync.startAutoSync();
    });

    // ── 启动日志 ──
    spdlog::info("乘风系统服务端已启动");
    spdlog::info("监听: 127.0.0.1:{}", port);
    spdlog::info("PID: {}", QCoreApplication::applicationPid());

    // ── 进入 Qt 事件循环 ──
    return app.exec();
}
