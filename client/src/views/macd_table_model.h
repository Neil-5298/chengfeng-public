// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_table_model.h
// ═══════════════════════════════════════════════════════════════
// MACD 表格数据模型 (虚拟渲染, 避免大表卡死)
//
// 采用 QAbstractTableModel 虚拟渲染模式, 只对可见行调用 data(),
// 适合数万行数据的流畅滚动。
//
// 列布局 (12 列全景 MACD):
//   col 0: 日期       col 1: 收盘价     col 2: DIF
//   col 3: DEA        col 4: MACD柱     col 5+: 多周期 MACD 柱
//   多周期列从当前选中周期向上延伸: 如选中 5min → 额外显示 15min/60min/日线/周线柱
//   颜色规则: 红涨绿跌 (正数=红色 #ef5350, 负数=绿色 #26a69a)
//   信号匹配: 二分查找 ≤ 当前行时间的最近桶 (findMacdHist)
// ═══════════════════════════════════════════════════════════════

#pragma once

#include "../core/macd_storage.h"   // MacdRow

#include <QAbstractTableModel>
#include <QColor>
#include <QFont>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>
#include <algorithm>

/// MACD 表格数据模型 (虚拟渲染)。
class MacdTableModel : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit MacdTableModel(QObject* parent = nullptr) : QAbstractTableModel(parent) {}

    // 设置所有周期数据, 内部按时间对齐各周期 MACD 柱
    // @param currentTf         当前选中周期
    // @param allPeriodData     所有周期的完整 MACD 序列 (正序: 旧→新)
    // @details 内部自动 reverse 使最新数据在表格顶部
    void setAllData(const QString& currentTf,
                    const QMap<QString, QVector<MacdRow>>& allPeriodData) {
        beginResetModel();

        currentTf_ = currentTf;
        allPeriodData_ = allPeriodData;

        // 当前周期数据作为表格行
        if (allPeriodData_.contains(currentTf)) {
            rows_ = allPeriodData_[currentTf];
            std::reverse(rows_.begin(), rows_.end());  // 最新在上
        } else {
            rows_.clear();
        }

        // 统计（当前周期的金叉死叉）
        goldCross_ = 0;
        deathCross_ = 0;
        for (const auto& r : rows_) {
            if (r.signal == 1) goldCross_++;
            else if (r.signal == -1) deathCross_++;
        }

        endResetModel();
    }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override {
        Q_UNUSED(parent);
        return rows_.size();
    }

    int columnCount(const QModelIndex& parent = QModelIndex()) const override {
        Q_UNUSED(parent);
        // 前5列(日期/收盘/DIF/DEA/MACD柱) + 从当前周期到周线的可见周期数
        static const QStringList kPeriods = {"1min","3min","5min","15min","60min","日线","周线"};
        int tfIdx = kPeriods.indexOf(currentTf_);
        if (tfIdx < 0) tfIdx = 0;
        return 5 + (kPeriods.size() - tfIdx);
    }

    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override {
        if (!index.isValid() || index.row() >= rows_.size()) return {};

        const auto& row = rows_[index.row()];
        int col = index.column();

        // ── 多周期 MACD 柱 (col >= 5: 仅显示 ≥ 当前周期的柱) ──
        static const QStringList kPeriods = {"1min","3min","5min","15min","60min","日线","周线"};
        int tfIdx = kPeriods.indexOf(currentTf_);
        if (tfIdx < 0) tfIdx = 0;
        int maxCol = 5 + (kPeriods.size() - tfIdx);
        if (col >= 5 && col < maxCol) {
            QString period = kPeriods[tfIdx + (col - 5)];
            double macdHist = 0.0;
            if (allPeriodData_.contains(period)) {
                macdHist = findMacdHist(allPeriodData_[period], row.datetime);
            }

            if (role == Qt::DisplayRole) return QString::number(macdHist, 'f', 4);
            if (role == Qt::ForegroundRole) return macdHist >= 0 ? QColor("#ef5350") : QColor("#26a69a");
            if (role == Qt::TextAlignmentRole) return int(Qt::AlignRight | Qt::AlignVCenter);
            if (role == Qt::FontRole && macdHist != 0.0) { QFont f; f.setBold(true); return f; }
            return {};
        }

        // ── 数据列 (col 0-4) ──
        bool isDaily = (currentTf_ == QStringLiteral("日线") || currentTf_ == QStringLiteral("周线"));
        QString dtFmt = isDaily ? "yyyy-MM-dd" : "yyyy-MM-dd HH:mm";

        if (role == Qt::DisplayRole) {
            switch (col) {
                case 0: return row.datetime.toString(dtFmt);
                case 1: return QString::number(row.close, 'f', 2);
                case 2: return QString::number(row.dif, 'f', 4);
                case 3: return QString::number(row.dea, 'f', 4);
                case 4: return QString::number(row.macd, 'f', 4);
            }
        }

        if (role == Qt::ForegroundRole) {
            switch (col) {
                case 0: return QColor("#9399b2");
                case 1: return QColor("#cdd6f4");
                case 2: return row.dif  >= 0 ? QColor("#ef5350") : QColor("#26a69a");
                case 3: return row.dea  >= 0 ? QColor("#f38ba8") : QColor("#94e2d5");
                case 4: return row.macd >= 0 ? QColor("#ef5350") : QColor("#26a69a");
            }
        }

        if (role == Qt::TextAlignmentRole) {
            if (col == 0) return int(Qt::AlignLeft | Qt::AlignVCenter);
            return int(Qt::AlignRight | Qt::AlignVCenter);
        }

        if (role == Qt::FontRole && col == 4) {
            QFont f;
            f.setBold(true);
            return f;
        }

        return {};
    }

    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override {
        if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
        if (section < 5) {
            switch (section) {
                case 0: return QStringLiteral("日期");
                case 1: return QStringLiteral("收盘价");
                case 2: return QStringLiteral("DIF");
                case 3: return QStringLiteral("DEA");
                case 4: return QStringLiteral("MACD柱");
            }
        } else {
            static const QStringList kPeriodNames = {"1min柱","3min柱","5min柱","15min柱","60min柱","日线柱","周线柱"};
            static const QStringList kPeriods = {"1min","3min","5min","15min","60min","日线","周线"};
            int tfIdx = kPeriods.indexOf(currentTf_);
            if (tfIdx < 0) tfIdx = 0;
            int offset = section - 5;
            if (tfIdx + offset < kPeriodNames.size())
                return kPeriodNames[tfIdx + offset];
        }
        return {};
    }

    int goldCrossCount()  const { return goldCross_; }
    int deathCrossCount() const { return deathCross_; }

private:
    // 在其他周期数据中按时间匹配查找 MACD 柱值（≤当前时间的最近桶）
    double findMacdHist(const QVector<MacdRow>& periodData, const QDateTime& dt) const {
        if (periodData.isEmpty()) return 0.0;
        // 二分查找最后一个 datetime <= dt 的元素
        int lo = 0, hi = periodData.size() - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            if (periodData[mid].datetime <= dt)
                lo = mid + 1;
            else
                hi = mid - 1;
        }
        if (hi >= 0 && hi < periodData.size())
            return periodData[hi].macd;
        return 0.0;
    }

    QString currentTf_;
    QVector<MacdRow> rows_;  // 当前周期数据（reversed: 最新在上）
    QMap<QString, QVector<MacdRow>> allPeriodData_;  // 所有周期（正序: 旧→新）

    int goldCross_  = 0;
    int deathCross_ = 0;
};
