// ==== contract_info_format.h ====================================================
// 模块: 视图层 — 合约行情快照 格式化/状态辅助函数
//
// 自 contract_info_dialog.cpp 抽出的无状态自由函数:
//   - 品种名映射 / 交易所交易时间 / 日期解析 / 交易状态计算
//   - 数值格式化 (价格/量/涨跌/涨跌%/资金)
//   - 涨跌与状态颜色
//
// 这些函数被 ContractInfoDialog 与 MarketScanTask 共用, 故下沉到独立头文件。

#pragma once

#include <QString>
#include <QMap>
#include <QColor>
#include <QDate>

// ── 品种中文名映射 ──
// 用于将拼音目录名转换为中文显示
QMap<QString, QString> varietyNames();

// ── 交易所 → 交易时间描述 ──
// INE (上海国际能源交易中心) 夜盘延长至次日 02:30
QString exchangeTradingHours(const QString& exchange);

// ── 日期解析辅助 (兼容 YYYYMMDD 与 YYYY-MM-DD) ──
QDate parseDate(const QString& s);

// ── 交易状态实时计算 ──
// 优先级: 已退市 > 周末 > 盘中 > 盘后
QString computeTradingStatus(const QString& delistDate, const QString& exchange);

// ── 格式化辅助函数 (valid=false 时返回 "—") ──
QString fmtPrice(double v, bool valid);
QString fmtVolume(double v, bool valid);
QString fmtChange(double v, bool valid);
QString fmtChangePct(double v, bool valid);
QString fmtFund(double v, bool valid);

// 涨跌颜色: 红涨绿跌 (中国惯例)
QColor changeColor(double v);

// 交易状态颜色: 绿色=交易中, 灰色=退市, 黄色=休市
QColor statusColor(const QString& status);
