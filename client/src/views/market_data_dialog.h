// ═══════════════════════════════════════════════════════════════
// client/src/views/market_data_dialog.h
// ═══════════════════════════════════════════════════════════════
// 行情数据概览弹窗 — 通过 socket 向服务端请求数据统计
//
// Qt 组件体系位置:
//   应用层 (Views) → MarketDataDialog : QDialog → 行情数据总览弹窗
//
// 核心设计:
//   - Socket 通信: 通过 ServerConnector 发送 data_stats 请求,
//     接收各品种的合约数、日线/分钟线行数、日期范围等统计信息
//   - 品种行 + 合计行: 按品种分组展示, 最后一行显示总计
//   - 状态标识: 正常/无合约/空数据
// ═══════════════════════════════════════════════════════════════

#pragma once

#include <QDialog>
#include <QTableWidget>
#include <QLabel>
#include <QString>
#include <QPushButton>
#include <QJsonObject>

namespace chengfeng { class ServerConnector; }

/// @brief 行情数据概览弹窗
///
/// 继承自 QDialog, 通过 ServerConnector 向服务端请求各品种数据统计。
///
/// 信号/槽接口:
///   - onResultReceived() — 接收服务端返回的统计数据并展示
///   - startScan() — 触发扫描请求
///
/// UI 布局结构:
///   ┌──────────────────────────────────────────┐
///   │ 📊 行情数据概览          统计时间  [🔄刷新] │
///   │ [状态栏] 统计完成 — N 品种, M 合约        │
///   ├──────────────────────────────────────────┤
///   │ QTableWidget (7 列)                      │
///   │ 品种|合约数|日线总数|分钟线总数|最早|最新|状态│
///   │ ...                                      │
///   │ 📊 合计 | 总计行 (加粗粉色)              │
///   └──────────────────────────────────────────┘
class MarketDataDialog : public QDialog {
    Q_OBJECT
public:
    /// @param connector 服务端连接器 (socket 通信)
    /// @param dataDir   数据根目录
    explicit MarketDataDialog(chengfeng::ServerConnector* connector,
                              const QString& dataDir,
                              QWidget* parent = nullptr);
    void startScan();

private slots:
    void onResultReceived(const QString& reqId, const QJsonObject& data);

private:
    void displayResults(const QJsonObject& result);
    void addTotalRow(int totalContracts, qint64 totalDailyRows,
                     qint64 totalMin1Rows, const QString& firstDate, const QString& lastDate);
    void addSummaryRow(const QString& name, int contracts,
                       qint64 dailyRows, qint64 min1Rows,
                       const QString& firstDate, const QString& lastDate,
                       const QString& status);

    chengfeng::ServerConnector* connector_;
    QString dataDir_;
    QTableWidget* table_;
    QLabel* statusLabel_;
    QLabel* timestampLabel_;
    QPushButton* refreshBtn_;
};
