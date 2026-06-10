// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// MACD 曲线管理对话框 (v2) 实现
//   品种/交易中筛选 + 多周期全量计算 + macd.db 缓存 + 增量更新
//
// 架构:
//   MacdDialog (FramelessWindow) → UI 层
//   ├── MacdTableModel (QAbstractTableModel) → 虚拟渲染 12 列全景表格
//   ├── MacdCalcWorker (QObject) → 工作线程全周期计算
//   └── MacdStorage → macd.db SQLite 持久化
//
// 数据流:
//   合约 .db (K线) → computeMacd() → MacdStorage::saveResults() → macd.db
//   macd.db → storage_->loadResults() → MacdTableModel → QTableView

#include "macd_dialog.h"
#include "macd_table_model.h"
#include "macd_calc_worker.h"
#include "macd_chart_dialog.h"
#include "../core/data_reader.h"
#include "../core/contract_model.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QStatusBar>
#include <QProgressBar>
#include <QThread>
#include <QDir>
#include <QFileInfo>
#include <QDate>
#include <QFont>
#include "spdlog/spdlog.h"
#include <QMap>

// ═══════════════════════════════════════════
// 构造 & UI 搭建
// ═══════════════════════════════════════════

// 构造函数: 注册元类型, 初始化 macd.db 存储, 搭建 UI, 填充下拉列表
MacdDialog::MacdDialog(const QString& dataDir, QWidget* parent)
    : FramelessWindow("macd-dialog", parent),
      dataDir_(dataDir),
      storage_(nullptr)
{
    // 注册跨线程信号参数类型 (MacdCalcWorker → MacdDialog)
    qRegisterMetaType<QVector<MacdRow>>("QVector<MacdRow>");

    // 初始化 macd.db 存储 (dataDir/../macd/macd.db)
    QString macdDbPath = QDir(dataDir_).absoluteFilePath("../macd/macd.db");
    storage_ = new MacdStorage(macdDbPath);
    if (!storage_->init()) {
        spdlog::warn("MacdDialog: MACD 存储初始化失败");
    }

    setupUi();
    populateVarieties();
    populateContracts("全部品种", false);
}

MacdDialog::~MacdDialog() {
    delete storage_;
}

void MacdDialog::setupUi() {
    setWindowTitle("MACD 曲线管理 — 指数平滑异同移动平均线");
    setWindowIcon("📊");
    resize(1100, 700);
    setMinimumSize(800, 500);

    showStatusBar(true);
    statusBar()->showMessage("MACD = 2×(DIF−DEA)  |  金叉做多 / 死叉做空");

    // ═══════════════════════════════════════════
    // 上半部分：参数设置
    // ═══════════════════════════════════════════
    auto* paramsGroup = new QGroupBox("⚙️ MACD 参数设置", this);
    paramsGroup->setStyleSheet(R"(
        QGroupBox {
            color: #cdd6f4; font-size: 13px; font-weight: bold;
            border: 1px solid #313244; border-radius: 6px;
            margin-top: 12px; padding: 16px 12px 12px 12px;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 16px; padding: 0 8px;
        }
    )");

    // ── 通用 Combobox 样式 ──
    const QString comboStyle = R"(
        QComboBox {
            background: #242438; color: #cdd6f4; border: 1px solid #45475a;
            border-radius: 4px; padding: 4px 10px; font-size: 13px; font-weight: normal;
        }
        QComboBox:hover { border-color: #585b70; }
        QComboBox QAbstractItemView {
            background: #1e1e2e; color: #cdd6f4;
            selection-background-color: #363660; border: 1px solid #45475a;
        }
    )";

    // ── 通用 SpinBox 样式 ──
    const QString spinStyle = R"(
        QSpinBox {
            background: #242438; color: #cdd6f4; border: 1px solid #45475a;
            border-radius: 4px; padding: 4px 8px; font-size: 13px; font-weight: normal;
        }
        QSpinBox:hover { border-color: #585b70; }
    )";

    // ── 按钮样式 ──
    const QString btnStyle = R"(
        QPushButton {
            background: #363660; color: #cdd6f4; border: 1px solid #45475a;
            border-radius: 4px; padding: 6px 16px; font-size: 13px; font-weight: bold;
        }
        QPushButton:hover { background: #454590; border-color: #585b70; }
        QPushButton:pressed { background: #2e2e50; }
    )";

    // ── 标签样式 ──
    const QString lblStyle = "color: #a6adc8; font-size: 12px; font-weight: normal;";

    auto* paramsLayout = new QVBoxLayout(paramsGroup);
    paramsLayout->setSpacing(8);

    // ═══ 第一行：筛选 + 合约 + 计算按钮 ═══
    auto* row1 = new QHBoxLayout();
    row1->setSpacing(10);

    // ── 品种筛选 ──
    auto* varLabel = new QLabel("品种:", paramsGroup);
    varLabel->setStyleSheet(lblStyle);
    row1->addWidget(varLabel);

    varietyCombo_ = new QComboBox(paramsGroup);
    varietyCombo_->setMinimumWidth(100);
    varietyCombo_->setStyleSheet(comboStyle);
    row1->addWidget(varietyCombo_);

    // ── 仅交易中 ──
    tradingOnlyCheck_ = new QCheckBox("仅交易中", paramsGroup);
    tradingOnlyCheck_->setStyleSheet("color: #a6adc8; font-size: 12px;");
    row1->addWidget(tradingOnlyCheck_);

    // ── 合约选择 ──
    auto* contractLabel = new QLabel("合约:", paramsGroup);
    contractLabel->setStyleSheet(lblStyle);
    row1->addWidget(contractLabel);

    contractCombo_ = new QComboBox(paramsGroup);
    contractCombo_->setMinimumWidth(170);
    contractCombo_->setStyleSheet(comboStyle);
    row1->addWidget(contractCombo_);

    row1->addStretch();

    // ═══ 第二行：EMA 参数 + 计算按钮 ═══
    auto* row2 = new QHBoxLayout();
    row2->setSpacing(12);

    // ── 快线周期 ──
    auto* fastLabel = new QLabel("快线 EMA:", paramsGroup);
    fastLabel->setStyleSheet(lblStyle);
    row2->addWidget(fastLabel);

    fastSpin_ = new QSpinBox(paramsGroup);
    fastSpin_->setRange(2, 200);
    fastSpin_->setValue(6);
    fastSpin_->setFixedWidth(70);
    fastSpin_->setStyleSheet(spinStyle);
    row2->addWidget(fastSpin_);

    // ── 慢线周期 ──
    auto* slowLabel = new QLabel("慢线 EMA:", paramsGroup);
    slowLabel->setStyleSheet(lblStyle);
    row2->addWidget(slowLabel);

    slowSpin_ = new QSpinBox(paramsGroup);
    slowSpin_->setRange(3, 500);
    slowSpin_->setValue(7);
    slowSpin_->setFixedWidth(70);
    slowSpin_->setStyleSheet(spinStyle);
    row2->addWidget(slowSpin_);

    // ── 信号线周期 ──
    auto* sigLabel = new QLabel("信号线 EMA:", paramsGroup);
    sigLabel->setStyleSheet(lblStyle);
    row2->addWidget(sigLabel);

    signalSpin_ = new QSpinBox(paramsGroup);
    signalSpin_->setRange(2, 200);
    signalSpin_->setValue(4);
    signalSpin_->setFixedWidth(70);
    signalSpin_->setStyleSheet(spinStyle);
    row2->addWidget(signalSpin_);

    // 间距
    row2->addSpacing(24);

    // ── 计算按钮 ──
    calcBtn_ = new QPushButton("🔍 计算MACD", paramsGroup);
    calcBtn_->setCursor(Qt::PointingHandCursor);
    calcBtn_->setStyleSheet(btnStyle);
    row2->addWidget(calcBtn_);

    // ── 进度条（计算按钮后面，默认隐藏）──
    progressBar_ = new QProgressBar(paramsGroup);
    progressBar_->setRange(0, 100);
    progressBar_->setValue(0);
    progressBar_->setFixedWidth(180);
    progressBar_->setVisible(false);
    progressBar_->setStyleSheet(R"(
        QProgressBar {
            background: #1e1e2e; border: 1px solid #45475a; border-radius: 4px;
            text-align: center; color: #cdd6f4; font-size: 11px;
            max-height: 20px;
        }
        QProgressBar::chunk {
            background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
                stop:0 #454590, stop:1 #585b70);
            border-radius: 3px;
        }
    )");
    row2->addWidget(progressBar_);

    row2->addStretch();

    paramsLayout->addLayout(row1);
    paramsLayout->addLayout(row2);

    // ═══ 第三行：周期按钮组 ═══
    auto* row3 = new QHBoxLayout();
    row3->setSpacing(6);

    auto* periodLabel = new QLabel("周期:", paramsGroup);
    periodLabel->setStyleSheet(lblStyle);
    row3->addWidget(periodLabel);

    periodGroup_ = new QButtonGroup(this);
    periodGroup_->setExclusive(true);

    const QStringList periods = {"1min", "3min", "5min", "15min", "60min", "日线", "周线"};
    const QString periodBtnNormal = R"(
        QPushButton {
            background: #242438; color: #9399b2; border: 1px solid #45475a;
            border-radius: 4px; padding: 5px 12px; font-size: 12px;
        }
        QPushButton:hover { background: #313244; color: #cdd6f4; }
    )";
    const QString periodBtnChecked = R"(
        QPushButton {
            background: #363660; color: #cdd6f4; border: 1px solid #585b70;
            border-radius: 4px; padding: 5px 12px; font-size: 12px; font-weight: bold;
        }
        QPushButton:hover { background: #454590; }
    )";

    for (int i = 0; i < periods.size(); ++i) {
        auto* btn = new QPushButton(periods[i], paramsGroup);
        btn->setCheckable(true);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setStyleSheet(periodBtnNormal);
        periodGroup_->addButton(btn, i);
        row3->addWidget(btn);
        periodBtns_.append(btn);
    }
    periodBtns_[5]->setChecked(true);
    periodBtns_[5]->setStyleSheet(periodBtnChecked);
    // ── MACD 曲线图按钮 ──
    chartBtn_ = new QPushButton("📈 MACD曲线图", paramsGroup);
    chartBtn_->setCursor(Qt::PointingHandCursor);
    chartBtn_->setStyleSheet(btnStyle);
    row3->addWidget(chartBtn_);

    row3->addStretch();
    paramsLayout->addLayout(row3);

    // ── 统计标签 ──
    summaryLabel_ = new QLabel("请选择合约并点击「计算 MACD」", this);
    summaryLabel_->setStyleSheet("color: #6c7086; font-size: 12px; padding: 4px 12px;");

    // ═══════════════════════════════════════════
    // 下半部分：MACD 数据表格（QTableView + 虚拟渲染）
    // ═══════════════════════════════════════════
    tableView_ = new QTableView(this);
    tableView_->setObjectName("macdTable");
    tableModel_ = new MacdTableModel(this);
    tableView_->setModel(tableModel_);

    tableView_->setColumnWidth(0, 130);  // 日期
    tableView_->setColumnWidth(1, 80);   // 收盘价
    tableView_->setColumnWidth(2, 85);   // DIF
    tableView_->setColumnWidth(3, 85);   // DEA
    tableView_->setColumnWidth(4, 85);   // MACD柱
    // 信号列
    for (int i = 5; i < 12; ++i)
        tableView_->setColumnWidth(i, 75);

    tableView_->verticalHeader()->setDefaultSectionSize(28);
    tableView_->verticalHeader()->setVisible(false);

    tableView_->setSelectionBehavior(QAbstractItemView::SelectRows);
    tableView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    tableView_->setAlternatingRowColors(true);

    tableView_->setStyleSheet(R"(
        QTableView#macdTable {
            background: #1e1e2e;
            color: #cdd6f4;
            gridline-color: #313244;
            border: none;
            font-size: 12px;
        }
        QHeaderView::section {
            background: #181825;
            color: #a6adc8;
            font-weight: bold;
            font-size: 12px;
            padding: 5px 8px;
            border: none;
            border-bottom: 2px solid #313244;
        }
    )");

    // ── 布局 ──
    contentLayout()->addWidget(paramsGroup);
    contentLayout()->addWidget(summaryLabel_);
    contentLayout()->addWidget(tableView_, 1);

    // ═══════════════════════════════════════════
    // 信号连接 (仅按钮手动触发计算, 品种变更不自动计算)
    // ═══════════════════════════════════════════

    // 「计算 MACD」按钮 → 启动工作线程
    connect(calcBtn_, &QPushButton::clicked, this, &MacdDialog::onCalculate);

    // 周期按钮组 → 切换视图 (零延迟从缓存读取)
    connect(periodGroup_, QOverload<int>::of(&QButtonGroup::idClicked),
            this, &MacdDialog::onPeriodClicked);

    // 「MACD 曲线图」按钮 → 打开图表窗口
    connect(chartBtn_, &QPushButton::clicked, this, &MacdDialog::onShowChart);

    // 品种/交易中变更: 仅重建合约列表, 不自动触发计算 (避免频繁全量扫描)
    connect(varietyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &MacdDialog::onVarietyOrTradingChanged);
    connect(tradingOnlyCheck_, &QCheckBox::toggled,
            this, &MacdDialog::onVarietyOrTradingChanged);

    // EMA 参数范围校验: 保证 fast < slow
    connect(fastSpin_, &QSpinBox::editingFinished, this, [this]() {
        if (fastSpin_->value() >= slowSpin_->value())
            fastSpin_->setValue(slowSpin_->value() - 1);
    });
    connect(slowSpin_, &QSpinBox::editingFinished, this, [this]() {
        if (slowSpin_->value() <= fastSpin_->value())
            slowSpin_->setValue(fastSpin_->value() + 1);
    });
}

// ═══════════════════════════════════════════
// 品种下拉 & 合约列表填充
// ═══════════════════════════════════════════

// 扫描 dataDir 下的品种子目录, 填充品种下拉框
// 品种名通过 varietyNames() 映射为中文 (如 "fg" → "玻璃")
void MacdDialog::populateVarieties() {
    varietyCombo_->blockSignals(true);  // 阻止 currentIndexChanged 信号 (避免触发 onVarietyOrTradingChanged)
    varietyCombo_->clear();
    varietyCombo_->addItem("📋 全部品种", QStringLiteral("全部品种"));

    const auto varNames = varietyNames();
    QDir dataDir(dataDir_);
    for (const auto& varietyDir : dataDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        if (varNames.contains(varietyDir)) {
            QString display = QStringLiteral("📁 %1").arg(varNames.value(varietyDir));
            varietyCombo_->addItem(display, varietyDir);
        }
    }
    varietyCombo_->blockSignals(false);
}

void MacdDialog::populateContracts(const QString& variety, bool tradingOnly) {
    if (variety.isEmpty()) return;  // 初始调用填默认值
    // 记住当前选中
    QString prevPath = contractCombo_->currentData().toString();

    contractCombo_->blockSignals(true);
    contractCombo_->clear();

    const auto varNames = varietyNames();
    QDir dataDir(dataDir_);

    for (const auto& varietyDir : dataDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
        // 品种筛选
        if (variety != QStringLiteral("全部品种") && varietyDir != variety)
            continue;

        QString varDisplay = varNames.value(varietyDir, varietyDir.toUpper());
        QDir vd(dataDir_ + "/" + varietyDir);
        auto dbs = vd.entryList({"*.db"}, QDir::Files, QDir::Name);
        // 最新合约排在前面
        std::reverse(dbs.begin(), dbs.end());

        for (const auto& db : dbs) {
            QString dbPath = vd.absoluteFilePath(db);
            QString name   = QFileInfo(db).baseName();

            // 仅交易中 筛选
            if (tradingOnly && !isContractTrading(dbPath))
                continue;

            contractCombo_->addItem(
                QStringLiteral("📄 %1  %2").arg(varDisplay, name),
                dbPath);
        }
    }

    contractCombo_->blockSignals(false);

    // 恢复之前的选中
    if (!prevPath.isEmpty()) {
        int idx = contractCombo_->findData(prevPath);
        if (idx >= 0)
            contractCombo_->setCurrentIndex(idx);
        else if (contractCombo_->count() > 0)
            contractCombo_->setCurrentIndex(0);
    } else if (contractCombo_->count() > 0) {
        contractCombo_->setCurrentIndex(0);
    }
}

// ═══════════════════════════════════════════
// 判断合约是否仍在交易中
// ═══════════════════════════════════════════
// 优先级: ① 读取 contract_info 的 delist_date → ② 从合约代码后缀推断

bool MacdDialog::isContractTrading(const QString& dbPath) {
    DataReader reader(dbPath);
    if (!reader.isOpen()) return true; // 打不开就当在交易中

    auto info = reader.readContractInfo();
    if (info.delistDate.isEmpty()) return true;

    QDate delist = QDate::fromString(info.delistDate, "yyyy-MM-dd");
    if (!delist.isValid()) return true;

    return delist >= QDate::currentDate();
}

// ═══════════════════════════════════════════
// 获取当前选中的 ts_code
// ═══════════════════════════════════════════

QString MacdDialog::contractTsCode() const {
    QString dbPath = contractCombo_->currentData().toString();
    if (dbPath.isEmpty()) return {};
    return QFileInfo(dbPath).baseName();
}

// ═══════════════════════════════════════════
// Slots — 用户交互响应
// ═══════════════════════════════════════════

// 品种下拉或「仅交易中」勾选变化 → 重建合约列表 (不自动计算)
void MacdDialog::onVarietyOrTradingChanged() {
    QString var = varietyCombo_->currentData().toString();
    if (var.isEmpty()) var = QStringLiteral("全部品种");
    bool tradingOnly = tradingOnlyCheck_->isChecked();
    populateContracts(var, tradingOnly);
}

// 「计算 MACD」按钮槽 — 启动工作线程执行全周期计算
// 流程: 创建 MacdCalcWorker → moveToThread → 进度/完成/错误信号 → 清理线程
void MacdDialog::onCalculate() {
    QString dbPath = contractCombo_->currentData().toString();
    if (dbPath.isEmpty()) {
        statusBar()->showMessage("❌ 未找到合约数据", 3000);
        return;
    }

    int    fast = fastSpin_->value();
    int    slow = slowSpin_->value();
    int    sig  = signalSpin_->value();
    QString tsCode = contractTsCode();

    if (tsCode.isEmpty()) {
        statusBar()->showMessage("❌ 无法获取合约代码", 3000);
        return;
    }

    QDir dbDir = QFileInfo(dbPath).absoluteDir();
    QString variety = dbDir.dirName();
    QString macdDbPath = QDir(dataDir_).absoluteFilePath("../macd/macd.db");

    const QStringList allTfs = {"1min", "3min", "5min", "15min", "60min", "日线", "周线"};

    // 禁用 UI
    calcBtn_->setEnabled(false);
    progressBar_->setVisible(true);
    progressBar_->setValue(0);
    statusBar()->showMessage("正在全周期计算 MACD...");

    // 创建工作线程 (QThread + moveToThread 模式)
    auto* worker = new MacdCalcWorker(dbPath, tsCode, variety, allTfs,
                                       fast, slow, sig, macdDbPath);
    auto* thread = new QThread(this);

    worker->moveToThread(thread);  // 将 worker 移到子线程

    // 线程启动 → 执行 worker::process()
    connect(thread, &QThread::started, worker, &MacdCalcWorker::process);

    // 进度信号: 更新进度条和状态栏
    connect(worker, &MacdCalcWorker::periodProgress,
            this, [this](const QString& tf, int current, int total) {
        progressBar_->setValue(current * 100 / total);  // 7 周期 = 100%
        statusBar()->showMessage(
            QString("正在计算 %1 (%2/%3)...").arg(tf).arg(current).arg(total));
    });

    // 完成信号: 清理线程, 恢复 UI, 显示结果
    connect(worker, &MacdCalcWorker::allDone, this,
            [this, dbPath, tsCode, variety, thread, worker]() {
        thread->quit();
        thread->wait();
        worker->deleteLater();
        thread->deleteLater();

        // 恢复 UI
        calcBtn_->setEnabled(true);
        progressBar_->setVisible(false);

        int fast = fastSpin_->value();
        int slow = slowSpin_->value();
        int sig  = signalSpin_->value();

        // 从 macd.db 加载当前周期数据并显示 (displayResults 会加载全部周期缓存)
        if (storage_->hasResults(tsCode, currentTf_, fast, slow, sig)) {
            auto data = storage_->loadResults(tsCode, currentTf_, fast, slow, sig);
            displayResults(dbPath, tsCode, variety, currentTf_, fast, slow, sig, data, true);
        } else {
            tableModel_->setAllData(currentTf_, {});
            summaryLabel_->setText(QString("📄 %1 (%2) | 暂无数据")
                .arg(tsCode).arg(currentTf_));
            statusBar()->showMessage("✅ 全周期 MACD 计算完成", 5000);
        }
    });

    // 错误信号: 清理线程, 恢复 UI
    connect(worker, &MacdCalcWorker::errorOccurred, this,
            [this, thread, worker](const QString& msg) {
        thread->quit();
        thread->wait();
        worker->deleteLater();
        thread->deleteLater();

        calcBtn_->setEnabled(true);
        progressBar_->setVisible(false);
        statusBar()->showMessage(msg, 5000);
    });

    thread->start();  // 启动子线程, 自动调用 worker::process()
}

// ═══════════════════════════════════════════
// 周期按钮点击 — 切换 MACD 数据视图
// ═══════════════════════════════════════════
// 优先使用 cachedPeriodData_ 缓存 (零延迟), 无缓存时回退到 macd.db 存储

void MacdDialog::onPeriodClicked(int id) {
    const QStringList periods = {"1min", "3min", "5min", "15min", "60min", "日线", "周线"};
    if (id < 0 || id >= periods.size()) return;
    currentTf_ = periods[id];

    const QString normal = R"(QPushButton { background: #242438; color: #9399b2; border: 1px solid #45475a; border-radius: 4px; padding: 5px 12px; font-size: 12px; } QPushButton:hover { background: #313244; color: #cdd6f4; })";
    const QString checked = R"(QPushButton { background: #363660; color: #cdd6f4; border: 1px solid #585b70; border-radius: 4px; padding: 5px 12px; font-size: 12px; font-weight: bold; } QPushButton:hover { background: #454590; })";
    for (int i = 0; i < periodBtns_.size(); ++i)
        periodBtns_[i]->setStyleSheet(i == id ? checked : normal);

    // 切换数据：优先使用缓存的全部周期数据
    if (hasData_ && !cachedPeriodData_.isEmpty()) {
        tableModel_->setAllData(currentTf_, cachedPeriodData_);

        // 更新统计摘要
        QString tsCode = contractTsCode();
        int fast = fastSpin_->value(), slow = slowSpin_->value(), sig = signalSpin_->value();
        summaryLabel_->setText(QString("📄 %1 (%2) | MACD(%3,%4,%5) | 共 %6 条 | 🟢金叉: %7 | 🔴死叉: %8")
            .arg(tsCode).arg(currentTf_).arg(fast).arg(slow).arg(sig)
            .arg(tableModel_->rowCount())
            .arg(tableModel_->goldCrossCount()).arg(tableModel_->deathCrossCount()));
        return;
    }

    // 无缓存时回退到存储加载
    QString dbPath = contractCombo_->currentData().toString();
    QString tsCode = contractTsCode();
    if (dbPath.isEmpty() || tsCode.isEmpty()) return;

    int fast = fastSpin_->value();
    int slow = slowSpin_->value();
    int sig  = signalSpin_->value();

    if (storage_->hasResults(tsCode, currentTf_, fast, slow, sig)) {
        auto data = storage_->loadResults(tsCode, currentTf_, fast, slow, sig);
        QString variety = QFileInfo(dbPath).absoluteDir().dirName();
        displayResults(dbPath, tsCode, variety, currentTf_, fast, slow, sig, data, true);
    } else {
        tableModel_->setAllData(currentTf_, {});
        summaryLabel_->setText(QString("📄 %1 (%2) | 暂无缓存数据，请点击「计算MACD」")
            .arg(tsCode).arg(currentTf_));
    }
}

// ═══════════════════════════════════════════
// 结果展示 — 图表 & 表格
// ═══════════════════════════════════════════

// 「MACD 曲线图」按钮 — 打开 MacdChartDialog (QMdiArea 多周期子窗口)
void MacdDialog::onShowChart() {
    if (!hasData_ || cachedPeriodData_.isEmpty()) {
        statusBar()->showMessage("❌ 请先点击「计算MACD」", 3000);
        return;
    }

    QString tsCode = contractTsCode();
    int fast = fastSpin_->value();
    int slow = slowSpin_->value();
    int sig  = signalSpin_->value();

    auto* chartDlg = new MacdChartDialog(tsCode, cachedPeriodData_, fast, slow, sig);
    chartDlg->setAttribute(Qt::WA_DeleteOnClose);
    chartDlg->show();
}

// 显示 MACD 结果到表格和摘要标签
// 核心流程: ① 从 macd.db 加载所有周期数据 → ② 缓存到 cachedPeriodData_
//          ③ 设置到 tableModel → ④ 更新摘要标签
void MacdDialog::displayResults(const QString& dbPath, const QString& tsCode,
                                 const QString& variety, const QString& tf,
                                 int fast, int slow, int sig,
                                 const QVector<MacdRow>& data, bool fromCache) {
    Q_UNUSED(variety);

    // 从 macd.db 加载所有周期数据 (确保 worker 子线程的写入对主线程可见)
    QElapsedTimer loadTimer;
    loadTimer.start();
    storage_->checkpoint();  // WAL 模式 checkpoint, 刷新共享缓存
    QMap<QString, QVector<MacdRow>> allData;
    static const QStringList allTfs = {"1min","3min","5min","15min","60min","日线","周线"};
    for (const auto& t : allTfs) {
        if (storage_->hasResults(tsCode, t, fast, slow, sig)) {
            allData[t] = storage_->loadResults(tsCode, t, fast, slow, sig);
        }
    }
    // 确保当前周期数据也在 allData 中（data 参数即为当前周期数据）
    if (!allData.contains(tf) && !data.isEmpty()) {
        allData[tf] = data;
    }
    cachedPeriodData_ = allData;
    hasData_ = true;
    spdlog::debug("MACD displayResults 加载全周期数据耗时:{}ms", loadTimer.elapsed());

    // 设置到 model（显示当前周期K线+所有周期信号）
    QElapsedTimer modelTimer;
    modelTimer.start();
    tableModel_->setAllData(tf, allData);
    spdlog::debug("MACD setAllData 耗时:{}ms", modelTimer.elapsed());

    QString contractName = QFileInfo(dbPath).baseName();
    QString cacheTag = fromCache ? " [缓存]" : "";
    QString latestDif = data.isEmpty() ? "—" : QString::number(data.first().dif, 'f', 4);
    QString latestDea = data.isEmpty() ? "—" : QString::number(data.first().dea, 'f', 4);
    QString latestMacd= data.isEmpty() ? "—" : QString::number(data.first().macd, 'f', 4);

    summaryLabel_->setText(QString(
        "📄 %1 (%2)  |  MACD(%3,%4,%5)  |  共 %6 条%7  |  🟢金叉: %8  |  🔴死叉: %9  |  "
        "最新 DIF=%10  DEA=%11  MACD柱=%12")
        .arg(contractName)
        .arg(tf)
        .arg(fast).arg(slow).arg(sig)
        .arg(tableModel_->rowCount())
        .arg(cacheTag)
        .arg(tableModel_->goldCrossCount()).arg(tableModel_->deathCrossCount())
        .arg(latestDif)
        .arg(latestDea)
        .arg(latestMacd));

    statusBar()->showMessage(
        QString("✅ MACD 计算完成 — %1 | 数据量: %2 条%3")
            .arg(contractName).arg(tableModel_->rowCount()).arg(cacheTag),
        5000);
}

