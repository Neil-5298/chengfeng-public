// ═══════════════════════════════════════════════════════════════
// client/src/views/quality_check_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// 质量检查弹窗实现 — 从 manager.db 汇总库秒加载 + 数据补齐
//
// 架构:
//   QualityCheckDialog (QDialog)
//   ├── manager.db → SQLite 直接读取 (contract_status 表)
//   ├── main_force_mapping.db → 主力合约映射 (用于「主力合约」筛选)
//   └── QProcess → Python 增量更新脚本 (数据补齐)
//
// 数据流:
//   服务端刷新 → manager.db → doScan() → QTableWidget
//   数据补齐 → incremental_update.py → 服务端刷新 → doScan()

#include "quality_check_dialog.h"
#include "sqlite3.h"
#include "network/server_connector.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QDir>
#include <QFileInfo>
#include <QDate>
#include <QApplication>
#include <QProgressBar>
#include <QProcess>
#include <QTcpSocket>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QTimer>

using namespace chengfeng;

static QMap<QString, QString> varietyNames() {
    return {{"fu","燃料油"},{"ma","甲醇"},{"sc","原油"},{"rb","螺纹钢"},
            {"hc","热卷"},{"bu","沥青"},{"ao","氧化铝"},{"cf","棉花"},
            {"sa","纯碱"},{"fg","玻璃"},{"c","玉米"},{"pp","聚丙烯"}};
}

static QString findMainForceDb(const QString& dataDir) {
    QStringList candidates = {
        dataDir + "/main_force_mapping.db",
        dataDir + "/../main_force_mapping.db",
        "/opt/chengfeng/data/tqsdk/main_force_mapping.db",
    };
    for (const auto& p : candidates)
        if (QFileInfo::exists(p)) return p;
    return {};
}

static bool isContractTrading(const QString& contract, const QString& delistDate) {
    if (!delistDate.isEmpty()) {
        QDate delist = QDate::fromString(delistDate.left(10), "yyyy-MM-dd");
        if (delist.isValid()) return delist >= QDate::currentDate();
    }
    QString numPart;
    for (int i = 0; i < contract.length(); i++) {
        if (contract[i].isDigit()) { numPart = contract.mid(i); break; }
    }
    if (numPart.length() >= 4) {
        int y = numPart.left(2).toInt();
        int m = numPart.mid(2, 2).toInt();
        y = (y < 70) ? 2000 + y : 1900 + y;
        QDate inferred(y, m, 1);
        inferred = QDate(y, m, inferred.daysInMonth());
        return inferred >= QDate::currentDate();
    }
    return true;
}

// ── 查找 manager.db 路径 ────────────────

static QString findQualityDb(const QString& dataDir) {
    QStringList candidates = {
        dataDir + "/../../data/manager.db",
        "/opt/chengfeng/data/manager.db",
    };
    for (const auto& p : candidates) {
        QFileInfo fi(p);
        if (fi.exists()) return fi.absoluteFilePath();
    }
    return {};
}

// ═══════════════════════════════════════════════

// 构造: 搭建 UI, 延迟 100ms 自动扫描 (等对话框完全显示后再加载)
QualityCheckDialog::QualityCheckDialog(const QString& dataDir,
                                       ServerConnector* conn, QWidget* parent)
    : QDialog(parent), dataDir_(dataDir), serverConn_(conn)
{
    setupUi();
    QTimer::singleShot(100, this, &QualityCheckDialog::doScan);
}

void QualityCheckDialog::setupUi() {
    setWindowTitle("质量检查");
    setMinimumSize(1000, 600);
    resize(1120, 680);
    setStyleSheet(R"(
        QDialog { background: #1e1e2e; }
        QLabel { color: #cdd6f4; }
        QTableWidget {
            background: #181825; color: #cdd6f4;
            gridline-color: #313244; border: 1px solid #313244;
            font-size: 12px;
        }
        QTableWidget::item { padding: 2px 6px; }
        QTableWidget::item:selected { background: #363660; }
        QHeaderView::section {
            background: #181825; color: #a6adc8;
            border: none; border-bottom: 1px solid #45475a;
            padding: 4px 6px; font-weight: bold; font-size: 12px;
        }
        QComboBox {
            background: #242438; color: #cdd6f4;
            border: 1px solid #45475a; border-radius: 4px;
            padding: 4px 8px; font-size: 12px;
        }
        QComboBox::drop-down { border: none; }
        QComboBox QAbstractItemView {
            background: #1e1e2e; color: #cdd6f4;
            selection-background-color: #363660;
        }
        QCheckBox { color: #a6adc8; font-size: 12px; }
    )");

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    // ── 工具栏 ──
    auto* toolbar = new QWidget(this);
    auto* tbLayout = new QHBoxLayout(toolbar);
    tbLayout->setContentsMargins(8, 6, 8, 6);
    tbLayout->setSpacing(6);

    refreshBtn_ = new QPushButton("🔄 刷新", toolbar);
    refreshBtn_->setFixedWidth(80);
    refreshBtn_->setStyleSheet("QPushButton{background:#242438;color:#a6adc8;border:1px solid #45475a;border-radius:4px;padding:4px 8px;} QPushButton:hover{background:#313244;}");
    tbLayout->addWidget(refreshBtn_);

    mainForceBtn_ = new QPushButton("🏆 主力合约", toolbar);
    mainForceBtn_->setFixedWidth(100);
    mainForceBtn_->setCheckable(true);
    mainForceBtn_->setStyleSheet("QPushButton{background:#242438;color:#a6adc8;border:1px solid #45475a;border-radius:4px;padding:4px 8px;} QPushButton:checked{background:#3a3a20;color:#f0d060;font-weight:bold;}");
    tbLayout->addWidget(mainForceBtn_);

    tradingBtn_ = new QPushButton("📈 交易中", toolbar);
    tradingBtn_->setFixedWidth(90);
    tradingBtn_->setCheckable(true);
    tradingBtn_->setStyleSheet("QPushButton{background:#242438;color:#a6adc8;border:1px solid #45475a;border-radius:4px;padding:4px 8px;} QPushButton:checked{background:#2a3a2a;color:#60d060;font-weight:bold;}");
    tbLayout->addWidget(tradingBtn_);

    tbLayout->addSpacing(12);

    varietyCombo_ = new QComboBox(toolbar);
    varietyCombo_->setFixedWidth(100);
    varietyCombo_->addItem("全部品种");
    auto names = varietyNames();
    for (auto it = names.begin(); it != names.end(); ++it)
        varietyCombo_->addItem(it.value(), it.key());
    tbLayout->addWidget(varietyCombo_);

    onlyProblemsCheck_ = new QCheckBox("仅有问题", toolbar);
    tbLayout->addWidget(onlyProblemsCheck_);

    tbLayout->addSpacing(12);
    repairBtn_ = new QPushButton("📥 数据补齐", toolbar);
    repairBtn_->setFixedWidth(100);
    repairBtn_->setStyleSheet("QPushButton{background:#2a3a2a;color:#a6e0a6;border:1px solid #3a5a3a;border-radius:4px;padding:4px 8px;} QPushButton:hover{background:#345034;} QPushButton:disabled{background:#242438;color:#585870;}");
    tbLayout->addWidget(repairBtn_);

    repairProgress_ = new QProgressBar(toolbar);
    repairProgress_->setFixedWidth(180);
    repairProgress_->setMaximum(100);
    repairProgress_->setValue(0);
    repairProgress_->setVisible(false);
    tbLayout->addWidget(repairProgress_);

    statusLabel_ = new QLabel("就绪", toolbar);
    tbLayout->addWidget(statusLabel_);

    tbLayout->addStretch();

    // ── 表格 ──
    table_ = new QTableWidget(this);
    table_->setColumnCount(10);
    table_->setHorizontalHeaderLabels({
        "合约", "品种", "上市日期", "退市日期", "日线数", "日线开始",
        "日线结束", "分钟线数", "分钟线开始", "分钟线结束"
    });
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setAlternatingRowColors(true);
    table_->verticalHeader()->setVisible(false);
    table_->setColumnWidth(0, 90);
    table_->setColumnWidth(1, 70);
    table_->setColumnWidth(2, 100);
    table_->setColumnWidth(3, 100);
    table_->setColumnWidth(4, 70);
    table_->setColumnWidth(5, 100);
    table_->setColumnWidth(6, 100);
    table_->setColumnWidth(7, 80);
    table_->setColumnWidth(8, 100);
    table_->setColumnWidth(9, 100);

    layout->addWidget(toolbar);
    layout->addWidget(table_, 1);

    // ── 信号 ──
    connect(refreshBtn_, &QPushButton::clicked, this, &QualityCheckDialog::onRefresh);
    connect(varietyCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &QualityCheckDialog::onVarietyChanged);
    connect(onlyProblemsCheck_, &QCheckBox::toggled, this, &QualityCheckDialog::onOnlyProblemsToggled);
    connect(mainForceBtn_, &QPushButton::toggled, this, &QualityCheckDialog::onMainForceToggled);
    connect(tradingBtn_, &QPushButton::toggled, this, &QualityCheckDialog::onTradingToggled);
    connect(repairBtn_, &QPushButton::clicked, this, &QualityCheckDialog::onRepair);
}

// ── 扫描: 从 manager.db 直接读取, 秒开 ─────

void QualityCheckDialog::doScan() {
    if (scanning_) return;
    scanning_ = true;
    refreshBtn_->setEnabled(false);
    repairBtn_->setEnabled(false);
    statusLabel_->setText("读取汇总库...");

    records_.clear();

    QString qdbPath = findQualityDb(dataDir_);
    if (qdbPath.isEmpty()) {
        statusLabel_->setText("⚠️ 未找到 manager.db — 请先通过服务端刷新质量数据库");
        scanning_ = false;
        refreshBtn_->setEnabled(true);
        repairBtn_->setEnabled(true);
        return;
    }

    int flags = SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX;
    sqlite3* qdb = nullptr;
    if (sqlite3_open_v2(qdbPath.toUtf8().constData(), &qdb, flags, nullptr) != SQLITE_OK) {
        sqlite3_close(qdb);  // 打开失败时句柄仍被分配，必须关闭以免泄漏
        statusLabel_->setText("⚠️ 无法打开 manager.db");
        scanning_ = false;
        refreshBtn_->setEnabled(true);
        repairBtn_->setEnabled(true);
        return;
    }

    const char* sql =
        "SELECT variety, contract, variety_name, list_date, delist_date, "
        "daily_count, daily_start, daily_end, min1_count, min1_start, min1_end "
        "FROM contract_status ORDER BY variety, contract";

    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(qdb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QcRecord r;
            auto readTxt = [stmt](int col) -> QString {
                auto* t = reinterpret_cast<const char*>(sqlite3_column_text(stmt, col));
                return t ? QString::fromUtf8(t) : QString();
            };
            r.variety      = readTxt(0);
            r.contract     = readTxt(1);
            r.varietyName  = readTxt(2);
            r.listDate     = readTxt(3);
            r.delistDate   = readTxt(4);
            r.dailyCount   = sqlite3_column_int(stmt, 5);
            r.dailyStart   = readTxt(6);
            r.dailyEnd     = readTxt(7);
            r.min1Count    = sqlite3_column_int(stmt, 8);
            r.min1Start    = readTxt(9);
            r.min1End      = readTxt(10);
            r.hasMin1      = r.min1Count > 0;
            r.isComplete   = r.hasMin1 && r.min1Count > 20000;
            records_.append(r);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(qdb);

    populateTable();
    applyFilters();

    scanning_ = false;
    refreshBtn_->setEnabled(true);
    repairBtn_->setEnabled(true);
    statusLabel_->setText(QString("完成 — %1 个合约 (汇总库)").arg(records_.size()));
}

void QualityCheckDialog::populateTable() {
    table_->setRowCount(0);
    table_->setRowCount(records_.size());

    for (int i = 0; i < records_.size(); i++) {
        const auto& r = records_[i];
        auto setCell = [&](int col, const QString& text) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            table_->setItem(i, col, item);
        };

        auto formatDate = [](const QString& s) {
            return s.length() >= 10 ? s.left(10) : (s.isEmpty() ? "—" : s);
        };

        setCell(0, r.contract);
        setCell(1, r.varietyName);
        setCell(2, formatDate(r.listDate));
        setCell(3, formatDate(r.delistDate));
        setCell(4, r.dailyCount > 0 ? QString::number(r.dailyCount) : "—");
        setCell(5, formatDate(r.dailyStart));
        setCell(6, formatDate(r.dailyEnd));
        setCell(7, r.hasMin1 ? QString::number(r.min1Count) : "—");
        setCell(8, formatDate(r.min1Start));
        setCell(9, formatDate(r.min1End));

        // 状态着色
        QColor statusColor;
        if (!r.hasMin1)
            statusColor = QColor("#f06060");
        else if (!r.isComplete)
            statusColor = QColor("#f0c060");
        else
            statusColor = QColor("#60d060");

        for (int col = 0; col < 10; col++) {
            if (auto* item = table_->item(i, col))
                item->setForeground(statusColor);
        }
    }
}

// ── 过滤 ──────────────────────────────────────

void QualityCheckDialog::applyFilters() {
    QString varietyFilter = varietyCombo_->currentData().toString();
    bool onlyProblems = onlyProblemsCheck_->isChecked();

    int visible = 0, ok = 0, warn = 0, err = 0;
    for (int i = 0; i < table_->rowCount(); i++) {
        const auto& r = records_[i];
        bool show = true;

        if (!varietyFilter.isEmpty() && r.variety != varietyFilter)
            show = false;

        if (onlyProblems && r.isComplete && r.hasMin1)
            show = false;

        if (show && mainForceActive_ && !mainForceContracts_.isEmpty()) {
            if (!mainForceContracts_.contains(r.contract))
                show = false;
        }

        if (show && tradingActive_) {
            if (!isContractTrading(r.contract, r.delistDate))
                show = false;
        }

        table_->setRowHidden(i, !show);
        if (show) {
            visible++;
            if (!r.hasMin1) err++;
            else if (!r.isComplete) warn++;
            else ok++;
        }
    }
    statusLabel_->setText(QString("显示 %1 | ✅%2 ⚠️%3 ❌%4").arg(visible).arg(ok).arg(warn).arg(err));
}

// ── 主力合约 ──────────────────────────────────

void QualityCheckDialog::loadMainForceContracts() {
    mainForceContracts_.clear();
    QString dbPath = findMainForceDb(dataDir_);
    if (dbPath.isEmpty()) return;

    sqlite3* db = nullptr;
    if (sqlite3_open_v2(dbPath.toUtf8().constData(), &db, SQLITE_OPEN_READONLY | SQLITE_OPEN_NOMUTEX, nullptr) != SQLITE_OK) {
        sqlite3_close(db);  // 打开失败时句柄仍被分配，必须关闭以免泄漏
        return;
    }

    const char* sql =
        "SELECT m.mapping_ts_code FROM mapping m "
        "INNER JOIN (SELECT variety, MAX(trade_date) AS max_date FROM mapping GROUP BY variety) latest "
        "ON m.variety = latest.variety AND m.trade_date = latest.max_date";
    sqlite3_stmt* stmt;
    if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK) {
        while (sqlite3_step(stmt) == SQLITE_ROW) {
            QString tsCode = QString::fromUtf8(
                reinterpret_cast<const char*>(sqlite3_column_text(stmt, 0)));
            QString code = tsCode.section('.', 0, 0);
            if (!code.isEmpty()) mainForceContracts_.insert(code);
        }
        sqlite3_finalize(stmt);
    }
    sqlite3_close(db);
}

void QualityCheckDialog::onMainForceToggled(bool checked) {
    mainForceActive_ = checked;
    if (checked && mainForceContracts_.isEmpty())
        loadMainForceContracts();
    applyFilters();
}

void QualityCheckDialog::onTradingToggled(bool checked) {
    tradingActive_ = checked;
    applyFilters();
}

// ── 刷新: 通过 socket 触发服务端重新扫描 ──────────

void QualityCheckDialog::onRefresh() {
    if (serverConn_ && serverConn_->isConnected()) {
        // 通过 socket 触发服务端刷新汇总库
        refreshBtn_->setEnabled(false);
        statusLabel_->setText("触发服务端刷新...");

        serverConn_->refreshQualityDb();

        // 等待 3 秒后重新加载本地 manager.db
        QTimer::singleShot(3000, this, [this]() {
            statusLabel_->setText("重新加载中...");
            doScan();
        });
    } else {
        // 无服务端连接，直接重新读本地汇总库
        doScan();
    }
}

void QualityCheckDialog::onVarietyChanged(int) {
    applyFilters();
}

void QualityCheckDialog::onOnlyProblemsToggled(bool) {
    applyFilters();
}

// ── 数据补齐: 补齐完成后自动触发刷新 ─────────────

void QualityCheckDialog::onRepair() {
    // 查找脚本和 Python
    QString scriptPath, pythonPath;
    QString appDir = QApplication::applicationDirPath();
    for (auto& p : {
        appDir + QStringLiteral("/../server/scripts/tqsdk/incremental_update.py"),
        appDir + QStringLiteral("/../../server/scripts/tqsdk/incremental_update.py"),
        QStringLiteral("/opt/chengfeng/server/scripts/tqsdk/incremental_update.py"),
    }) { if (QFileInfo::exists(p)) { scriptPath = p; break; } }
    for (auto& p : {
        appDir + QStringLiteral("/../.venv/bin/python"),
        QStringLiteral("/opt/chengfeng/.venv/bin/python"),
    }) { if (QFileInfo::exists(p)) { pythonPath = p; break; } }

    if (scriptPath.isEmpty() || pythonPath.isEmpty()) {
        statusLabel_->setText("❌ 找不到增量更新脚本或 Python 环境");
        return;
    }

    // UI 状态
    repairBtn_->setEnabled(false);
    repairProgress_->setVisible(true);
    repairProgress_->setValue(0);
    statusLabel_->setText("数据补齐中...");

    auto* proc = new QProcess(this);
    proc->setWorkingDirectory(QFileInfo(scriptPath).absolutePath());

    connect(proc, &QProcess::readyReadStandardOutput, [this, proc]() {
        QByteArray data = proc->readAllStandardOutput();
        QString text = QString::fromUtf8(data);
        statusLabel_->setText(text.trimmed().left(80));
        int v = repairProgress_->value();
        if (v < 90) repairProgress_->setValue(v + 5);
    });

    connect(proc, &QProcess::readyReadStandardError, [this, proc]() {
        QByteArray data = proc->readAllStandardError();
        QString text = QString::fromUtf8(data).trimmed();
        if (!text.isEmpty()) statusLabel_->setText(text.left(80));
    });

    connect(proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            [this, proc](int code, QProcess::ExitStatus) {
        repairProgress_->setVisible(false);
        repairBtn_->setEnabled(true);
        if (code == 0) {
            statusLabel_->setText("✅ 数据补齐完成，触发刷新...");
            repairProgress_->setValue(100);

            // 通过 socket 触发服务端刷新 manager.db
            if (serverConn_ && serverConn_->isConnected()) {
                serverConn_->refreshQualityDb();
                QTimer::singleShot(3000, this, &QualityCheckDialog::doScan);
            } else {
                // 无服务端，直接重新读本地
                QTimer::singleShot(500, this, &QualityCheckDialog::doScan);
            }
        } else {
            statusLabel_->setText(QString("❌ 数据补齐失败 (exit %1)").arg(code));
        }
        proc->deleteLater();
    });

    connect(proc, &QProcess::errorOccurred, [this, proc](QProcess::ProcessError) {
        repairProgress_->setVisible(false);
        repairBtn_->setEnabled(true);
        statusLabel_->setText("❌ 无法启动数据补齐脚本");
        proc->deleteLater();
    });

    proc->start(pythonPath, {scriptPath});
}
