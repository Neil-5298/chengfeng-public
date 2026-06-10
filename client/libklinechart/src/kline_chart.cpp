// =============================================================================
// libklinechart/src/kline_chart.cpp
// =============================================================================
// 模块: libklinechart — K 线图表控件实现 (核心层)
//
// 职责:
//   KLineChart 类的核心实现: 生命周期 (构造)、数据加载、外观/周期配置、
//   可视窗口平移、价格范围计算、坐标映射 (价格↔Y / X→索引) 与渲染入口 renderAll()。
//   图层绘制方法见 kline_chart_draw.cpp；交互事件与选区管理见 kline_chart_interaction.cpp。
//
// 设计原则:
//   1. 无锁渲染 — 所有绘制在 GUI 线程串行执行，不涉及多线程数据竞争。
//   2. 立即模式场景图 — 每次 renderAll() 先 scene()->clear() 再全量重建 item。
//      优点是逻辑简单、无脏状态追踪；缺点是在特大可见数量时性能劣化。
//      当前场景 (visibleBars ≤ 300) 全量重绘 < 2ms，在可接受范围内。
//   3. 坐标系统 — 使用场景坐标 (scene coordinates) 而非 widget 坐标。
//      QGraphicsView 自动处理视口变换，我们的所有 addLine/addRect 均使用场景坐标。
//   4. 浮点像素宽度 — barPixelW_ 为 double，addRect 时截断不影响对齐，
//      只有 barPixelW_ < 1.0 时 K 线会自然降采样(视觉合并)。
//
// 核心算法:
//   - Y 轴映射: priceToY(p) = PAD_TOP + (priceMax - p) / range × chartH
//     映射保证: priceMax → PAD_TOP (图表最上方), priceMin → PAD_TOP + chartH (最下方)
//   - 缩放保持焦点: 滚轮缩放时以鼠标光标所在 K 线为锚点，保持其在视图中的相对位置。
//     公式: startIdx = cursorIdx - fraction × newVisibleCount  (见 wheelEvent)
//   - 平移增量计算: 拖拽时记录 panStartPos_ 和 panStartIdx_，
//     每帧计算 dx_pixels / barPixelW_ 得出偏移根数  (见 mouseMoveEvent)
//
// 性能说明:
//   - 单次 renderAll() 在 200 根 K 线下约创建 ~500 个 QGraphicsItem
//     (200 candles + 200 volume bars + grid lines + labels)
//   - QGraphicsScene::clear() 会析构所有 item，分配/释放在每帧频率 (60fps)
//     下可能产生内存抖动。如果需要更高帧率，可考虑 item 池化复用。
//   - 当前渲染策略适合 20~300 根可见 K 线的场景。万级以上需增加降采样层。
//
#include "../include/kline_chart.h"
#include <QPainter>
#include <QtMath>

namespace klc {

// ── 构造函数 ────────────────────────────────────────────────
KLineChart::KLineChart(QWidget* parent) : QGraphicsView(parent) {
    // 创建场景: QGraphicsScene 是 QGraphicsView 的绘制画布
    setScene(new QGraphicsScene(this));

    // 关闭抗锯齿: K 线绘制需要像素级精度，
    // 抗锯齿会导致实体矩形边缘模糊，影线出现半像素偏移
    setRenderHint(QPainter::Antialiasing, false);

    // 隐藏滚动条: 我们通过鼠标拖拽和滚轮实现自定义平移/缩放，
    // 不需要 QGraphicsView 内置滚动条
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

    // 启用鼠标追踪: 即使不按下鼠标按钮也接收 mouseMoveEvent，
    // 用于实时更新十字光标位置
    setMouseTracking(true);

    // 全视口刷新模式: 每次 renderAll() 后立即刷新全部视口。
    // 简化模式: 不依赖 QGraphicsScene 的脏矩形追踪，
    // 因为我们的 renderAll() 直接 clear+rebuild 场景
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
}

// ── 数据加载 ────────────────────────────────────────────────
void KLineChart::loadData(const QVector<Bar>& bars) {
    // 完整替换数据: bars_ 持有全部 K 线，不进行数据降采样
    bars_ = bars;

    // 默认定位到数据尾部 (显示最新数据)。
    // qMax(0, ...) 防止空数据或少量数据时 startIdx_ 为负
    startIdx_ = qMax(0, bars_.size() - cfg_.visibleBars);

    // 重算价格范围 + 重绘
    recalcPriceRange();
    renderAll();
}

// ── 周期设置 ────────────────────────────────────────────────
void KLineChart::setPeriod(Period period) {
    // 仅记录周期标签。周期合成由上层 PeriodSynthesizer 完成，
    // 合成结果通过 loadData() 重新传入。
    // 周期变化影响时间标签格式化 (HH:mm vs MM-dd)，见 drawTimeLabels()
    period_ = period;

    // 若已有数据，重新计算范围并重绘 (时间标签需要更新)
    if (!bars_.isEmpty()) {
        recalcPriceRange();
        renderAll();
    }
}

// ── 外观配置 ────────────────────────────────────────────────
void KLineChart::setTheme(const ChartTheme& theme) {
    theme_ = theme;
    renderAll();  // 主题变化影响所有颜色 → 全量重绘
}

void KLineChart::setConfig(const ChartConfig& config) {
    cfg_ = config;
    renderAll();  // 配置变化影响 K 线宽度/间距 → 全量重绘
}

void KLineChart::setVisibleBars(int count) {
    cfg_.visibleBars = count;
    recalcPriceRange();  // 可见范围变化 → 价格范围需要重算
    renderAll();
}

// ── 平移 ────────────────────────────────────────────────────
void KLineChart::scrollBars(int delta) {
    // delta > 0: 右移 (看更早的数据, startIdx_ 增大)
    // delta < 0: 左移 (看更晚的数据, startIdx_ 减小)
    // qBound 确保 startIdx_ ∈ [0, bars_.size() - visibleCount_]
    startIdx_ = qBound(0, startIdx_ + delta,
                       qMax(0, bars_.size() - visibleCount_));
    recalcPriceRange();
    renderAll();
}

// ── 价格范围计算 ────────────────────────────────────────────
void KLineChart::recalcPriceRange() {
    // 空数据 → 提前返回，避免后续除零/越界
    if (bars_.isEmpty()) return;

    // visibleCount_: 取 cfg_.visibleBars 和剩余数据量中的较小值
    visibleCount_ = qMin(cfg_.visibleBars, bars_.size() - startIdx_);

    // 边界保护: 确保 startIdx_ + visibleCount_ 不超出 bars_ 长度
    if (startIdx_ + visibleCount_ > bars_.size())
        startIdx_ = qMax(0, bars_.size() - visibleCount_);

    // 初始化极值: priceMin_ 用特大值, priceMax_ 用特小值
    //     volMax_ 用 0 (成交量非负)
    priceMin_ = 1e18; priceMax_ = -1e18; volMax_ = 0;

    // 遍历可见区间所有 K 线，收集极值
    for (int i = 0; i < visibleCount_; i++) {
        const auto& b = bars_[startIdx_ + i];
        if (b.high > priceMax_) priceMax_ = b.high;
        if (b.low  < priceMin_) priceMin_ = b.low;
        // 跳过无效 Bar (isValid() 为 false 的可能被异常数据污染)
        if (!b.isValid()) continue;
        if (b.volume > volMax_) volMax_ = b.volume;
    }

    // ── 动态留白 (Dynamic Padding) ──
    // 目的: 防止蜡烛紧贴图表边框，让影线在可视区内有呼吸空间
    //
    // 策略:
    //   - 价格范围较大时 (range ≥ 0.01): 上下各扩展 5%
    //     公式: priceMax_new = priceMax + range×0.05
    //           priceMin_new = priceMin - range×0.05
    //   - 价格范围极小或为 0 时: 上下各扩展 2%
    //     避免 range=0 时除零，也避免平盘时留白过大失真
    //
    double range = priceMax_ - priceMin_;
    if (range < 0.01) {
        // 平盘或极小区间 (如新股涨停): ±2% 留白
        priceMax_ = priceMax_ * 1.02;
        priceMin_ = priceMin_ * 0.98;
    } else {
        // 正常区间: ±5% 留白 (相对距离)
        priceMax_ = priceMax_ + range * 0.05;
        priceMin_ = priceMin_ - range * 0.05;
    }

    // 极端保护: 防止留白后 priceMax ≤ priceMin (仅在实际价差 ≈0 时可能)
    if (priceMax_ <= priceMin_) priceMax_ = priceMin_ + 1;
}

// ── 坐标转换 ────────────────────────────────────────────────
// 坐标系统说明:
//   场景坐标系 (QGraphicsScene):
//     (0,0) ──────── X+ (→ 右) ────────→
//       │
//       │  PAD_TOP
//       ├────────── priceMax (高价) ────── 小 Y
//       │   蜡烛图区域
//       │             priceMin (低价) ──── 大 Y
//       ├────────── PAD_TOP + chartH
//       │   成交量区域
//       ├────────── PAD_TOP + chartH + VOL_HEIGHT
//       │   时间标签
//       ▼
//      Y+ (↓ 下)

double KLineChart::priceToY(double price) const {
    // chartH: 蜡烛图实际绘制高度 = 控件总高 - 上边距 - 下边距 - 成交量区域
    double chartH = height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT;

    // range: 当前可见区间的价格跨度 (含留白扩展后的)
    double range = priceMax_ - priceMin_;

    // 防御: 如果价格范围极小 (≈0), 返回图表垂直中点
    if (range < 0.001) return PAD_TOP + chartH / 2.0;

    // 映射公式:
    //   Y = PAD_TOP + (priceMax - price) / range × chartH
    //
    // 推导:
    //   - 当 price == priceMax → (priceMax-priceMax)/range = 0 → Y = PAD_TOP (顶部)
    //   - 当 price == priceMin → (priceMax-priceMin)/range = 1 → Y = PAD_TOP + chartH (底部)
    //   - priceMax > price 所以 numerator > 0, Y 随价格降低而增大 (屏幕 Y 向下)
    //
    return PAD_TOP + (priceMax_ - price) / range * chartH;
}

double KLineChart::yToPrice(double y) const {
    // chartH: 蜡烛图区域高度
    double chartH = height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT;
    double range = priceMax_ - priceMin_;

    // 反解公式:
    //   y = PAD_TOP + (priceMax - price) / range × chartH
    //   → (priceMax - price) / range = (y - PAD_TOP) / chartH
    //   → priceMax - price = (y - PAD_TOP) / chartH × range
    //   → price = priceMax - (y - PAD_TOP) / chartH × range
    //
    return priceMax_ - (y - PAD_TOP) / chartH * range;
}

int KLineChart::barIndexAtX(double x) const {
    // 空数据或无可见 K 线 → 返回 -1
    if (visibleCount_ <= 0) return -1;

    // 公式: idx = startIdx_ + (x - PAD_LEFT) / barPixelW_
    //
    // 推导:
    //   - (x - PAD_LEFT): 从图表左侧内边距算起的场景 X 偏移
    //   - 除以 barPixelW_: 换算为 K 线根数偏移
    //   - 加上 startIdx_: 映射到全局 bars_ 索引
    //
    // 钳位: 确保返回值不超出 bars_ 索引范围
    int idx = startIdx_ + (x - PAD_LEFT) / barPixelW_;
    return qBound(startIdx_, idx, bars_.size() - 1);
}

// ── 渲染入口 ────────────────────────────────────────────────
void KLineChart::renderAll() {
    // 清空场景: 删除所有 QGraphicsItem，释放内存
    scene()->clear();

    // 无数据 → 清空场景即可，无需绘制
    if (bars_.isEmpty()) return;

    // ── 计算 K 线宽度 ──
    // chartW: 蜡烛图绘制区域的可用宽度
    double chartW = width() - PAD_LEFT - PAD_RIGHT;

    // pixelPerBar: 每根 K 线在场景坐标中占用的像素宽度
    // 公式: chartW / visibleCount_ → 将可视区域精确分配
    // qMax(1.0, ...): 确保至少 1 像素 (即使缩放极小也能看到线条)
    double pixelPerBar = qMax(1.0, chartW / visibleCount_);

    // 钳位到 candleMinWidth~candleMaxWidth 范围
    // 注意: 这里修改 cfg_.barWidth 仅作为记录，实际绘制使用 barPixelW_
    cfg_.barWidth = qBound(cfg_.candleMinWidth, (int)pixelPerBar, cfg_.candleMaxWidth);

    // barPixelW_: 实际绘制的像素宽度 (浮点数，用于 addRect 的 w 参数)
    barPixelW_ = pixelPerBar;

    // ── 按图层顺序绘制 ──
    // 绘制顺序决定 visual overlap (后画的内容覆盖先画的):
    //
    //   底层: 网格线 (drawGrid)
    //         ↓
    //   蜡烛图 (drawCandles) — 主体内容
    //         ↓
    //   成交量柱 (drawVolumeBars)
    //         ↓
    //   框选色块 (drawSelection) — Z=5, 半透明覆盖
    //         ↓
    //   形态标记 (drawPatternMarkers) — Z=12, 最顶层之一
    //         ↓
    //   价格轴标签 (drawPriceLabels) — 左侧固定
    //         ↓
    //   时间轴标签 (drawTimeLabels) — 底部固定
    //         ↓
    //   顶层: 十字光标 (drawCrosshair) — 条件渲染
    //
    drawGrid();
    drawCandles();
    drawVolumeBars();
    drawSelection();
    if (showMarkers_) drawPatternMarkers();
    drawPriceLabels();
    drawTimeLabels();
    if (crosshair_.visible) drawCrosshair();
}

} // namespace klc
