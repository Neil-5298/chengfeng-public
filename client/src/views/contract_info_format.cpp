// ==== contract_info_format.cpp ==================================================
// 模块: 视图层 — 合约行情快照 格式化/状态辅助函数 (实现)
//
// 交易状态计算:
//   周日判断(周六/日休市) → 时段判断(9:00-10:15/10:30-11:30/13:30-15:00/夜盘)
//   INE 夜盘延长至 02:30, 其他交易所夜盘至 23:00

#include "contract_info_format.h"

#include <QTime>

// ── 品种中文名映射 ──
QMap<QString, QString> varietyNames() {
    return {{"fu","燃料油"},{"ma","甲醇"},{"sc","原油"},{"rb","螺纹钢"},
            {"hc","热卷"},{"bu","沥青"},{"ao","氧化铝"},{"cf","棉花"},
            {"sa","纯碱"},{"fg","玻璃"},{"c","玉米"},{"pp","聚丙烯"}};
}

// ── 交易所 → 交易时间描述 ──
QString exchangeTradingHours(const QString& exchange) {
    if (exchange == "INE")
        return QString::fromUtf8("9:00-10:15/10:30-11:30/13:30-15:00/21:00-02:30");
    return QString::fromUtf8("9:00-10:15/10:30-11:30/13:30-15:00/21:00-23:00");
}

// ── 日期解析辅助 (兼容 YYYYMMDD 与 YYYY-MM-DD) ──
QDate parseDate(const QString& s) {
    if (s.length() == 8 && s[0].isDigit())
        return QDate::fromString(s, "yyyyMMdd");
    return QDate::fromString(s.left(10), "yyyy-MM-dd");
}

// ── 交易状态实时计算 ──
// 优先级: 已退市 > 周末 > 盘中 > 盘后
// 使用 QTime + 闭包 inRange 进行时段判断
QString computeTradingStatus(const QString& delistDate, const QString& exchange) {
    // 优先级 1: 已退市 (delistDate 已过去)
    if (!delistDate.isEmpty()) {
        QDate delist = parseDate(delistDate);
        if (delist.isValid() && delist < QDate::currentDate())
            return QString::fromUtf8("已退市");
    }
    // 优先级 2: 周末
    int dow = QDate::currentDate().dayOfWeek();
    if (dow == 6 || dow == 7)
        return QString::fromUtf8("休市");

    // 时段判断闭包: 当前时间是否在 [h1:m1, h2:m2] 范围内
    QTime now = QTime::currentTime();
    auto inRange = [&](int h1, int m1, int h2, int m2) {
        QTime s(h1, m1), e(h2, m2);
        if (s <= e) return now >= s && now <= e;  // 正常时段
        return now >= s || now <= e;               // 跨午夜时段 (夜盘)
    };

    // 日盘时段
    if (inRange(9, 0, 10, 15))  return QString::fromUtf8("交易中");
    if (inRange(10, 30, 11, 30)) return QString::fromUtf8("交易中");
    if (inRange(13, 30, 15, 0)) return QString::fromUtf8("交易中");

    // 夜盘时段 (按交易所区分)
    if (exchange == "INE") {
        if (inRange(21, 0, 23, 59) || inRange(0, 0, 2, 30))
            return QString::fromUtf8("交易中");
    } else {
        if (inRange(21, 0, 23, 0))
            return QString::fromUtf8("交易中");
    }
    return QString::fromUtf8("休市");
}

// ── 格式化辅助函数 ──────────────────────────────────────────

QString fmtPrice(double v, bool valid) {
    if (!valid) return QString::fromUtf8("—");
    return QString::number(v, 'f', 2);
}

QString fmtVolume(double v, bool valid) {
    if (!valid) return QString::fromUtf8("—");
    return QString::number(static_cast<qint64>(v));
}

QString fmtChange(double v, bool valid) {
    if (!valid) return QString::fromUtf8("—");
    return QString::number(v, 'f', 2);
}

QString fmtChangePct(double v, bool valid) {
    if (!valid) return QString::fromUtf8("—");
    if (v > 0) return QString("+%1%").arg(QString::number(v, 'f', 2));
    return QString("%1%").arg(QString::number(v, 'f', 2));
}

QString fmtFund(double v, bool valid) {
    if (!valid) return QString::fromUtf8("—");
    return QString::number(v, 'f', 2);
}

// 涨跌颜色: 红涨绿跌 (中国惯例)
QColor changeColor(double v) {
    if (v > 0)  return QColor("#f06060");
    if (v < 0)  return QColor("#60d060");
    return QColor();
}

// 交易状态颜色: 绿色=交易中, 灰色=退市, 黄色=休市
QColor statusColor(const QString& status) {
    if (status == QString::fromUtf8("交易中")) return QColor("#60d060");
    if (status == QString::fromUtf8("已退市")) return QColor("#909090");
    return QColor("#f0c060");
}
