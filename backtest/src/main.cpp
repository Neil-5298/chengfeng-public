// ===================================================================
// main.cpp — 回测引擎 C++ 独立服务入口
// ===================================================================
//
// 监听 127.0.0.1:9528，接收 JSON/TCP 指令执行回测。
// 对标 chengfeng-server 的架构风格（信号/槽 + 命令分发）。
//
// 编译 & 运行：
//   cmake .. && make -j backtest-server
//   ./build/backtest-server [--port 9528]
//
// 测试：
//   # 心跳检测
//   echo '{"type":"ping","id":"t1"}' | nc -w1 127.0.0.1 9528
//
//   # 启动回测
//   echo '{"type":"run_backtest","id":"t2","data":{"db":"data/FU2605.db","strategy":"ma_cross","params":{"fast":5,"slow":20}}}' | nc -w5 127.0.0.1 9528
//
// 架构说明：
//   main() → 注册策略 → 创建 SocketServer → 绑定命令分发器 → app.exec()
//
// 策略注册表 (g_strategies)：
//   使用工厂模式，通过字符串名称创建策略实例。
//   新增策略只需在 registerStrategies() 中注册即可。
//
// ===================================================================

#include <QCoreApplication>
#include <QCommandLineParser>
#include <QTimer>
#include <QDebug>

#include "types.h"
#include "account.h"
#include "engine.h"
#include "stats.h"
#include "strategy_base.h"
#include "ma_cross.h"
#include "cf/data/market_reader.h"
#include "cf/net/socket_server.h"
#include "protocol.h"

#include <memory>
#include <map>
#include <functional>

using namespace backtest;
using cf::net::SocketServer;

// ── 策略工厂注册表 ──────────────────────────────────────────
//
// 键：策略名称（对应 JSON 中 "strategy" 字段的值）
// 值：策略工厂函数（返回 std::unique_ptr<StrategyBase>）
//
// 使用工厂模式的好处：
//   1. 新增策略只需注册一行，不需要修改命令分发代码
//   2. 每个 run_backtest 请求创建独立的策略实例，天然隔离
//   3. 后续可扩展为从 .so 动态加载策略（插件式架构）

static std::map<QString, std::function<std::unique_ptr<StrategyBase>()>> g_strategies;

static void registerStrategies() {
    // 双均线交叉策略（默认参数：快线5，慢线20，每次1手）
    g_strategies["ma_cross"] = []() {
        return std::make_unique<MaCrossStrategy>(5, 20, 1.0);
    };

    // ── 后续在此添加更多策略 ──
    // g_strategies["turtle"] = []() { return std::make_unique<TurtleStrategy>(); };
    // g_strategies["bollinger"] = []() { return std::make_unique<BollingerStrategy>(); };
}

// ── 数据转换：cf::data::Bar → 引擎 Bar ─────────────────────
//
// MarketReader 返回共享行情类型 cf::data::Bar，需转为回测引擎的 Bar。
// 引擎 Bar 不含 open_oi，这里做一次字段映射。

static std::vector<Bar> convertBars(const std::vector<cf::data::Bar>& src) {
    std::vector<Bar> dst;
    dst.reserve(src.size());  // 预分配内存，避免多次 realloc
    for (const auto& bd : src) {
        Bar bar;
        bar.datetime = bd.datetime;
        bar.open     = bd.open;
        bar.high     = bd.high;
        bar.low      = bd.low;
        bar.close    = bd.close;
        bar.volume   = bd.volume;
        dst.push_back(bar);
    }
    return dst;
}

// ── 执行回测 ──────────────────────────────────────────────────
//
// 处理 "run_backtest" 命令的核心函数。
//
// 执行流程：
//   1. 解析 JSON 参数（数据库路径、策略名、参数、初始资金等）
//   2. 验证策略是否存在
//   3. 从 SQLite 加载行情数据
//   4. 数据转换 BarData → Bar
//   5. 创建策略实例并应用运行时参数
//   6. 创建引擎 → 运行回测
//   7. 提取统计结果 → 返回 JSON
//
// 过程中通过 server→sendTo(LOG) 推送实时进度日志到客户端。

static QJsonObject runBacktest(const QJsonObject& data,
                                SocketServer* server,
                                const QString& connId,
                                const QString& reqId) {
    // ── Step 1: 解析参数 ─────────────────────────────────
    QString dbPath       = data["db"].toString();        // 数据库路径（必须）
    QString strategyName = data["strategy"].toString();  // 策略名称（必须）
    QJsonObject params   = data["params"].toObject();    // 策略参数（可选）
    double balance       = data["balance"].toDouble(1000000.0); // 初始资金，默认100万
    QString table        = data["table"].toString("min1"); // 表名，默认 min1

    // ── Step 2: 验证策略 ─────────────────────────────────
    auto it = g_strategies.find(strategyName);
    if (it == g_strategies.end()) {
        QJsonObject err;
        err["status"] = "error";
        err["detail"] = QString("Unknown strategy: %1").arg(strategyName);
        return err;
    }

    // ── Step 3: 加载数据 ─────────────────────────────────
    std::vector<cf::data::Bar> barData;
    try {
        cf::data::MarketReader reader(dbPath.toStdString());
        barData = reader.loadKlines(table.toStdString());
    } catch (const std::exception& e) {
        QJsonObject err;
        err["status"] = "error";
        err["detail"] = QString("Data load failed: %1").arg(e.what());
        return err;
    }

    if (barData.empty()) {
        QJsonObject err;
        err["status"] = "error";
        err["detail"] = QString("No data loaded from %1 table %2")
                            .arg(dbPath, table);
        return err;
    }

    // ── 进度日志 1: 数据加载完成 ─────────────────────────
    server->sendTo(connId, protocol::resp::LOG, reqId,
        {{"level", "info"},
         {"message", QString("Loaded %1 bars from %2:%3")
             .arg(barData.size()).arg(dbPath, table)}});

    // ── Step 4: 数据转换 ─────────────────────────────────
    auto bars = convertBars(barData);

    // ── Step 5: 创建策略实例 ─────────────────────────────
    auto strategy = it->second();

    // ── 应用运行时参数 ───────────────────────────────────
    // 通过 dynamic_cast 判断是否为 MaCrossStrategy，
    // 后续可抽象为通用 setParam 接口（在 StrategyBase 中添加虚方法）
    if (params.contains("fast")) {
        auto* mc = dynamic_cast<MaCrossStrategy*>(strategy.get());
        if (mc) {
            mc->setParam("fast", params["fast"].toDouble());
        }
    }
    if (params.contains("slow")) {
        auto* mc = dynamic_cast<MaCrossStrategy*>(strategy.get());
        if (mc) {
            mc->setParam("slow", params["slow"].toDouble());
        }
    }
    if (params.contains("position_size")) {
        auto* mc = dynamic_cast<MaCrossStrategy*>(strategy.get());
        if (mc) {
            mc->setParam("position_size", params["position_size"].toDouble());
        }
    }

    // ── 进度日志 2: 回测开始 ─────────────────────────────
    server->sendTo(connId, protocol::resp::LOG, reqId,
        {{"level", "info"},
         {"message", QString("Starting backtest: %1")
             .arg(QString::fromStdString(strategy->name()))}});

    // ── Step 6: 创建引擎并运行 ───────────────────────────
    Engine engine;
    engine.setInitialBalance(balance);
    engine.setSymbol("BACKTEST");  // 默认合约标识
    engine.setData(std::move(bars));  // 移动语义，避免拷贝
    engine.setStrategy(strategy.get());
    engine.run();

    // ── Step 7: 提取统计结果 ─────────────────────────────
    auto* stats   = engine.getStats();
    auto* account = engine.getAccount();

    // 构建回测摘要 JSON
    QJsonObject summary;
    summary["total_pnl"]       = stats->totalPnl();       // 总盈亏（元）
    summary["win_rate"]        = stats->winRate();        // 胜率（0.0~1.0）
    summary["total_trades"]    = stats->tradeCount();     // 总交易笔数
    summary["max_drawdown"]    = stats->maxDrawdown();    // 最大回撤比率
    summary["sharpe_ratio"]    = stats->sharpeRatio();    // 夏普比率
    summary["avg_profit"]      = stats->avgProfit();      // 平均盈利（元）
    summary["avg_loss"]        = stats->avgLoss();        // 平均亏损（元）
    summary["final_balance"]   = account->balance();       // 最终余额（元）
    summary["bars_processed"]  = static_cast<int>(barData.size()); // 处理K线数
    summary["strategy"]        = strategyName;             // 策略名称

    QJsonObject result;
    result["status"]  = "ok";
    result["summary"] = summary;

    // ── 进度日志 3: 回测完成 ─────────────────────────────
    server->sendTo(connId, protocol::resp::LOG, reqId,
        {{"level", "info"},
         {"message", QString("Backtest complete: PnL=¥%1, trades=%2, win_rate=%3%")
             .arg(stats->totalPnl(), 0, 'f', 2)
             .arg(stats->tradeCount())
             .arg(stats->winRate() * 100.0, 0, 'f', 1)}});

    return result;
}

// ═══════════════════════════════════════════════════════════════
//  main — 服务入口
// ═══════════════════════════════════════════════════════════════

int main(int argc, char* argv[]) {
    // ── 初始化 Qt 应用 ──────────────────────────────────
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName("backtest-server");
    QCoreApplication::setApplicationVersion("1.0.0");

    // ── 注册策略 ────────────────────────────────────────
    registerStrategies();

    // ── 解析命令行参数 ──────────────────────────────────
    QCommandLineParser parser;
    parser.setApplicationDescription("乘风回测引擎 C++ 独立服务 — 支持 JSON/TCP 远程调用");
    parser.addHelpOption();
    parser.addVersionOption();

    QCommandLineOption portOption(
        QStringList() << "p" << "port",
        "监听端口（默认 9528）",
        "PORT",
        "9528");
    parser.addOption(portOption);

    parser.process(app);

    quint16 port = parser.value(portOption).toUShort();

    // ── 创建 TCP 服务端 ─────────────────────────────────
    SocketServer server(port);

    // ── 命令分发器 ──────────────────────────────────────
    //
    // 连接 SocketServer 的 commandReceived 信号，
    // 根据 type 字段路由到不同的处理逻辑。
    //
    // 当前支持的命令：
    //   run_backtest → 执行回测
    //   ping         → 心跳检测
    //   shutdown     → 优雅退出
    //   其他          → 返回错误

    QObject::connect(&server, &SocketServer::commandReceived,
        [&](const QString& connId, const QString& type,
            const QString& reqId, const QJsonObject& data) {

        if (type == protocol::cmd::RUN_BACKTEST) {
            // ── 执行回测 ──
            QJsonObject result = runBacktest(data, &server, connId, reqId);
            server.sendTo(connId, protocol::resp::RESULT, reqId, result);
        }
        else if (type == protocol::cmd::PING) {
            // ── 心跳响应 ──
            QJsonObject pong;
            pong["pid"]     = static_cast<qint64>(QCoreApplication::applicationPid());
            pong["version"] = QCoreApplication::applicationVersion();
            pong["strategies"] = static_cast<int>(g_strategies.size());
            server.sendTo(connId, protocol::resp::PONG, reqId, pong);
        }
        else if (type == protocol::cmd::SHUTDOWN) {
            // ── 优雅关闭 ──
            QJsonObject goodbye;
            goodbye["status"] = "ok";
            goodbye["detail"] = "Server shutting down";
            server.sendTo(connId, protocol::resp::RESULT, reqId, goodbye);

            // 延迟 500ms 退出，确保响应消息发送完成
            // 避免客户端收不到最后的响应
            QTimer::singleShot(500, &app, &QCoreApplication::quit);
        }
        else {
            // ── 未知命令 ──
            QJsonObject err;
            err["status"] = "error";
            err["detail"] = QString("Unknown command: %1").arg(type);
            server.sendTo(connId, protocol::resp::RESULT, reqId, err);
        }
    });

    // ── 连接事件日志 ────────────────────────────────────

    QObject::connect(&server, &SocketServer::clientConnected,
        [](const QString& connId) {
            qInfo() << "新客户端:" << connId;
        });

    QObject::connect(&server, &SocketServer::clientDisconnected,
        [](const QString& connId) {
            qInfo() << "客户端断开:" << connId;
        });

    // SocketServer 内部日志 → Qt 日志
    QObject::connect(&server, &SocketServer::logMessage,
        [](const QString& level, const QString& message) {
            if (level == "error" || level == "warn") qWarning().noquote() << "SocketServer:" << message;
            else                                     qInfo().noquote()    << "SocketServer:" << message;
        });

    // ── 启动服务 ────────────────────────────────────────

    if (!server.start()) {
        qCritical() << "回测引擎服务启动失败";
        return 1;
    }

    qInfo() << "========================================";
    qInfo() << "  乘风回测引擎服务 v1.0.0";
    qInfo() << "  监听: 127.0.0.1:" << port;
    qInfo() << "  可用策略:" << g_strategies.size();
    qInfo() << "========================================";

    // ── 进入事件循环 ────────────────────────────────────
    return app.exec();
}
