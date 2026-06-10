// ==== pattern_diagram_widget.cpp ===============================================
// 模块: 视图层 — 蜡烛图形态 K 线图例自绘组件 (实现)
//
// 自 candlestick_pattern_detail_dialog.cpp 抽出:
//   - K 线图例渲染色系常量
//   - PatternDiagramWidget: QPainter 自绘 K 线图例 (影线/实体/十字星/网格/标签/标题)
//
// 归一化坐标 (0.0-1.0) → 像素坐标 (Y 轴翻转)。

#include "candlestick_pattern_detail_dialog.h"
#include <QPainter>
#include <QFont>
#include <cmath>

// ═══════════════════════════════════════════════════════════════
// 颜色常量 — K 线图例渲染色系
// ═══════════════════════════════════════════════════════════════

static const QColor BULL_CANDLE("#ef5350");      // 阳线填充 — 涨红
static const QColor BULL_BORDER("#c62828");       // 阳线边框 — 深红
static const QColor BEAR_CANDLE("#26a69a");       // 阴线填充 — 跌绿
static const QColor BEAR_BORDER("#1b7a72");       // 阴线边框 — 深绿
static const QColor BG_COLOR("#181825");          // 背景色 — 深靛蓝
static const QColor GRID_COLOR("#252538");        // 网格线色
static const QColor TEXT_COLOR("#a6adc8");        // 通用文字色
static const QColor LABEL_COLOR("#cdd6f4");       // 标签文字色 (略亮)
static const QColor WICK_COLOR("#bac2de");        // 影线色

// ═══════════════════════════════════════════════════════════════
// PatternDiagramWidget — QPainter 自绘 K 线图例
// ═══════════════════════════════════════════════════════════════

PatternDiagramWidget::PatternDiagramWidget(QWidget* parent)
    : QWidget(parent)
{
    setObjectName("patternDiagram");
    setMinimumHeight(220);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    // 禁止 QSS 背景渲染 — 全部由 paintEvent 负责
    setAttribute(Qt::WA_StyledBackground, false);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
}

// setDiagram: 设置图例数据并触发异步重绘
void PatternDiagramWidget::setDiagram(const PatternDiagramData& data) {
    data_ = data;
    update();  // 调度 paintEvent
}

// paintEvent: QPainter 自绘 K 线图例 — 核心绘制引擎
//
// 绘制步骤:
//   1. 填充背景色
//   2. 绘制网格辅助线 (中点实线 + 1/4 3/4 虚线)
//   3. 遍历每根 K 线: 影线 → 实体/十字星 → 底部标签
//   4. 绘制顶部标题
//   5. 绘制边框

void PatternDiagramWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);  // 抗锯齿

    int w = width();
    int h = height();
    QRect area(PAD_LEFT, PAD_TOP, w - PAD_LEFT - PAD_RIGHT, h - PAD_TOP - PAD_BOTTOM);

    // ── 步骤 1: 填充背景 ──
    p.fillRect(rect(), BG_COLOR);

    // ── 步骤 2: 网格辅助线 ──
    // 中点线 (价格中枢, 实线加粗)
    p.setPen(QPen(GRID_COLOR, 1, Qt::DotLine));
    double midY = area.top() + area.height() * 0.5;
    p.drawLine(area.left(), static_cast<int>(midY), area.right(), static_cast<int>(midY));

    // 上下四分位线 (辅助参考, 细虚线)
    double q1Y = area.top() + area.height() * 0.25;
    double q3Y = area.top() + area.height() * 0.75;
    p.setPen(QPen(GRID_COLOR, 0.5, Qt::DotLine));
    p.drawLine(area.left(), static_cast<int>(q1Y), area.right(), static_cast<int>(q1Y));
    p.drawLine(area.left(), static_cast<int>(q3Y), area.right(), static_cast<int>(q3Y));

    // ── 特殊情况: 无数据 ──
    if (data_.candles.isEmpty()) {
        p.setPen(TEXT_COLOR);
        p.setFont(QFont("sans-serif", 14));
        p.drawText(rect(), Qt::AlignCenter, "(无图例数据)");
        return;
    }

    // ── 步骤 3: 逐根绘制 K 线 ──
    int n = data_.candles.size();
    double slotW = static_cast<double>(area.width()) / n;  // 每根 K 线的水平空间宽度

    // 实体半径限制: 多根时自然缩放, 单根时限幅防止过宽
    double bodyHalfW = std::min(slotW * BODY_W * 0.5, 40.0);

    // 垂直方向呼吸空间: 将归一化坐标 [0,1] 映射到绘图区域的 18%-82%
    // 即上下各留 18% 边距, 避免 K 线顶点贴到网格边框
    static constexpr double V_PAD = 0.18;
    double vScale = area.height() * (1.0 - 2.0 * V_PAD);  // 有效绘图高度
    double vBase  = area.top()    + area.height() * V_PAD;  // 绘图顶部 Y

    for (int i = 0; i < n; ++i) {
        const CandleDef& c = data_.candles[i];
        double cx = area.left() + slotW * (i + 0.5);  // K 线中心 X

        // 归一化坐标 → 像素坐标 (Y 轴翻转: price=1.0 → 顶部, price=0.0 → 底部)
        double yOpen  = vBase + vScale * (1.0 - c.open);
        double yClose = vBase + vScale * (1.0 - c.close);
        double yHigh  = vBase + vScale * (1.0 - c.high);
        double yLow   = vBase + vScale * (1.0 - c.low);

        double bodyTop    = std::min(yOpen, yClose);  // 实体顶部像素 Y
        double bodyBottom = std::max(yOpen, yClose);  // 实体底部像素 Y
        double bodyH      = bodyBottom - bodyTop;     // 实体像素高度

        bool bullish = c.bullish;
        QColor fillColor = bullish ? BULL_CANDLE : BEAR_CANDLE;
        QColor borderColor = bullish ? BULL_BORDER : BEAR_BORDER;

        // ── 影线 (Wicks): 从最高价到最低价 ──
        // 十字星时实体高度<1px, 强制保持>=1px 以保证可见性
        if (bodyH < 1.0) bodyH = 1.0;
        p.setPen(QPen(WICK_COLOR, 1.5));
        p.drawLine(QPointF(cx, yHigh), QPointF(cx, bodyTop));      // 上影线
        p.drawLine(QPointF(cx, bodyBottom), QPointF(cx, yLow));    // 下影线

        // ── 实体 (Body): 实心矩形 ──
        // 十字星特殊处理: open≈close (<0.005) → 仅画 2px 水平横线
        if (std::abs(c.open - c.close) < 0.005) {
            p.setPen(QPen(borderColor, 2));
            p.drawLine(QPointF(cx - bodyHalfW, yOpen), QPointF(cx + bodyHalfW, yOpen));
        } else {
            QRectF bodyRect(cx - bodyHalfW, bodyTop, bodyHalfW * 2, bodyH);
            p.setPen(QPen(borderColor, 1));
            p.setBrush(fillColor);
            p.drawRect(bodyRect);
        }

        // ── 底部标签 ──
        if (i < data_.labels.size() && !data_.labels[i].isEmpty()) {
            p.setPen(LABEL_COLOR);
            p.setFont(QFont("sans-serif", 9));
            QRectF labelRect(cx - slotW * 0.45, area.bottom() + 2,
                             slotW * 0.9, PAD_BOTTOM - 4);
            p.drawText(labelRect, Qt::AlignHCenter | Qt::AlignTop, data_.labels[i]);
        }
    }

    // ── 步骤 4: 顶部标题 ──
    if (!data_.title.isEmpty()) {
        p.setPen(QColor("#f5c542"));  // 金色标题
        p.setFont(QFont("sans-serif", 10, QFont::Bold));
        QRectF titleRect(area.left(), 2, area.width(), PAD_TOP - 4);
        p.drawText(titleRect, Qt::AlignHCenter | Qt::AlignBottom, data_.title);
    }

    // ── 步骤 5: 外边框 ──
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor("#313244"), 1));
    p.drawRect(area.adjusted(-1, -1, 1, 1));
}
