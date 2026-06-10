// ═══════════════════════════════════════════════════════════════
// client/src/views/market_data_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// 行情数据概览弹窗实现 — socket 通信版
//
// 架构:
//   MarketDataDialog (QDialog)
//   └── ServerConnector → socket 发送 data_stats 请求
//       → 接收 resultDataReceived 信号
//       → 解析 JSON → 填充 QTableWidget
//
// JSON 响应格式:
//   { "total_contracts": N, "total_daily_rows": N, "total_min1_rows": N,
//     "earliest_date": "yyyy-MM-dd", "latest_date": "yyyy-MM-dd",
//     "varieties": [{"code":"RB", "contracts":N, "daily_rows":N, ...}] }

#include "market_data_dialog.h"
#include "../network/server_connector.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QDateTime>
#include <QApplication>

// ── 构造: 暗色主题, 7 列表格, 连接刷新按钮 ──
MarketDataDialog::MarketDataDialog(chengfeng::ServerConnector* connector,
                                    const QString& dataDir,
                                    QWidget* parent)
    : QDialog(parent), connector_(connector), dataDir_(dataDir)
{
    setWindowTitle("行情数据概览");
    setMinimumSize(720, 520);
    resize(780, 560);
    setStyleSheet(R"(
        QDialog { background: #1e1e2e; }
        QLabel { color: #cdd6f4; }
        QTableWidget {
            background: #181825;
            alternate-background-color: #1e1e2e;
            color: #cdd6f4;
            gridline-color: #313244;
            border: 1px solid #313244;
            border-radius: 6px;
            font-size: 12px;
        }
        QTableWidget::item {
            padding: 4px 8px;
        }
        QTableWidget::item:selected {
            background: #45475a;
        }
        QHeaderView::section {
            background: #313244;
            color: #a6adc8;
            font-weight: bold;
            font-size: 12px;
            padding: 6px 8px;
            border: none;
            border-bottom: 1px solid #45475a;
            border-right: 1px solid #45475a;
        }
        QPushButton {
            background: #45475a;
            color: #cdd6f4;
            border: 1px solid #585b70;
            border-radius: 4px;
            padding: 6px 16px;
            font-size: 12px;
        }
        QPushButton:hover {
            background: #585b70;
        }
    )");

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);
    layout->setContentsMargins(16, 16, 16, 16);

    // ── 顶部：标题 + 时间戳 + 刷新按钮 ─────────
    auto* topRow = new QHBoxLayout();

    auto* title = new QLabel("📊 行情数据概览", this);
    title->setStyleSheet("font-size: 18px; font-weight: bold; color: #cdd6f4;");
    topRow->addWidget(title);

    topRow->addStretch();

    timestampLabel_ = new QLabel(this);
    timestampLabel_->setStyleSheet("color: #6c7086; font-size: 12px;");
    topRow->addWidget(timestampLabel_);

    refreshBtn_ = new QPushButton("🔄 刷新", this);
    topRow->addWidget(refreshBtn_);

    layout->addLayout(topRow);

    // ── 状态栏 ──────────────────────────────────
    statusLabel_ = new QLabel(this);
    statusLabel_->setStyleSheet("color: #f9e2af; font-size: 12px; padding-left: 4px;");
    layout->addWidget(statusLabel_);

    // ── 表格 ────────────────────────────────────
    table_ = new QTableWidget(0, 7, this);
    table_->setHorizontalHeaderLabels({
        "品种", "合约数", "日线总数", "分钟线总数",
        "最早日期", "最新日期", "状态"
    });
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(5, QHeaderView::ResizeToContents);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->verticalHeader()->setVisible(false);
    table_->setAlternatingRowColors(true);
    layout->addWidget(table_, 1);

    connect(refreshBtn_, &QPushButton::clicked, this, &MarketDataDialog::startScan);
}

// ── 启动扫描: 检查连接 → 发送 data_stats 请求 ──
void MarketDataDialog::startScan() {
    if (!connector_ || !connector_->isConnected()) {
        statusLabel_->setText("⚠️ 服务端未连接，无法获取数据统计");
        return;
    }

    table_->setRowCount(0);
    statusLabel_->setText("正在通过服务端获取数据统计...");
    refreshBtn_->setEnabled(false);

    QDateTime now = QDateTime::currentDateTime();
    timestampLabel_->setText(QString("统计时间: %1").arg(now.toString("yyyy-MM-dd hh:mm:ss")));

    // 连接结果信号
    connect(connector_, &chengfeng::ServerConnector::resultDataReceived,
            this, &MarketDataDialog::onResultReceived);

    // 发送 data_stats 指令
    connector_->getDataStats(dataDir_);
}

// ── 收到结果: 断开信号连接 (一次性), 显示数据 ──
void MarketDataDialog::onResultReceived(const QString& reqId, const QJsonObject& data) {
    Q_UNUSED(reqId);
    // 断开连接
    disconnect(connector_, &chengfeng::ServerConnector::resultDataReceived,
               this, &MarketDataDialog::onResultReceived);

    displayResults(data);
}

// 解析 JSON 结果, 按品种逐行填充 + 最后一行总计
void MarketDataDialog::displayResults(const QJsonObject& result) {
    table_->setRowCount(0);

    int totalContracts  = result["total_contracts"].toInt();
    qint64 totalDaily   = static_cast<qint64>(result["total_daily_rows"].toDouble());
    qint64 totalMin1    = static_cast<qint64>(result["total_min1_rows"].toDouble());
    QString earliest    = result["earliest_date"].toString();
    QString latest      = result["latest_date"].toString();
    QJsonArray varieties = result["varieties"].toArray();

    for (const auto& val : varieties) {
        QJsonObject v = val.toObject();
        QString code = v["code"].toString();
        int contracts = v["contracts"].toInt();
        qint64 daily  = static_cast<qint64>(v["daily_rows"].toDouble());
        qint64 min1   = static_cast<qint64>(v["min1_rows"].toDouble());
        QString e     = v["earliest"].toString();
        QString l     = v["latest"].toString();
        QString st    = v["status"].toString();

        // 状态颜色
        QString status = "✅ 正常";
        if (st == "无合约") status = "⚠️ 无合约";
        else if (st == "空数据") status = "⚠️ 空数据";

        addSummaryRow(code.toUpper(), contracts, daily, min1, e, l, status);
    }

    // 总计行
    addTotalRow(totalContracts, totalDaily, totalMin1, earliest, latest);

    statusLabel_->setText(QString("统计完成 — %1 品种, %2 合约")
        .arg(varieties.size()).arg(totalContracts));
    refreshBtn_->setEnabled(true);
}

// ── 添加品种行 ────────────────────────────────
void MarketDataDialog::addSummaryRow(const QString& name, int contracts,
                                     qint64 dailyRows, qint64 min1Rows,
                                     const QString& firstDate, const QString& lastDate,
                                     const QString& status) {
    int row = table_->rowCount();
    table_->insertRow(row);

    auto setCell = [&](int col, const QString& text, const QString& color = "#cdd6f4") {
        auto* item = new QTableWidgetItem(text);
        item->setForeground(QColor(color));
        item->setTextAlignment(Qt::AlignCenter);
        if (col == 0) item->setTextAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        table_->setItem(row, col, item);
    };

    setCell(0, QString("  %1").arg(name));
    setCell(1, QString::number(contracts));
    setCell(2, QString::number(dailyRows));
    setCell(3, QString::number(min1Rows));

    // 日期截取前10字符 (yyyy-MM-dd)
    setCell(4, firstDate.length() >= 10 ? firstDate.left(10) : firstDate);
    setCell(5, lastDate.length() >= 10 ? lastDate.left(10) : lastDate);

    QString sc = "#a6e3a1";
    if (status.contains("⚠️")) sc = "#f9e2af";
    else if (status.contains("无")) sc = "#f38ba8";
    setCell(6, status, sc);
}

// ── 总合计行 ──────────────────────────────────
void MarketDataDialog::addTotalRow(int totalContracts, qint64 totalDailyRows,
                                    qint64 totalMin1Rows,
                                    const QString& firstDate, const QString& lastDate) {
    int row = table_->rowCount();
    table_->insertRow(row);

    auto* item0 = new QTableWidgetItem("  📊 合计");
    item0->setForeground(QColor("#f5c2e7"));
    QFont boldFont;
    boldFont.setBold(true);
    item0->setFont(boldFont);
    table_->setItem(row, 0, item0);

    auto* item1 = new QTableWidgetItem(QString::number(totalContracts));
    item1->setForeground(QColor("#f5c2e7"));
    item1->setFont(boldFont);
    item1->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 1, item1);

    auto* item2 = new QTableWidgetItem(QString::number(totalDailyRows));
    item2->setForeground(QColor("#f5c2e7"));
    item2->setFont(boldFont);
    item2->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 2, item2);

    auto* item3 = new QTableWidgetItem(QString::number(totalMin1Rows));
    item3->setForeground(QColor("#f5c2e7"));
    item3->setFont(boldFont);
    item3->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 3, item3);

    auto* item4 = new QTableWidgetItem(firstDate.isEmpty() ? "-" : firstDate);
    item4->setForeground(QColor("#f5c2e7"));
    item4->setFont(boldFont);
    item4->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 4, item4);

    auto* item5 = new QTableWidgetItem(lastDate.isEmpty() ? "-" : lastDate);
    item5->setForeground(QColor("#f5c2e7"));
    item5->setFont(boldFont);
    item5->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 5, item5);

    auto* item6 = new QTableWidgetItem("—");
    item6->setForeground(QColor("#f5c2e7"));
    item6->setFont(boldFont);
    item6->setTextAlignment(Qt::AlignCenter);
    table_->setItem(row, 6, item6);
}
