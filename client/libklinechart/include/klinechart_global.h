// =============================================================================
// libklinechart/include/klinechart_global.h
// =============================================================================
// 模块: libklinechart — 全局类型、枚举与数据结构定义
//
// 职责:
//   定义 K 线图库中所有模块共享的基础数据结构、周期枚举、图表主题配置。
//   本头文件不依赖任何 Qt Widget 模块，可安全被库内任意翻译单元包含。
//
// 设计原则:
//   1. 零依赖原则 — 仅依赖 QtCore (QDateTime/QString/QColor/QVector/QPointF)，
//      不引入任何 Widget/Gui(除 QColor) 之外的模块，确保编译轻量。
//   2. 值语义 — 所有结构体均为 plain data，支持隐式拷贝，适合通过信号槽传递。
//   3. 枚举用分钟值 — Period 直接以分钟为单位存储，periodMinutes() 零成本返回，
//      方便周期合成器按整数区间聚合。
//   4. ChartTheme 承担风格一致性的唯一入口 — 所有颜色常量集中于此，
//      换肤只需替换该结构体实例，无需修改绘制代码。
//
// 核心算法说明:
//   - 本文件仅做类型声明，无运行期算法。
//   - Period::WEEKLY 按 7×24×60=10080 分钟定义，但周线合成走 weeklyFromDaily()
//     而非通用聚合路径，因为日历周边界与分钟边界不对齐。
//
#pragma once

#include <QDateTime>
#include <QVector>
#include <QString>
#include <QColor>
#include <QPointF>

namespace klc {

// ── 周期枚举 ────────────────────────────────────────────────
/// @brief K 线周期枚举
///
/// 枚举值直接对应分钟数，便于 periodMinutes() 零成本转换。
/// 日线值 1440 = 24×60, 周线值 10080 = 7×24×60。
///
/// 使用方式:
///   Period p = Period::MIN5;
///   int mins  = periodMinutes(p);   // → 5
///   QString name = periodName(p);   // → "5分钟"
///
enum class Period {
    MIN1   = 1,     ///< 1分钟 K 线 — 最细粒度，所有合成的基础
    MIN3   = 3,     ///< 3分钟 K 线
    MIN5   = 5,     ///< 5分钟 K 线
    MIN15  = 15,    ///< 15分钟 K 线 — 常用短线周期
    MIN30  = 30,    ///< 30分钟 K 线
    HOUR1  = 60,    ///< 1小时 K 线 — 60 分钟
    HOUR4  = 240,   ///< 4小时 K 线 — 240 分钟
    DAILY  = 1440,  ///< 日线 — 1440 分钟 (24×60), 枚举值用分钟而非秒
    WEEKLY = 10080, ///< 周线 — 10080 分钟 (7×24×60), 合成走日历周逻辑
};

/// @brief 返回周期的中文显示名称
/// @param p 周期枚举值
/// @return 如 "5分钟"、"日线" 等，未知周期返回 "未知"
inline QString periodName(Period p) {
    switch (p) {
        case Period::MIN1:   return "1分钟";
        case Period::MIN3:   return "3分钟";
        case Period::MIN5:   return "5分钟";
        case Period::MIN15:  return "15分钟";
        case Period::MIN30:  return "30分钟";
        case Period::HOUR1:  return "1小时";
        case Period::HOUR4:  return "4小时";
        case Period::DAILY:  return "日线";
        case Period::WEEKLY: return "周线";
    }
    return "未知";
}

/// @brief 返回周期对应的分钟数
/// @param p 周期枚举值
/// @return 分钟数, 0 无成本转换 (cast 枚举整数值)
inline int periodMinutes(Period p) { return static_cast<int>(p); }

// ── K线数据结构 ────────────────────────────────────────────
/// @brief 单根 K 线 (Bar) 数据结构
///
/// 包含开/高/低/收 + 成交量 + 持仓量。提供常用的即时判断方法。
///
/// 使用方式:
///   Bar bar;
///   bar.datetime = QDateTime::currentDateTime();
///   bar.open = 100.0; bar.high = 105.0; bar.low = 99.0; bar.close = 103.0;
///   bool up = bar.isRising();  // true (阳线)
///   double top = bar.bodyTop(); // 103.0 (实体上沿)
///
struct Bar {
    QDateTime datetime;  ///< K 线时间 (周期起始时间)
    double    open   = 0.0;  ///< 开盘价
    double    high   = 0.0;  ///< 最高价
    double    low    = 0.0;  ///< 最低价
    double    close  = 0.0;  ///< 收盘价
    double    volume = 0.0;  ///< 成交量
    double    openOi = 0.0;  ///< 开盘持仓量 (Open Interest)

    /// @brief 判定是否为阳线 (收盘 >= 开盘)
    /// @return true=阳线(涨), false=阴线(跌)
    bool isRising()  const { return close >= open; }

    /// @brief 判定该 Bar 数据是否有效
    ///
    /// 有效性条件:
    ///   - datetime 有效 (非默认构造)
    ///   - 最高价 >= 最低价 (逻辑一致性)
    ///
    /// @return true=数据有效可绘制, false=无效应跳过
    bool isValid()   const { return datetime.isValid() && high >= low; }

    /// @brief 返回实体上沿价格 (阳线=收盘价, 阴线=开盘价)
    /// @return 实体顶部价格
    double bodyTop() const { return isRising() ? close : open; }

    /// @brief 返回实体下沿价格 (阳线=开盘价, 阴线=收盘价)
    /// @return 实体底部价格
    double bodyBot() const { return isRising() ? open : close; }
};

// ── 十字光标数据 ──────────────────────────────────────────
/// @brief 十字光标状态及定位信息
///
/// 跟随鼠标移动实时更新，通过信号 crosshairMoved() 通知外部。
/// pos 使用场景坐标系 (QGraphicsScene 坐标)，非 widget 坐标。
///
struct Crosshair {
    bool    visible = false;   ///< 是否显示十字光标 (鼠标悬停图表区时为 true)
    QPointF pos;               ///< 光标位置 (场景坐标, 即绘制坐标系)
    int     barIndex = -1;     ///< 光标所在 K 线索引 (全局 bars_ 下标)
    Bar     bar;               ///< 光标所在 K 线的完整数据 (用于外部显示)
    QString timeLabel;         ///< 时间标签文本
    QString priceLabel;        ///< 价格标签文本 (格式化后)
};

// ── 绘图配置 ───────────────────────────────────────────────
/// @brief 图表主题/皮肤配置
///
/// 集中管理所有颜色常量。绘制代码通过 theme_ 成员引用颜色，
/// 换肤只需替换 ChartTheme 实例，无需修改绘制逻辑。
///
/// 颜色说明:
///   - candleUp:   阳线实体色 (红涨/绿跌取决于市场习惯)
///   - candleDown: 阴线实体色
///   - volumeUp/volumeDown: 成交量柱颜色, alpha=100 半透明
///   - crosshairLine: 十字光标线颜色, alpha=60
///   - priceLabelBg: 价格标签背景, alpha=200
///
struct ChartTheme {
    QColor background   { 30,  30,  46 };    ///< 图表背景色 (深色基调)
    QColor gridLine     { 49,  50,  68 };    ///< 网格线颜色
    QColor candleUp     { 237,  71,  86 };   ///< 阳线颜色 (红涨)
    QColor candleDown   { 38,  166, 91 };    ///< 阴线颜色 (绿跌)
    QColor wickColor    { 166, 173, 200 };   ///< 影线颜色 (上下影线)
    QColor volumeUp     { 237,  71,  86, 100 }; ///< 阳线成交量柱色 (半透明 alpha=100)
    QColor volumeDown   { 38,  166, 91, 100 };  ///< 阴线成交量柱色 (半透明 alpha=100)
    QColor crosshairLine{ 205, 214, 244, 60 };  ///< 十字光标线色 (低透明度)
    QColor textColor    { 166, 173, 200 };   ///< 文本颜色 (坐标轴标签、标题)
    QColor priceLabelBg { 49,  50,  68, 200 };  ///< 价格标签背景色
};

// ── 形态标记 ──────────────────────────────────────────────
/// @brief K 线形态标记 (如吞没形态、锤子线等)
///
/// 由外部 pattern-finder 模块生成标记列表，KLineChart 负责渲染。
/// 标记绘制在对应 K 线上方 (position=1) 或下方 (position=-1)，
/// 以三角箭头 + 文字标签呈现。
///
struct PatternMarker {
    int     barIndex;   ///< 对应 K 线在 bars_ 中的索引
    QString label;      ///< 短标签: "吞"=吞没, "锤"=锤子, "启"=启明星, "昏"=黄昏星
    QColor  color;      ///< 标记颜色 (用于箭头填充和文字颜色)
    int     position;   ///< 标记位置: +1=蜡烛上方, -1=蜡烛下方
};

/// @brief 图表布局参数配置
///
/// 控制 K 线的像素宽度、间距、可见根数等布局参数。
/// candleMinWidth/candleMaxWidth 定义了绘制时实际像素宽度的钳位范围。
///
struct ChartConfig {
    int     barWidth      = 6;   ///< K 线默认像素宽度
    int     barGap        = 1;   ///< K 线间默认像素间距
    int     candleMinWidth = 1;  ///< K 线最小像素宽度 (缩小时逐根变窄的下限)
    int     candleMaxWidth = 20; ///< K 线最大像素宽度 (放大时逐根变宽的上限)
    int     visibleBars   = 200; ///< 默认可见 K 线根数
    double  pricePadding  = 0.02; ///< 价格上下留白比例 (2%, 防止蜡烛贴边)
};

} // namespace klc
