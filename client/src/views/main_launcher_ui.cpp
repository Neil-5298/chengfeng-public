// ==== main_launcher_ui.cpp =====================================================
// MainLauncher 实现之一 — 内容区 UI 构建
//
// 自 main_launcher.cpp 抽出: buildWelcomePage() 欢迎页 + buildAccordion() 手风琴导航。
// 与 main_launcher.cpp (窗口装配)、main_launcher_modules.cpp (模块分发)、
// main_launcher_server.cpp (服务端生命周期) 同属一个 MainLauncher 类。

#include "main_launcher.h"
#include "accordion_panel.h"
#include "main_window.h"
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QDir>
#include <QFileInfo>

// ═══════════════════════════════════════════════════════════════════════════
// ── 欢迎页构建 ───────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构建初始欢迎页面
// 包含：系统图标+名称、副标题、中文标语、系统统计卡片（品种数/合约数/引擎）、
//       操作引导提示（"从左侧导航选择模块开始"）
// 参数 dataDir: 合约数据库根目录，用于扫描文件系统统计品种和合约数量
void MainLauncher::buildWelcomePage(const QString& dataDir) {
    welcomePage_ = new QWidget(this);
    welcomePage_->setObjectName("welcomePage");

    auto* welcomeLayout = new QVBoxLayout(welcomePage_);
    welcomeLayout->setAlignment(Qt::AlignCenter);
    welcomeLayout->setSpacing(12);

    // 主标题：系统图标 + 中文名称
    auto* titleLabel = new QLabel("🌊 乘风系统", welcomePage_);
    titleLabel->setObjectName("welcomeTitle");
    titleLabel->setAlignment(Qt::AlignCenter);
    welcomeLayout->addWidget(titleLabel);

    // 副标题：英文名称
    auto* subtitle = new QLabel("ChengFeng Trading System", welcomePage_);
    subtitle->setObjectName("welcomeSubtitle");
    subtitle->setAlignment(Qt::AlignCenter);
    welcomeLayout->addWidget(subtitle);

    welcomeLayout->addSpacing(8);

    // 中文标语
    auto* desc = new QLabel("乘风破浪，顺势而为", welcomePage_);
    desc->setObjectName("welcomeDesc");
    desc->setAlignment(Qt::AlignCenter);
    welcomeLayout->addWidget(desc);

    welcomeLayout->addSpacing(24);

    // ── 系统统计卡片 ───────────────────────────────────────────────────
    // 扫描 dataDir 下的品种子目录，统计各品种的 .db 文件数量
    auto* statCard = new QWidget(welcomePage_);
    statCard->setObjectName("statCard");
    statCard->setFixedWidth(320);
    auto* statLayout = new QVBoxLayout(statCard);
    statLayout->setSpacing(8);

    // 局部辅助函数：向统计卡片添加一行（标签: 值）
    auto addStat = [&](const QString& label, const QString& value) {
        auto* row = new QHBoxLayout();
        auto* l = new QLabel(label, statCard);
        l->setStyleSheet("color: #6c7086; font-size: 13px;");
        auto* v = new QLabel(value, statCard);
        v->setStyleSheet("color: #cdd6f4; font-size: 14px; font-weight: bold;");
        v->setAlignment(Qt::AlignRight);
        row->addWidget(l);
        row->addWidget(v);
        statLayout->addLayout(row);
    };

    // 遍历数据目录，统计品种数量和合约数据库文件数量
    QDir d(dataDir);
    int varietyCount = 0, contractCount = 0;
    for (const auto& entry : d.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        int cnt = QDir(dataDir + "/" + entry).entryList({"*.db"}, QDir::Files).count();
        if (cnt > 0) { varietyCount++; contractCount += cnt; }
    }

    addStat("品种", QString::number(varietyCount));
    addStat("合约", QString::number(contractCount));
    addStat("数据引擎", "天勤 TQSDK");
    addStat("存储引擎", "SQLite3");

    // 卡片居中包装
    auto* cardWrapper = new QHBoxLayout();
    cardWrapper->setAlignment(Qt::AlignCenter);
    cardWrapper->addWidget(statCard);
    welcomeLayout->addLayout(cardWrapper);

    welcomeLayout->addSpacing(24);

    // 操作引导提示
    auto* hint = new QLabel("👈 从左侧导航选择模块开始", welcomePage_);
    hint->setStyleSheet("color: #585b70; font-size: 12px;");
    hint->setAlignment(Qt::AlignCenter);
    welcomeLayout->addWidget(hint);

    welcomeLayout->addStretch();
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 手风琴导航构建 ───────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构建手风琴面板的四大功能分组及子模块
// 分组结构说明：
//   📊 数据管理   — 合约信息查询、K线图表浏览、蜡烛图型态识别、数据质量检查、行情数据下载
//   📊 策略研究   — K线图表（策略可视化）、MACD 指标管理
//   🎯 回测系统管理 — 回测服务控制、策略编辑器、策略启动器、策略库、形态回测、回测分析报告
//   ⚙️ 系统工具   — 数据同步日志查看、项目重新编译
// 每个分组包含若干 ModuleItem（id + emoji图标 + 显示名称）
void MainLauncher::buildAccordion() {
    // ──  数据管理 ─────────────────────────────────────────────────────
    accordion_->addGroup("📊", "数据管理", {
        {"contract-info",        "📋", "合约信息"},
        {"contract-viewer",      "📈", "K线图表"},
        {"candlestick-pattern",  "🕯️", "蜡烛图型态"},
        {"quality-check",        "🔍", "质量检查"},
        {"market-data",          "📥", "行情数据"},
    });

    // ── 策略研究 ─────────────────────────────────────────────────────
    accordion_->addGroup("📊", "策略研究", {
        {"kline-chart",   "🕯️", "K线图表"},
        {"macd-manager",  "📉", "MACD管理"},
    });

    // ── 回测系统管理 ─────────────────────────────────────────────────
    //  注意: "回测服务" 控制 backtest-server 进程
    accordion_->addGroup("🎯", "回测系统管理", {
        {"backtest-server-ctl", "⚡",  "回测服务"},
        {"strategy-editor",     "✏️",  "策略编辑"},
        {"strategy-run",        "▶️",  "策略启动"},
        {"strategy-library",    "📚",  "策略库"},
        {"backtest-morph",      "🕯️", "形态回测"},
        {"backtest-analysis",   "📊",  "回测分析"},
    });

    // ── 系统工具 ─────────────────────────────────────────────────────
    accordion_->addGroup("⚙️", "系统工具", {
        {"sync-log",  "🔄", "同步日志"},
        {"build-all", "🔨", "重新构建"},
    });
}
