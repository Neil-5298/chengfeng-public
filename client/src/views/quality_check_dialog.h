// ═══════════════════════════════════════════════════════════════
// client/src/views/quality_check_dialog.h
// ═══════════════════════════════════════════════════════════════
// 质量检查弹窗 — 从 manager.db 汇总库秒加载合约数据完整性状态
//
// Qt 组件体系位置:
//   应用层 (Views) → QualityCheckDialog : QDialog → 数据质量审计弹窗
//
// 核心设计:
//   - manager.db 秒加载: 不从合约 .db 逐个扫描, 而是读取服务端预聚合的
//     manager.db 中的 contract_status 表, 实现秒级刷新
//   - 多条件筛选: 品种下拉 + 主力合约 + 交易中 + 仅有问题
//   - 状态着色: 红(无分钟线) / 黄(数据不完整) / 绿(完整)
//   - 数据补齐: 调用 Python 增量更新脚本, 完成后自动触发服务端刷新
//   - 服务端联动: 通过 ServerConnector socket 触发 refreshQualityDb()
// ═══════════════════════════════════════════════════════════════

#pragma once

#include <QDialog>
#include <QTableWidget>
#include <QComboBox>
#include <QCheckBox>
#include <QPushButton>
#include <QProgressBar>
#include <QLabel>
#include <QVector>
#include <QSet>

namespace chengfeng { class ServerConnector; }

/// @brief 质量检查单条记录
struct QcRecord {
    QString contract;
    QString variety;
    QString varietyName;
    QString listDate;
    QString delistDate;
    int     dailyCount = 0;
    QString dailyStart;
    QString dailyEnd;
    int     min1Count = 0;
    QString min1Start;
    QString min1End;
    bool    hasMin1 = false;
    bool    isComplete = false;
};

/// @brief 质量检查弹窗
///
/// 继承自 QDialog, 从 manager.db 读取合约数据完整性状态,
/// 支持品种/主力/交易中/仅有问题筛选, 以及一键数据补齐。
///
/// 信号/槽接口:
///   - 无对外信号, 内部闭环
///   - onRefresh() — 触发服务端刷新 manager.db 后重新加载
///   - onVarietyChanged() — 品种下拉筛选
///   - onMainForceToggled/onTradingToggled/onOnlyProblemsToggled — 筛选条件
///   - onRepair() — 启动 Python 增量更新脚本
///
/// UI 布局结构:
///   ┌─────────────────────────────────────────────┐
///   │ [🔄刷新] [🏆主力] [📈交易中] [品种▼] [仅有问题] │[📥数据补齐] [进度条]│
///   ├─────────────────────────────────────────────┤
///   │ QTableWidget (10 列)                        │
///   │ 合约|品种|上市|退市|日线数|日线起|日线止|分钟数|分钟起|分钟止│
///   │ 红色=无分钟线, 黄色=不完整, 绿色=完整         │
///   └─────────────────────────────────────────────┘
class QualityCheckDialog : public QDialog {
    Q_OBJECT
public:
    /// @param dataDir 数据根目录
    /// @param conn    服务端连接器 (用于触发刷新)
    explicit QualityCheckDialog(const QString& dataDir, chengfeng::ServerConnector* conn = nullptr,
                                QWidget* parent = nullptr);

private slots:
    void onRefresh();
    void onVarietyChanged(int index);
    void onOnlyProblemsToggled(bool checked);
    void onMainForceToggled(bool checked);
    void onTradingToggled(bool checked);
    void onRepair();

private:
    void setupUi();
    void doScan();
    void populateTable();
    void applyFilters();
    void loadMainForceContracts();

    QString                 dataDir_;
    chengfeng::ServerConnector* serverConn_ = nullptr;
    QTableWidget*           table_;
    QComboBox*              varietyCombo_;
    QCheckBox*              onlyProblemsCheck_;
    QPushButton*            refreshBtn_;
    QPushButton*            mainForceBtn_;
    QPushButton*            tradingBtn_;
    QPushButton*            repairBtn_;
    QProgressBar*           repairProgress_;
    QLabel*                 statusLabel_;

    QVector<QcRecord>       records_;
    QSet<QString>           mainForceContracts_;
    bool                    mainForceActive_ = false;
    bool                    tradingActive_ = false;
    bool                    scanning_ = false;
};
