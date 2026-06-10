// ==== contract_info_dialog.cpp ================================================
// 模块: 视图层 — 合约行情快照浏览器 (实现)
//
// 核心架构:
//   1. 全量并行扫描: MarketScanTask (QRunnable) + QThreadPool
//      - 线程池最多 8 线程, 按批次分配文件 (扫描逻辑见 market_scan_task.cpp)
//      - 每个线程直接调用 SQLite3 C API (只读, NOMUTEX)
//   2. 周期自动刷新: QTimer 每 1 秒增量更新
//      - refreshQuotes() 只读 daily 最新 1 行, 直接更新表格已有行
//      - 不重建表格, 保持用户滚动位置和排序状态
//   3. 多维筛选: 文本匹配 × 品种 × 主力合约 × 交易中
//      - 使用 QTableWidget::setRowHidden() 控制可见性
//      - 过滤条件独立叠加, 可任意组合
//
// 格式化/交易状态/颜色辅助函数见 contract_info_format.{h,cpp}。

#include "contract_info_dialog.h"
#include "contract_info_format.h"
#include "core/data_reader.h"
#include "sqlite3.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QStatusBar>
#include <QDir>
#include <QFileInfo>
#include <QApplication>
#include <QTimer>
#include <QLineEdit>
#include "spdlog/spdlog.h"
#include <QDate>

// ═══════════════════════════════════════════════════════════════
// ContractInfoDialog — 主对话框
// ═══════════════════════════════════════════════════════════════

ContractInfoDialog::ContractInfoDialog(const QString& dataDir, QWidget* parent)
    : FramelessWindow("contract-info", parent), dataDir_(dataDir)
{
    setupUi();
    // 延迟 50ms 启动扫描, 确保窗口先完成绘制
    QTimer::singleShot(50, this, &ContractInfoDialog::startScan);
}

// ── setupUi: 构建完整 UI ──────────────────────

void ContractInfoDialog::setupUi() {
    setWindowTitle("合约行情快照");
    setWindowIcon("📋");
    resize(1800, 680);
    setMinimumSize(1000, 400);

    showStatusBar(true);
    statusBar()->showMessage("就绪");

    // ── 工具栏: 控件按钮 + 筛选器 ──
    auto* toolbar = new QWidget(this);
    auto* tbLayout = new QHBoxLayout(toolbar);
    tbLayout->setContentsMargins(8, 6, 8, 6);

    // 行情刷新指示灯: 🟢(正常) / 🔴(异常) / ⚪(停止)
    indicatorLabel_ = new QLabel("⚪", toolbar);
    indicatorLabel_->setFixedWidth(36);
    indicatorLabel_->setStyleSheet("QLabel { font-size: 22px; }");
    indicatorLabel_->setToolTip("行情刷新状态");
    tbLayout->addWidget(indicatorLabel_);

    // 重新扫描按钮: 清空结果并重新并行扫描所有 .db 文件
    refreshBtn_ = new QPushButton("🔄 刷新", toolbar);
    refreshBtn_->setFixedWidth(80);
    tbLayout->addWidget(refreshBtn_);

    // 更新行情按钮: 触发外部 market_writer 脚本更新行情数据文件
    updateBtn_ = new QPushButton("📡 更新行情", toolbar);
    updateBtn_->setFixedWidth(100);
    tbLayout->addWidget(updateBtn_);

    // 自动刷新开关: 选中 = 每 1 秒自动读取最新行情 (默认开启)
    autoRefreshBtn_ = new QPushButton("⏱ 自动刷新", toolbar);
    autoRefreshBtn_->setFixedWidth(100);
    autoRefreshBtn_->setCheckable(true);
    autoRefreshBtn_->setChecked(true);
    autoRefreshBtn_->setStyleSheet(
        "QPushButton { background: #1a3a1a; color: #60d060; font-weight: bold; }");
    tbLayout->addWidget(autoRefreshBtn_);

    // 主力合约过滤: 从 main_force_mapping.db 读取最新主力合约列表
    mainForceBtn_ = new QPushButton("🏆 主力合约", toolbar);
    mainForceBtn_->setFixedWidth(100);
    mainForceBtn_->setCheckable(true);
    tbLayout->addWidget(mainForceBtn_);

    // 交易中合约过滤: 根据合约月度代码判断是否仍在交易
    tradingBtn_ = new QPushButton("📈 交易中", toolbar);
    tradingBtn_->setFixedWidth(90);
    tradingBtn_->setCheckable(true);
    tbLayout->addWidget(tradingBtn_);

    // 文本过滤: 实时匹配合约代码或品种名
    filterEdit_ = new QLineEdit(toolbar);
    filterEdit_->setPlaceholderText("🔍 过滤 (合约代码/品种名)...");
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->setFixedWidth(220);
    tbLayout->addWidget(filterEdit_);

    // 品种下拉筛选
    varietyCombo_ = new QComboBox(toolbar);
    varietyCombo_->setFixedWidth(100);
    varietyCombo_->addItem("全部品种");
    auto names = varietyNames();
    for (auto it = names.begin(); it != names.end(); ++it)
        varietyCombo_->addItem(it.value(), it.key());
    tbLayout->addWidget(varietyCombo_);

    // 状态标签 (扫描进度 / 结果显示)
    statusLabel_ = new QLabel("准备扫描...", toolbar);
    tbLayout->addWidget(statusLabel_);

    // 进度条 (扫描时显示)
    progressBar_ = new QProgressBar(toolbar);
    progressBar_->setFixedWidth(200);
    progressBar_->setMaximum(100);
    progressBar_->setValue(0);
    progressBar_->setVisible(false);
    tbLayout->addWidget(progressBar_);

    tbLayout->addStretch();

    // ── 行情表格: 17 列 ──
    table_ = new QTableWidget(this);
    table_->setObjectName("contractInfoTable");
    table_->setColumnCount(17);
    table_->setHorizontalHeaderLabels({
        "合约", "品种", "最新", "涨跌", "成交量", "涨跌%", "日持仓",
        "持仓量", "开盘", "昨结算", "昨收", "沉淀资金", "最高", "最低",
        "更新时间", "交易时间", "交易状态"
    });
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);   // 整行选中
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);    // 不可编辑
    table_->setAlternatingRowColors(true);
    table_->setSortingEnabled(false);         // 手动排序 (响应表头点击)
    table_->verticalHeader()->setVisible(false);

    // 预定义列宽 (总计 ≈ 1310px, 最后一列自适应)
    table_->setColumnWidth(0,  90);  // 合约
    table_->setColumnWidth(1,  70);  // 品种
    table_->setColumnWidth(2,  80);  // 最新
    table_->setColumnWidth(3,  70);  // 涨跌
    table_->setColumnWidth(4,  90);  // 成交量
    table_->setColumnWidth(5,  80);  // 涨跌%
    table_->setColumnWidth(6,  80);  // 日持仓
    table_->setColumnWidth(7,  80);  // 持仓量
    table_->setColumnWidth(8,  80);  // 开盘
    table_->setColumnWidth(9,  80);  // 昨结算
    table_->setColumnWidth(10, 80);  // 昨收
    table_->setColumnWidth(11, 90);  // 沉淀资金
    table_->setColumnWidth(12, 80);  // 最高
    table_->setColumnWidth(13, 80);  // 最低
    table_->setColumnWidth(14, 110); // 更新时间
    table_->setColumnWidth(15, 250); // 交易时间
    table_->setColumnWidth(16, 80);  // 交易状态

    contentLayout()->addWidget(toolbar);
    contentLayout()->addWidget(table_, 1);  // 表格填充剩余空间

    // ── 信号连接 ──
    // 扫描/更新按钮
    connect(refreshBtn_, &QPushButton::clicked, this, &ContractInfoDialog::startScan);
    connect(updateBtn_, &QPushButton::clicked, this, [this]() {
        // 仅在没有自动刷新时才手动刷新 (避免重复)
        if (!autoRefreshTimer_ || !autoRefreshTimer_->isActive()) {
            refreshQuotes();
        }
    });

    // 切换按钮
    connect(autoRefreshBtn_, &QPushButton::toggled,
            this, &ContractInfoDialog::onAutoRefreshToggled);
    connect(mainForceBtn_, &QPushButton::toggled,
            this, &ContractInfoDialog::onMainForceToggled);
    connect(tradingBtn_, &QPushButton::toggled,
            this, &ContractInfoDialog::onTradingToggled);

    // 过滤与排序
    connect(filterEdit_, &QLineEdit::textChanged, this, &ContractInfoDialog::onFilterChanged);
    connect(varietyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ContractInfoDialog::onVarietyChanged);
    connect(table_->horizontalHeader(), &QHeaderView::sectionClicked,
            this, &ContractInfoDialog::onHeaderClicked);

    // 双击合约行 → 发出信号供主窗口加载对应合约
    connect(table_, &QTableWidget::cellDoubleClicked, this, [this](int row, int /*col*/) {
        if (row < 0 || row >= results_.size()) return;
        const auto& s = results_[row];
        QString dbPath = dataDir_ + "/" + s.variety + "/" + s.contract + ".db";
        emit contractDoubleClicked(dbPath, s.name);
    });

    // ── 自动刷新定时器: 每 1 秒执行 refreshQuotes() ──
    autoRefreshTimer_ = new QTimer(this);
    autoRefreshTimer_->setInterval(1000);
    connect(autoRefreshTimer_, &QTimer::timeout, this, &ContractInfoDialog::refreshQuotes);
}

// ── 自动刷新控制 ──────────────────────────────

void ContractInfoDialog::onAutoRefreshToggled(bool checked) {
    if (checked) {
        autoRefreshTimer_->start();
        autoRefreshBtn_->setStyleSheet(
            "QPushButton { background: #1a3a1a; color: #60d060; font-weight: bold; }");
        refreshQuotes();  // 立即刷新一次
    } else {
        autoRefreshTimer_->stop();
        autoRefreshBtn_->setStyleSheet("");
        updateIndicator(false);
    }
}

// updateIndicator: 根据刷新状态更新指示灯
void ContractInfoDialog::updateIndicator(bool ok) {
    if (!autoRefreshTimer_ || !autoRefreshTimer_->isActive()) {
        indicatorLabel_->setText("⚪");  // 已停止
        indicatorLabel_->setToolTip("自动刷新已停止");
        return;
    }
    if (ok) {
        indicatorLabel_->setText("🟢");  // 正常
        indicatorLabel_->setToolTip("行情刷新正常");
    } else {
        indicatorLabel_->setText("🔴");  // 异常
        indicatorLabel_->setToolTip("行情刷新异常");
    }
}

// ── refreshQuotes: 1 秒定时增量刷新 ───────────
// 核心设计: 不重建表格, 原地更新已有行
//   - 遍历 results (全量快照)
//   - 跳过已退市合约
//   - 只读 daily 最新 1 行 (不更新 preClose)
//   - 直接 setText 更新对应表格行单元格
//   - 更新涨跌/交易状态的颜色

void ContractInfoDialog::refreshQuotes() {
    if (results_.isEmpty()) return;

    int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX;
    int successCount = 0;
    int activeCount  = 0;

    for (int i = 0; i < results_.size(); i++) {
        auto& s = results_[i];

        // 跳过已退市合约 (数据不再变化)
        if (s.tradingStatus == QString::fromUtf8("已退市"))
            continue;

        activeCount++;

        // 构造 db 路径
        QString dbPath = dataDir_ + "/" + s.variety + "/" + s.contract + ".db";
        if (!QFileInfo::exists(dbPath)) continue;

        sqlite3* db = nullptr;
        int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db, flags, nullptr);
        if (rc != SQLITE_OK) {
            if (db) sqlite3_close(db);
            continue;
        }

        sqlite3_exec(db, "PRAGMA synchronous=OFF", nullptr, nullptr, nullptr);
        sqlite3_exec(db, "PRAGMA journal_mode=OFF", nullptr, nullptr, nullptr);

        // 只读最新 1 行 (preClose 保持之前的扫描结果不变)
        const char* sql =
            "SELECT datetime, open, high, low, close, volume, open_oi "
            "FROM daily ORDER BY datetime DESC LIMIT 1";
        sqlite3_stmt* stmt = nullptr;
        bool gotRow = false;
        KLineData row;

        if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
            if (sqlite3_step(stmt) == SQLITE_ROW) {
                const char* dt = reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0));
                if (dt) row.datetime = QDateTime::fromString(
                    QString::fromUtf8(dt), "yyyy-MM-dd HH:mm:ss");
                row.open   = sqlite3_column_double(stmt, 1);
                row.high   = sqlite3_column_double(stmt, 2);
                row.low    = sqlite3_column_double(stmt, 3);
                row.close  = sqlite3_column_double(stmt, 4);
                row.volume = sqlite3_column_double(stmt, 5);
                row.openOi = sqlite3_column_double(stmt, 6);
                gotRow = true;
            }
            sqlite3_finalize(stmt);
        }
        sqlite3_close(db);

        if (!gotRow) continue;

        // ── 更新快照字段 ──
        s.hasData    = true;
        s.latestDate = row.datetime.toString("yyyy-MM-dd");
        s.latest     = row.close;
        s.volume     = row.volume;
        s.dayOi      = row.openOi;
        s.openOi     = row.openOi;
        s.open       = row.open;
        s.high       = row.high;
        s.low        = row.low;
        s.fund       = s.openOi * s.latest * s.multiplier / 10000.0;

        if (s.hasPreData) {
            s.change    = s.latest - s.preClose;
            s.changePct = (s.preClose > 0) ? (s.latest - s.preClose) / s.preClose * 100.0 : 0;
        }

        // 实时更新交易状态
        s.tradingStatus = computeTradingStatus(s.delistDate, s.exchange);

        successCount++;

        // 原地更新表格对应行 (不重建, 保持用户滚动位置)
        if (i < table_->rowCount() && !table_->isRowHidden(i)) {
            auto updateCell = [&](int col, const QString& text) {
                auto* item = table_->item(i, col);
                if (item) item->setText(text);
            };
            updateCell(2,  fmtPrice(s.latest, s.hasData));
            updateCell(3,  fmtChange(s.change, s.hasPreData));
            updateCell(4,  fmtVolume(s.volume, s.hasData));
            updateCell(5,  fmtChangePct(s.changePct, s.hasPreData));
            updateCell(6,  fmtVolume(s.dayOi, s.hasData));
            updateCell(7,  fmtVolume(s.openOi, s.hasData));
            updateCell(8,  fmtPrice(s.open, s.hasData));
            updateCell(11, fmtFund(s.fund, s.hasData));
            updateCell(12, fmtPrice(s.high, s.hasData));
            updateCell(13, fmtPrice(s.low, s.hasData));
            updateCell(14, s.hasData ? s.latestDate : QString::fromUtf8("—"));

            // 涨跌列颜色 (红涨绿跌)
            auto* chgItem = table_->item(i, 3);
            if (chgItem) {
                QColor c = changeColor(s.change);
                chgItem->setForeground(c.isValid() ? c : table_->palette().color(QPalette::Text));
            }
            auto* pctItem = table_->item(i, 5);
            if (pctItem) {
                QColor c = changeColor(s.changePct);
                pctItem->setForeground(c.isValid() ? c : table_->palette().color(QPalette::Text));
            }
            // 交易状态列颜色
            auto* stItem = table_->item(i, 16);
            if (stItem) {
                stItem->setText(s.tradingStatus);
                stItem->setForeground(statusColor(s.tradingStatus));
            }
        }
    }

    updateIndicator(successCount > 0);
}

// ── startScan: 启动全量并行扫描 ────────────────

void ContractInfoDialog::startScan() {
    // 取消之前的扫描任务
    cancelled_.storeRelease(1);
    QThreadPool::globalInstance()->waitForDone(3000);

    // 清空表格与结果
    table_->setRowCount(0);
    {
        QMutexLocker lock(&resultsMutex_);
        results_.clear();
    }
    cancelled_.storeRelease(0);
    progress_.storeRelease(0);

    // 显示进度条
    progressBar_->setVisible(true);
    progressBar_->setValue(0);
    statusLabel_->setText("扫描中...");
    refreshBtn_->setEnabled(false);
    updateBtn_->setEnabled(false);
    varietyCombo_->setCurrentIndex(0);  // 重置品种筛选

    // 收集所有 .db 文件路径
    QStringList allDbs;
    QDir base(dataDir_);
    auto names = varietyNames();
    for (const auto& v : names.keys()) {
        QDir vd(dataDir_ + "/" + v);
        for (const auto& f : vd.entryList({"*.db"}, QDir::Files, QDir::Name))
            allDbs.append(vd.absoluteFilePath(f));
    }

    totalFiles_ = allDbs.size();
    if (totalFiles_ == 0) {
        statusLabel_->setText("未找到合约数据");
        progressBar_->setVisible(false);
        refreshBtn_->setEnabled(true);
        return;
    }

    progressBar_->setMaximum(totalFiles_);

    // 分批分配给线程池 (最多 8 线程)
    int threadCount = qMin(QThread::idealThreadCount(), 8);
    int batchSize   = qMax(1, totalFiles_ / threadCount);

    auto varNames = varietyNames();
    for (int i = 0; i < totalFiles_; i += batchSize) {
        QStringList batch;
        for (int j = i; j < qMin(i + batchSize, totalFiles_); j++)
            batch.append(allDbs[j]);

        auto* task = new MarketScanTask(batch, &results_, &resultsMutex_,
                                        &progress_, &cancelled_, varNames);
        QThreadPool::globalInstance()->start(task);
    }

    // 启动进度轮询定时器 (80ms 间隔)
    if (!progressTimer_) {
        progressTimer_ = new QTimer(this);
        connect(progressTimer_, &QTimer::timeout, this, &ContractInfoDialog::onScanProgress);
    }
    progressTimer_->start(80);
}

// ── onScanProgress: 扫描进度轮询 ───────────────
// 当所有文件处理完毕时:
//   1. 按交易状态 × 品种 × 合约排序
//   2. 填充表格
//   3. 应用过滤条件
//   4. 启动自动刷新

void ContractInfoDialog::onScanProgress() {
    int current = progress_.loadAcquire();
    if (current > 0 && current <= totalFiles_) {
        progressBar_->setValue(current);
        statusLabel_->setText(QString("扫描中... %1/%2").arg(current).arg(totalFiles_));
    }

    if (current >= totalFiles_) {
        progressTimer_->stop();
        progressBar_->setVisible(false);
        refreshBtn_->setEnabled(true);
        updateBtn_->setEnabled(true);

        // ── 排序: 交易中 > 休市 > 退市, 同状态按品种+合约 ──
        std::sort(results_.begin(), results_.end(),
                  [](const MarketSnapshot& a, const MarketSnapshot& b) {
                      auto rank = [](const QString& s) {
                          if (s == QString::fromUtf8("交易中")) return 0;
                          if (s == QString::fromUtf8("休市"))  return 1;
                          return 2;
                      };
                      int ra = rank(a.tradingStatus);
                      int rb = rank(b.tradingStatus);
                      if (ra != rb) return ra < rb;
                      if (a.variety != b.variety) return a.variety < b.variety;
                      return a.contract > b.contract;  // 同品种同交易所: 合约号降序
                  });

        int withData = 0;
        for (const auto& s : results_) {
            if (s.hasData) withData++;
        }
        statusLabel_->setText(
            QString::fromUtf8("完成 — %1 个合约 | 有行情: %2")
                .arg(results_.size()).arg(withData));

        populateTable();

        if (mainForceActive_) {
            loadMainForceContracts();
            applyFilters();
        }
        if (tradingActive_ && !mainForceActive_) {
            applyFilters();
        }

        // 启动自动刷新 (如果开关已打开)
        if (autoRefreshBtn_->isChecked()) {
            autoRefreshTimer_->start();
            QTimer::singleShot(500, this, [this]() { refreshQuotes(); });
        }
    }
}

// ── populateTable: 从 results 填充 QTableWidget ──

void ContractInfoDialog::populateTable() {
    table_->setRowCount(0);
    table_->setRowCount(results_.size());

    for (int i = 0; i < results_.size(); i++) {
        const auto& s = results_[i];

        // 辅助: 创建不可编辑的 QTableWidgetItem, 默认右对齐
        auto makeItem = [](const QString& text, Qt::Alignment alignment = Qt::AlignRight | Qt::AlignVCenter) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            item->setTextAlignment(alignment);
            return item;
        };

        auto makeLeft = [&](const QString& text) {
            return makeItem(text, Qt::AlignLeft | Qt::AlignVCenter);
        };

        // 列 0: 合约代码 (左对齐)
        table_->setItem(i, 0, makeLeft(s.contract));
        // 列 1: 品种中文名
        table_->setItem(i, 1, makeLeft(varietyNames().value(s.variety, s.variety)));
        // 列 2: 最新价
        table_->setItem(i, 2, makeItem(fmtPrice(s.latest, s.hasData)));

        // 列 3: 涨跌 (带颜色)
        auto* changeItem = makeItem(fmtChange(s.change, s.hasPreData));
        QColor chgColor = changeColor(s.change);
        if (chgColor.isValid()) changeItem->setForeground(chgColor);
        table_->setItem(i, 3, changeItem);

        // 列 4: 成交量
        table_->setItem(i, 4, makeItem(fmtVolume(s.volume, s.hasData)));

        // 列 5: 涨跌百分比 (带颜色)
        auto* pctItem = makeItem(fmtChangePct(s.changePct, s.hasPreData));
        QColor pctColor = changeColor(s.changePct);
        if (pctColor.isValid()) pctItem->setForeground(pctColor);
        table_->setItem(i, 5, pctItem);

        // 列 6-13: 其他数值列
        table_->setItem(i, 6, makeItem(fmtVolume(s.dayOi, s.hasData)));
        table_->setItem(i, 7, makeItem(fmtVolume(s.openOi, s.hasData)));
        table_->setItem(i, 8, makeItem(fmtPrice(s.open, s.hasData)));
        table_->setItem(i, 9, makeItem(fmtPrice(s.preSettle, s.hasPreData)));
        table_->setItem(i, 10, makeItem(fmtPrice(s.preClose, s.hasPreData)));
        table_->setItem(i, 11, makeItem(fmtFund(s.fund, s.hasData)));
        table_->setItem(i, 12, makeItem(fmtPrice(s.high, s.hasData)));
        table_->setItem(i, 13, makeItem(fmtPrice(s.low, s.hasData)));

        // 列 14: 更新时间
        table_->setItem(i, 14, makeLeft(s.hasData ? s.latestDate : QString::fromUtf8("—")));
        // 列 15: 交易时间
        table_->setItem(i, 15, makeLeft(s.tradingHours.isEmpty() ? QString::fromUtf8("—") : s.tradingHours));

        // 列 16: 交易状态 (带颜色)
        auto* statusItem = makeLeft(s.tradingStatus);
        statusItem->setForeground(statusColor(s.tradingStatus));
        table_->setItem(i, 16, statusItem);
    }
}

// ── 过滤逻辑 ──────────────────────────────────

void ContractInfoDialog::onFilterChanged(const QString& /*text*/) {
    applyFilters();
}

void ContractInfoDialog::onVarietyChanged(int /*index*/) {
    applyFilters();
}

// isContractTrading: 判断合约是否仍在交易
//   1. 如有退市日期, 直接比较
//   2. 否则从合约代码提取月份信息推断到期日
static bool isContractTrading(const QString& contract, const QString& delistDate) {
    if (!delistDate.isEmpty()) {
        QDate delist = parseDate(delistDate);
        if (delist.isValid()) return delist >= QDate::currentDate();
    }
    // 从合约代码提取数字部分 (如 "FU2605" → "2605")
    QString numPart;
    for (int i = 0; i < contract.length(); i++) {
        if (contract[i].isDigit()) { numPart = contract.mid(i); break; }
    }
    if (numPart.length() >= 4) {
        int y = numPart.left(2).toInt();
        int m = numPart.mid(2, 2).toInt();
        if (m < 1 || m > 12) return true;  // 异常月份, 假设仍交易
        y = (y < 70) ? 2000 + y : 1900 + y;
        QDate inferred(y, m, 1);
        inferred = QDate(y, m, inferred.daysInMonth());  // 当月最后一天
        return inferred >= QDate::currentDate();
    }
    return true;
}

// ── loadMainForceContracts: 从映射数据库加载主力合约 ──
// 查询 logic: 取每个品种最新交易日期的 mapping_ts_code

void ContractInfoDialog::loadMainForceContracts() {
    mainForceContracts_.clear();

    // 尝试多个可能路径
    QStringList paths = {
        dataDir_ + "/main_force_mapping.db",
        dataDir_ + "/../main_force_mapping.db",
        QDir(dataDir_).absoluteFilePath("../../data/tqsdk/main_force_mapping.db")
    };

    QString dbPath;
    for (const auto& p : paths) {
        if (QFileInfo::exists(p)) { dbPath = p; break; }
    }
    if (dbPath.isEmpty()) {
        spdlog::debug("[ContractInfo] 未找到 main_force_mapping.db");
        return;
    }

    sqlite3* db = nullptr;
    int rc = sqlite3_open_v2(dbPath.toUtf8().constData(), &db,
                               SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr);
    if (rc != SQLITE_OK || !db) {
        if (db) sqlite3_close(db);
        spdlog::debug("[ContractInfo] 无法打开 main_force_mapping.db: {}", dbPath.toStdString());
        return;
    }

    // 子查询取最新 trade_date, 外层 JOIN 取完整行
    const char* sql =
        "SELECT m.variety, m.mapping_ts_code FROM mapping m "
        "INNER JOIN (SELECT variety, MAX(trade_date) AS max_date "
        "           FROM mapping GROUP BY variety) latest "
        "ON m.variety = latest.variety AND m.trade_date = latest.max_date";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QString tsCode = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 1)));
            // tsCode 形如 "FU2605.SHFE", 取 "." 前部分
            QString code = tsCode.section('.', 0, 0);
            if (!code.isEmpty()) mainForceContracts_.insert(code);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);

    spdlog::debug("[ContractInfo] 加载主力合约数: {}", mainForceContracts_.size());
}

// ── 主力/交易中切换 ──────────────────────────

void ContractInfoDialog::onMainForceToggled(bool checked) {
    mainForceActive_ = checked;
    if (checked && mainForceContracts_.isEmpty())
        loadMainForceContracts();  // 首次激活时加载
    if (checked) {
        mainForceBtn_->setStyleSheet(
            "QPushButton { background: #3a3a20; color: #f0d060; font-weight: bold; }");
    } else {
        mainForceBtn_->setStyleSheet("");
    }
    applyFilters();
}

void ContractInfoDialog::onTradingToggled(bool checked) {
    tradingActive_ = checked;
    if (checked) {
        tradingBtn_->setStyleSheet(
            "QPushButton { background: #2a3a2a; color: #60d060; font-weight: bold; }");
    } else {
        tradingBtn_->setStyleSheet("");
    }
    applyFilters();
}

// ── applyFilters: 四重过滤叠加 ─────────────────
// 过滤优先级: 品种 > 文本 > 主力 > 交易中
// 所有条件独立评估, 任一不满足即隐藏行

void ContractInfoDialog::applyFilters() {
    QString text    = filterEdit_->text().trimmed();
    QString variety = varietyCombo_->currentData().toString();

    for (int i = 0; i < results_.size(); i++) {
        const auto& s = results_[i];
        bool visible = true;

        // 条件 1: 品种筛选 (下拉框)
        if (!variety.isEmpty() && s.variety != variety)
            visible = false;

        // 条件 2: 文本过滤 (模糊匹配合约代码或品种名)
        if (visible && !text.isEmpty()) {
            bool match = s.contract.contains(text, Qt::CaseInsensitive) ||
                         s.name.contains(text, Qt::CaseInsensitive);
            if (!match) visible = false;
        }

        // 条件 3: 主力合约过滤
        if (visible && mainForceActive_ && !mainForceContracts_.isEmpty()) {
            if (!mainForceContracts_.contains(s.contract))
                visible = false;
        }

        // 条件 4: 交易中合约过滤
        if (visible && tradingActive_) {
            if (!isContractTrading(s.contract, s.delistDate))
                visible = false;
        }

        table_->setRowHidden(i, !visible);
    }

    // 更新状态栏统计
    int visibleCount = 0;
    for (int i = 0; i < table_->rowCount(); i++) {
        if (!table_->isRowHidden(i)) visibleCount++;
    }
    statusLabel_->setText(
        QString::fromUtf8("显示 %1 / %2 个合约").arg(visibleCount).arg(results_.size()));
}

// ── onHeaderClicked: 表头排序 ──────────────────
// 支持所有 17 列的升序/降序切换
// 排序后重建表格 + 重新应用过滤

void ContractInfoDialog::onHeaderClicked(int section) {
    static int lastSection = -1;
    static Qt::SortOrder order = Qt::AscendingOrder;

    // 同列重复点击 → 切换升/降序
    if (section == lastSection)
        order = (order == Qt::AscendingOrder) ? Qt::DescendingOrder : Qt::AscendingOrder;
    else
        order = Qt::AscendingOrder;

    lastSection = section;

    // 列值比较器 (lambda)
    auto cmp = [section](const MarketSnapshot& a, const MarketSnapshot& b) -> bool {
        switch (section) {
        case 0:  return a.contract      < b.contract;
        case 1:  return a.variety       < b.variety;
        case 2:  return a.latest        < b.latest;
        case 3:  return a.change        < b.change;
        case 4:  return a.volume        < b.volume;
        case 5:  return a.changePct     < b.changePct;
        case 6:  return a.dayOi         < b.dayOi;
        case 7:  return a.openOi        < b.openOi;
        case 8:  return a.open          < b.open;
        case 9:  return a.preSettle     < b.preSettle;
        case 10: return a.preClose      < b.preClose;
        case 11: return a.fund          < b.fund;
        case 12: return a.high          < b.high;
        case 13: return a.low           < b.low;
        case 14: return a.latestDate    < b.latestDate;
        case 15: return a.tradingHours  < b.tradingHours;
        case 16: return a.tradingStatus < b.tradingStatus;
        default: return a.contract      < b.contract;
        }
    };

    // 对主数据源排序
    if (order == Qt::AscendingOrder)
        std::sort(results_.begin(), results_.end(), cmp);
    else
        std::sort(results_.begin(), results_.end(), [&cmp](const MarketSnapshot& a, const MarketSnapshot& b) {
            return cmp(b, a);  // 反转比较器实现降序
        });

    // 重建表格并重新应用过滤
    populateTable();
    applyFilters();
}
