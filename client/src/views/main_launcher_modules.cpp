// ==== main_launcher_modules.cpp ================================================
// MainLauncher 实现之一 — 模块分发路由
//
// 自 main_launcher.cpp 抽出: onModuleClicked() 路由 + 各模块窗口/对话框显示
// (showDataPanel / showBacktest / showQualityCheck / showMarketData)。

#include "main_launcher.h"
#include "contract_info_dialog.h"
#include "sync_log_dialog.h"
#include "backtest_control_dialog.h"
#include "quality_check_dialog.h"
#include "market_data_dialog.h"
#include "candlestick_pattern_dialog.h"
#include "macd_dialog.h"
#include "main_window.h"
#include "../network/server_connector.h"
#include <QStatusBar>
#include <QMessageBox>
#include <QInputDialog>
#include <QProcess>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFileInfo>
#include <QDir>
#include <QApplication>
#include <QTimer>
#include "spdlog/spdlog.h"


// ═══════════════════════════════════════════════════════════════════════════
// ── 模块分发路由 ─────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════
// 模块分发是 MainLauncher 的核心职责之一。
// 手风琴导航面板中的每个子模块对应一个唯一的 moduleId 字符串。
// 当用户点击导航项时，AccordionPanel 发射 moduleClicked(moduleId) 信号，
// 本方法根据 moduleId 路由到对应的子窗口/对话框创建与显示逻辑。
//
// 分发策略：
//   • 对话框型模块：创建 QDialog 子类，设置 WA_DeleteOnClose 自动清理
//   • 窗口型模块：MainWindow（单例，show+raise 激活）
//   • 开发中模块：弹出提示信息对话框
// ──────────────────────────────────────────────────────────────────────────

void MainLauncher::onModuleClicked(const QString& moduleId) {
    statusBar()->showMessage(QString("启动: %1").arg(moduleId));

    // ── 合约视图（K线图表）→ 显示数据面板 ─────────────────────────────
    if (moduleId == "contract-viewer") {
        showDataPanel();
    }
    // ── 合约信息对话框 ────────────────────────────────────────────────
    else if (moduleId == "contract-info") {
        // 创建合约信息对话框，显示品种和合约列表
        auto* dlg = new ContractInfoDialog(dataDir_);
        // 双击合约时：打开数据面板并自动选中该合约
        connect(dlg, &ContractInfoDialog::contractDoubleClicked, this,
            [this](const QString& dbPath, const QString& name) {
                showDataPanel();
                if (dataPanelWindow_)
                    dataPanelWindow_->selectContract(dbPath, name);
            });
        dlg->show();
    }
    // ── 同步日志对话框 ────────────────────────────────────────────────
    else if (moduleId == "sync-log") {
        auto* dlg = new SyncLogDialog();
        dlg->show();
    }
    // ── 质量检查对话框 ────────────────────────────────────────────────
    else if (moduleId == "quality-check") {
        showQualityCheck();
    }
    // ── 行情数据管理对话框 ────────────────────────────────────────────
    else if (moduleId == "market-data") {
        showMarketData();
    }
    // ── 蜡烛图型态识别对话框 ──────────────────────────────────────────
    else if (moduleId == "candlestick-pattern") {
        auto* dlg = new CandlestickPatternDialog();
        dlg->setAttribute(Qt::WA_DeleteOnClose);  // 关闭时自动释放内存
        dlg->show();
    }
    // ── 回测服务控制对话框 ────────────────────────────────────────────
    else if (moduleId == "backtest-server-ctl") {
        // 查找 backtest-server 可执行文件
        QString btPath = QApplication::applicationDirPath() + "/../backtest/build/backtest-server";
        if (!QFileInfo::exists(btPath))
            btPath = "/opt/chengfeng/backtest/build/backtest-server";
        auto* dlg = new BacktestControlDialog(btPath);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    }
    // ── 策略编辑（启动均线回测）───────────────────────────────────────
    else if (moduleId == "strategy-editor") {
        showBacktest("ma_cross");
    }
    // ── 以下四个模块尚未实现，仅弹出开发中提示 ────────────────────────
    else if (moduleId == "strategy-run") {
        QMessageBox::information(this, "提示", "策略启动模块开发中...");
    } else if (moduleId == "strategy-library") {
        QMessageBox::information(this, "提示", "策略库模块开发中...");
    } else if (moduleId == "backtest-morph") {
        QMessageBox::information(this, "提示", "形态回测模块开发中...");
    } else if (moduleId == "backtest-analysis") {
        QMessageBox::information(this, "提示", "回测分析模块开发中...");
    }
    // ── K线图表（策略研究入口）→ 复用数据面板 ──────────────────────────
    else if (moduleId == "kline-chart") {
        showDataPanel();
    }
    // ── MACD 管理对话框 ───────────────────────────────────────────────
    else if (moduleId == "macd-manager") {
        auto* dlg = new MacdDialog(dataDir_);
        dlg->setAttribute(Qt::WA_DeleteOnClose);
        dlg->show();
    }
    // ── 重新构建提示 ─────────────────────────────────────────────────
    else if (moduleId == "build-all") {
        QMessageBox::information(this, "提示",
            "请在终端执行:\ncd data-panel && cmake -B build && cmake --build build");
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 数据面板窗口管理 ─────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 显示数据面板窗口（合约浏览 + K线图表 + 信息面板的三栏式界面）
// 采用单例模式：首次调用时创建 MainWindow 实例并缓存到 dataPanelWindow_，
// 后续调用仅 raise（提升到最前）+ activateWindow（激活窗口焦点）。
// 注意：设置 WA_DeleteOnClose 为 false，防止关闭窗口时实例被销毁，
//       这样重新打开时可以复用已有的窗口状态（包括已加载的合约数据）。
void MainLauncher::showDataPanel() {
    if (!dataPanelWindow_) {
        dataPanelWindow_ = new MainWindow(dataDir_, nullptr);
        dataPanelWindow_->setAttribute(Qt::WA_DeleteOnClose, false);
    }
    dataPanelWindow_->show();
    dataPanelWindow_->raise();          // 提升到 Z 轴最上层
    dataPanelWindow_->activateWindow(); // 激活窗口，获得键盘焦点
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 均线回测流程 ─────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════
// showBacktest 实现完整的均线交叉策略回测流程：
//
//   流程概述：
//     [Step 1] 定位 backtest-server 可执行文件
//     [Step 2] 查找默认合约（FU 品种最近月份合约）
//     [Step 3] 弹窗输入策略参数（快线周期、慢线周期、初始资金）
//     [Step 4] TCP 探测回测引擎是否运行（127.0.0.1:9528）
//              ├── 已运行 → 直接发送 JSON 回测请求
//              └── 未运行 → QProcess 启动回测引擎 → 延迟 2s 发送请求
//     [Step 5] 接收回测结果 JSON → 解析 → 弹窗显示 HTML 回测报告
// ──────────────────────────────────────────────────────────────────────────

void MainLauncher::showBacktest(const QString& strategy) {
    // ── Step 1：定位 backtest-server 可执行文件 ────────────────────────
    // 优先从应用目录相对路径查找，回退到编译期已知绝对路径
    QString appDir = QApplication::applicationDirPath();
    QStringList btCandidates = {
        appDir + "/../backtest/build/backtest-server",
        "/opt/chengfeng/backtest/build/backtest-server",
    };
    QString btPath;
    for (const auto& p : btCandidates) {
        if (QFileInfo::exists(p)) { btPath = QFileInfo(p).absoluteFilePath(); break; }
    }
    if (btPath.isEmpty()) {
        QMessageBox::warning(this, "回测失败",
            "找不到回测引擎 (backtest-server)\n请先编译: cd backtest && cmake -B build && cmake --build build");
        return;
    }

    // ── Step 2: 查找默认合约（FU 品种中名称最大的 .db 文件，即最近月份）──
    QDir fuDir(dataDir_ + "/fu");
    QStringList dbs = fuDir.entryList({"FU*.db"}, QDir::Files, QDir::Name);
    if (dbs.isEmpty()) {
        QMessageBox::warning(this, "回测失败", "找不到 FU 合约数据");
        return;
    }
    QString defaultDb = fuDir.absoluteFilePath(dbs.last()); // .last() = 按名称排序最后 = 最近月份

    // ── Step 3: 弹窗输入策略参数 ──────────────────────────────────────
    bool ok;
    // 快线周期（默认 5，范围 [2, 200]）
    int fast = QInputDialog::getInt(this, "均线回测 — 参数", "快线周期:", 5, 2, 200, 1, &ok);
    if (!ok) return;

    // 慢线周期（默认 20，范围 [fast+1, 500]，确保慢线 > 快线）
    int slow = QInputDialog::getInt(this, "均线回测 — 参数", "慢线周期:", 20, fast + 1, 500, 1, &ok);
    if (!ok) return;

    // 初始资金（默认 100 万，输入单位为"万"，内部乘以 10000 转为元）
    double balance = QInputDialog::getDouble(this, "均线回测 — 参数",
        "初始资金(万):", 100, 1, 10000, 0, &ok);
    if (!ok) return;
    balance *= 10000;

    // ── Step 4: 定义发送回测请求的内部函数 ─────────────────────────────
    // 该 lambda 创建 TCP socket 连接回测引擎（127.0.0.1:9528），
    // 连接成功后发送 JSON 格式的回测请求，接收结果后解析显示
    auto sendBacktest = [this, defaultDb, strategy, fast, slow, balance]() {
        auto* sock = new QTcpSocket(this);
        QByteArray* buf = new QByteArray();  // 接收缓冲区（可能包含多行 JSON）

        // 连接成功 → 组装并发送回测请求 JSON
        QObject::connect(sock, &QTcpSocket::connected,
            [sock, defaultDb, strategy, fast, slow, balance]() {
                QJsonObject data;
                data["db"] = defaultDb;
                data["strategy"] = strategy;
                QJsonObject params;
                params["fast"] = fast;
                params["slow"] = slow;
                data["params"] = params;
                data["balance"] = balance;

                QJsonObject msg;
                msg["type"] = "run_backtest";
                msg["id"] = "bt1";
                msg["data"] = data;

                QJsonDocument doc(msg);
                sock->write(doc.toJson(QJsonDocument::Compact) + "\n");
                sock->flush();
            });

        // 接收数据 → 按行解析 JSON 响应
        // 回测引擎可能发送多行 JSON（type: "log" 用于进度，type: "result" 为最终结果）
        QObject::connect(sock, &QTcpSocket::readyRead,
            [this, sock, buf, fast, slow, defaultDb]() {
                buf->append(sock->readAll());
                while (buf->contains('\n')) {
                    int idx = buf->indexOf('\n');
                    QByteArray line = buf->left(idx);
                    buf->remove(0, idx + 1);

                    QJsonObject resp = QJsonDocument::fromJson(line).object();
                    QString type = resp["type"].toString();
                    QJsonObject d = resp["data"].toObject();

                    if (type == "result") {
                        // ── 回测完成：解析并显示结果 ─────────────────────
                        if (d["status"].toString() == "ok") {
                            QJsonObject s = d["summary"].toObject();
                            // 构建 HTML 格式的回测报告
                            QString html = QString(
                                "<h3>均线回测结果</h3>"
                                "<p><b>策略:</b> MA(%1,%2) | <b>合约:</b> %3</p>"
                                "<table width='100%'>"
                                "<tr><td>总盈亏</td><td align='right'><b>%4</b></td></tr>"
                                "<tr><td>胜率</td><td align='right'>%5%</td></tr>"
                                "<tr><td>交易笔数</td><td align='right'>%6</td></tr>"
                                "<tr><td>最大回撤</td><td align='right'>%7%</td></tr>"
                                "<tr><td>夏普比率</td><td align='right'>%8</td></tr>"
                                "<tr><td>最终权益</td><td align='right'>%9</td></tr>"
                                "</table>")
                                .arg(fast).arg(slow)
                                .arg(QFileInfo(defaultDb).baseName())
                                .arg(s["total_pnl"].toDouble(), 0, 'f', 2)
                                .arg(s["win_rate"].toDouble() * 100, 0, 'f', 1)
                                .arg(s["total_trades"].toInt())
                                .arg(s["max_drawdown"].toDouble() * 100, 0, 'f', 2)
                                .arg(s["sharpe_ratio"].toDouble(), 0, 'f', 2)
                                .arg(s["final_balance"].toDouble(), 0, 'f', 2);
                            QMessageBox::information(this, "回测完成", html);
                        } else {
                            QMessageBox::warning(this, "回测失败", d["detail"].toString());
                        }
                        sock->deleteLater();  // 结果已接收，清理 socket
                    } else if (type == "log") {
                        // 进度日志 → 显示在状态栏
                        statusBar()->showMessage(d["message"].toString(), 3000);
                    }
                }
            });

        // 连接错误处理
        QObject::connect(sock, &QTcpSocket::errorOccurred,
            [this, sock](QAbstractSocket::SocketError) {
                QMessageBox::warning(this, "回测失败",
                    "无法连接回测引擎 (127.0.0.1:9528)\n请确认服务已启动");
                sock->deleteLater();
            });

        sock->connectToHost("127.0.0.1", 9528);
    };

    // ── Step 5: 先探测 TCP 连接，再决定是否启动回测引擎 ────────────────
    auto* probe = new QTcpSocket(this);
    QObject::connect(probe, &QTcpSocket::connected,
        // 探测成功 → 引擎已在运行，直接发送回测请求
        [probe, sendBacktest]() {
            probe->disconnectFromHost();
            probe->deleteLater();
            sendBacktest();
        });
    QObject::connect(probe, &QTcpSocket::errorOccurred,
        // 探测失败 → 引擎未运行，先启动再发送请求
        [this, probe, btPath, sendBacktest](QAbstractSocket::SocketError) {
            probe->deleteLater();
            statusBar()->showMessage("正在启动回测引擎...");
            auto* proc = new QProcess(this);
            QObject::connect(proc, &QProcess::started,
                // QProcess::started → 进程已启动，但服务可能未就绪
                // 等待 2 秒后再发送请求，给引擎足够的初始化时间
                [this, sendBacktest]() {
                    statusBar()->showMessage("回测引擎启动中，请稍候...");
                    QTimer::singleShot(2000, this, sendBacktest);
                });
            QObject::connect(proc, &QProcess::errorOccurred,
                [this, proc](QProcess::ProcessError) {
                    QMessageBox::warning(this, "回测失败", "无法启动回测引擎");
                    proc->deleteLater();
                });
            proc->setProgram(btPath);
            proc->start();
        });
    probe->connectToHost("127.0.0.1", 9528);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 子模块窗口 ───────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 显示数据质量检查对话框
// 传入 dataDir_（合约数据库目录）和 serverConn_（服务端连接器），
// 质量检查对话框利用服务端进行数据完整性校验。
// 检查完成后（QDialog::finished 信号）在状态栏提示结果。
void MainLauncher::showQualityCheck() {
    auto* dlg = new QualityCheckDialog(dataDir_, serverConn_, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);

    // 检查完成时更新状态栏
    connect(dlg, &QDialog::finished, this, [this](int) {
        statusBar()->showMessage("质量检查完成", 5000);
    });

    dlg->show();
}

// 显示行情数据管理对话框
// 传入 serverConn_（用于行情数据下载）和 dataDir_（存储路径），
// 打开后自动调用 startScan() 开始扫描可用的行情数据。
void MainLauncher::showMarketData() {
    auto* dlg = new MarketDataDialog(serverConn_, dataDir_, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);
    dlg->show();
    dlg->startScan();  // 自动开始扫描，无需用户额外操作
}
