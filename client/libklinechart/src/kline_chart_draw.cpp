// =============================================================================
// libklinechart/src/kline_chart_draw.cpp
// =============================================================================
// 模块: libklinechart — K 线图表控件 绘制层 (KLineChart 成员实现之一)
//
// 本文件实现 KLineChart 的全部图层绘制方法 (drawXxx):
//   网格 / 蜡烛 / 成交量柱 / 时间轴标签 / 价格轴标签 /
//   十字光标 / 形态标记 / 框选色块 / 背景。
//
// 与 kline_chart.cpp (核心: 生命周期/数据/坐标映射/renderAll) 及
// kline_chart_interaction.cpp (交互事件/选区状态) 同属一个类的拆分实现。
//
#include "../include/kline_chart.h"
#include <QPainter>
#include <QGraphicsTextItem>
#include <QDateTime>
#include <QFont>
#include <QPolygonF>
#include <QtMath>

namespace klc {

// ── 蜡烛图绘制 ──────────────────────────────────────────────
void KLineChart::drawCandles() {
    // 防御: 价格范围无效时不绘制 (可能数据全部无效或只有一根平盘K线)
    if (priceMax_ <= priceMin_) return;

    // 逐根绘制可见范围内的 K 线
    for (int i = 0; i < visibleCount_; i++) {
        const auto& b = bars_[startIdx_ + i];

        // 跳过无效 Bar (datetime 无效 或 high<low)
        if (!b.isValid()) continue;

        // ── 计算场景坐标 ──
        // x: K 线左边缘的场景 X 坐标
        //   i × barPixelW_: 第 i 根 K 线相对于第一条的累积像素偏移
        //   + PAD_LEFT: 加上左侧内边距偏移
        double x = PAD_LEFT + i * barPixelW_;

        // yO/yC/yH/yL: 开/收/高/低价对应的场景 Y 坐标
        // (Y 轴向下, 高价→小Y, 低价→大Y)
        double yO = priceToY(b.open);
        double yC = priceToY(b.close);
        double yH = priceToY(b.high);
        double yL = priceToY(b.low);

        // ── 影线 (Wick / Shadow) ──
        // 影线从最高价 (yH) 画到最低价 (yL)，垂直居中于 K 线。
        // x + barPixelW_/2.0: 影线位于 K 线水平中心。
        // QPen(theme_.wickColor, 1): 1 像素宽，颜色来自主题。
        scene()->addLine(x + barPixelW_ / 2.0, yH,
                         x + barPixelW_ / 2.0, yL,
                         QPen(theme_.wickColor, 1));

        // ── 实体 (Body / Real Body) ──
        bool up = b.isRising();          // close ≥ open → 阳线
        QColor body = up ? theme_.candleUp : theme_.candleDown;

        // top: 实体上沿 Y 坐标 (取 yO/yC 中较小者, 即更高位置)
        double top = qMin(yO, yC);

        // h: 实体高度 (取 yO/yC 差的绝对值, 至少 1 像素保证可见)
        // 十字星 (doji) 时 yO≈yC, h=1 保证可见一个像素点
        double h   = qMax(qAbs(yC - yO), 1.0);

        // barPixelW_ - 0.5: 实体宽度略小于间隔，留出 0.5px 视觉间距
        scene()->addRect(x, top, qMax(1.0, barPixelW_ - 0.5), h,
                         Qt::NoPen, QBrush(body));
        // Qt::NoPen: 实体无边框 (纯色填充, 全由 QBrush 决定颜色)
    }
}

// ── 成交量柱绘制 ────────────────────────────────────────────
void KLineChart::drawVolumeBars() {
    // 防御: 成交量为 0 (如股票停牌期间) → 不绘制成交量区
    if (volMax_ < 0.01) return;

    // ── 成交量区域布局 ──
    //   chartTop: 蜡烛图底部的 Y 坐标
    //     = PAD_TOP + (height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT)
    //     = height() - PAD_BOTTOM - VOL_HEIGHT
    //
    //   volAreaH: 音量柱有效绘制高度 (VOL_HEIGHT - 10 留出底部标签空间)
    //   volAreaTop: 音量柱顶部 Y (柱从底部向上生长)
    //
    double chartTop   = PAD_TOP + (height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT);
    double volAreaH   = VOL_HEIGHT - 10;      // 音量柱最大高度
    double volAreaTop = chartTop + 5;          // 成交量区顶部 (5px 间距)

    for (int i = 0; i < visibleCount_; i++) {
        const auto& b = bars_[startIdx_ + i];
        double x = PAD_LEFT + i * barPixelW_;

        // vh: 音量柱高度 = (当前量 / 最大量) × 可用高度
        // 公式: 比例映射，最大量用满 VOL_HEIGHT，小量按比例缩减
        double vh = (b.volume / volMax_) * volAreaH;

        // up: 跟随蜡烛颜色 (阳线红量/阴线绿量)
        bool up = b.isRising();
        QColor c = up ? theme_.volumeUp : theme_.volumeDown;

        // 成交量柱从底部 (volAreaTop + volAreaH) 向上绘制:
        //   rect.y = volAreaTop + volAreaH - vh (上移 vh 像素)
        //   rect.h = vh
        // 这样柱子底部对齐，顶部高度反映成交量大小
        scene()->addRect(x, volAreaTop + volAreaH - vh,
                         qMax(1.0, barPixelW_ - 0.5), vh,
                         Qt::NoPen, QBrush(c));
    }
}

// ── 网格线 ──────────────────────────────────────────────────
void KLineChart::drawGrid() {
    // 绘图区域尺寸
    double chartH = height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT;  // 蜡烛区高度
    double chartW = width() - PAD_LEFT - PAD_RIGHT;                // 蜡烛区宽度

    // 网格线样式: 虚线、细线、来自主题颜色
    QPen grid(theme_.gridLine, 1, Qt::DotLine);

    // ── 水平网格线 (价格线) ──
    // 绘制 5 条水平线 (i=0,1,2,3,4) 将蜡烛区均分为 4 等份
    // 每条线的 Y 坐标: PAD_TOP + i × chartH/4
    for (int i = 0; i <= 4; i++) {
        double y = PAD_TOP + i * chartH / 4.0;
        scene()->addLine(PAD_LEFT, y, PAD_LEFT + chartW, y, grid);
    }

    // ── 垂直网格线 (时间线) ──
    // 绘制 5 条垂直线将蜡烛区均分为 4 等份
    for (int i = 0; i <= 4; i++) {
        double x = PAD_LEFT + i * chartW / 4.0;
        scene()->addLine(x, PAD_TOP, x, PAD_TOP + chartH, grid);
    }
}

// ── 时间标签 ────────────────────────────────────────────────
void KLineChart::drawTimeLabels() {
    // 无可视数据 → 提前返回
    if (visibleCount_ <= 0) return;

    double chartW = width() - PAD_LEFT - PAD_RIGHT;
    double labelY = height() - PAD_BOTTOM + 6;  // 标签 Y 坐标 (底部)

    // ── 降采样/自适应标签间隔 ──
    // 当可见 K 线数量大时，按间隔跳过部分标签，防止文字重叠:
    //   visibleCount_ > 30  → 每 5 根显示        (约 6 个标签)
    //   visibleCount_ > 60  → 每 10 根显示       (约 6 个标签)
    //   visibleCount_ > 120 → 每 20 根显示       (约 6 个标签)
    //   visibleCount_ > 240 → 每 50 根显示       (约 5 个标签)
    //
    // 关键是保持标签密度 ≈ 5~6 个，避免文字堆叠。
    //
    int step = 1;
    if (visibleCount_ > 30)  step = 5;
    if (visibleCount_ > 60)  step = 10;
    if (visibleCount_ > 120) step = 20;
    if (visibleCount_ > 240) step = 50;

    QFont f; f.setPixelSize(9);  // 9px 像素字体 (确保缩放时不变形)

    for (int i = 0; i < visibleCount_; i += step) {
        const auto& b = bars_[startIdx_ + i];
        double x = PAD_LEFT + i * barPixelW_;

        // 超出图表右边界的标签不绘制
        if (x > PAD_LEFT + chartW + barPixelW_) break;

        // ── 标签格式化 (根据周期) ──
        QString label;
        if (period_ >= Period::DAILY) {
            // 日线/周线: 只显示月-日 (如 "06-08")
            label = b.datetime.toString("MM-dd");
        } else if (period_ >= Period::HOUR1) {
            // 小时线: 默认显示时:分 (如 "09:30")
            // 但 0 点或第一根线同时显示日期 (方便跨日辨认)
            label = b.datetime.toString("HH:mm");
            if (b.datetime.time().hour() == 0 || i == 0)
                label = b.datetime.toString("MM-dd HH:mm");
        } else {
            // 分钟线: 默认显示时:分
            // 跨日时 (当前 K 线日期不同于上一根标签日期) 显示完整日期
            label = b.datetime.toString("HH:mm");
            if (i == 0 ||
                bars_[startIdx_ + i].datetime.date() !=
                bars_[startIdx_ + qMax(0, i - step)].datetime.date())
                label = b.datetime.toString("MM-dd HH:mm");
        }

        // 创建 QGraphicsTextItem 并定位在 K 线水平中心
        auto* t = scene()->addText(label, f);
        t->setDefaultTextColor(theme_.textColor);
        QRectF r = t->boundingRect();
        // 水平居中: K线中心 X - 文字宽度一半
        t->setPos(x + barPixelW_ / 2.0 - r.width() / 2.0, labelY);
        t->setZValue(10);  // 稍高 Z 值保证不被蜡烛/量柱覆盖
    }
}

// ── 价格标签 ────────────────────────────────────────────────
void KLineChart::drawPriceLabels() {
    double chartH = height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT;

    // addLabel lambda: 在指定 (price, y) 位置创建价格文本
    auto addLabel = [&](double price, double y) {
        auto* t = scene()->addText(QString::number(price, 'f', 0));  // 整数格式
        t->setDefaultTextColor(theme_.textColor);
        t->setPos(5, y - 10);  // 文本左上角定位: 左侧 5px, 垂直居中在网格线上
        QFont f; f.setPixelSize(10);
        t->setFont(f);
    };

    // 绘制 5 个价格标签，对应 5 条水平网格线
    // 价格从高到低 (priceMax → priceMin), 均分为 4 段
    for (int i = 0; i <= 4; i++) {
        double price = priceMax_ - (priceMax_ - priceMin_) * i / 4.0;
        double y = PAD_TOP + i * chartH / 4.0;
        addLabel(price, y);
    }
}

// ── 十字光标 ────────────────────────────────────────────────
void KLineChart::drawCrosshair() {
    // 不可见 → 不绘制
    if (!crosshair_.visible) return;

    // 虚线样式: 半透明颜色、1px 宽、虚线
    QPen pen(theme_.crosshairLine, 1, Qt::DashLine);

    // ── 竖线: 从顶部到底部，固定在光标所在 K 线的 X 坐标 ──
    scene()->addLine(crosshair_.pos.x(), PAD_TOP,
                     crosshair_.pos.x(), height() - PAD_BOTTOM, pen);

    // ── 横线: 从左到右，固定在光标的 Y 坐标 ──
    scene()->addLine(PAD_LEFT, crosshair_.pos.y(),
                     width() - PAD_RIGHT, crosshair_.pos.y(), pen);

    // ── 价格标签 (右上角跟随) ──
    auto* label = scene()->addText(crosshair_.priceLabel);
    label->setDefaultTextColor(Qt::white);
    QRectF r = label->boundingRect();

    // 标签定位: 图表右边缘内侧, 横线上方
    label->setPos(width() - PAD_RIGHT - r.width() - 5,
                  crosshair_.pos.y() - r.height() - 5);

    // 价格标签背景: 在文字下面叠加半透明矩形, 提高可读性
    auto* bg = scene()->addRect(label->pos().x() - 3, label->pos().y() - 2,
                                 r.width() + 6, r.height() + 4,
                                 Qt::NoPen, QBrush(theme_.priceLabelBg));
    bg->setZValue(label->zValue() - 1);  // 背景在文字下方一层
}

// ── 形态标记绘制 ────────────────────────────────────────────
void KLineChart::drawPatternMarkers() {
    // 无标记或无数据 → 跳过
    if (markers_.isEmpty() || bars_.isEmpty()) return;

    QFont f; f.setPixelSize(10);
    double arrowH = 10;  // 小三角箭头高度 (像素)

    for (const auto& m : markers_) {
        // 裁剪: 只绘制在当前可见范围内的标记 (性能优化)
        if (m.barIndex < startIdx_ || m.barIndex >= startIdx_ + visibleCount_)
            continue;

        // 标记 X 坐标: 对应 K 线水平中心
        double x = PAD_LEFT + (m.barIndex - startIdx_) * barPixelW_
                   + barPixelW_ / 2.0;

        // ── 标记 Y 坐标 (基于蜡烛最高/最低价) ──
        double yBase;
        if (m.position >= 0) {
            // 上方标记: 位于最高价之上
            //   topY = 最高价的 Y 坐标 → yBase = topY - arrowH - 2
            const auto& bar = bars_[m.barIndex];
            double topY = priceToY(bar.high);
            yBase = topY - arrowH - 2;
        } else {
            // 下方标记: 位于最低价之下
            //   botY = 最低价的 Y 坐标 → yBase = botY + arrowH + 2
            const auto& bar = bars_[m.barIndex];
            double botY = priceToY(bar.low);
            yBase = botY + arrowH + 2;
        }

        // ── 小三角箭头 ──
        //   position >= 0: △ 尖朝上 (▼ 实际: 从尖到两个底角)
        //   position < 0:  ▽ 尖朝下 (▲ 实际: 从两个底角到尖)
        QPolygonF tri;
        if (m.position >= 0) {
            // 尖朝上的三角: 顶点在上, 底边在下
            //   (x, yBase-arrowH) 尖
            //   (x-4, yBase) (x+4, yBase) 底边
            tri << QPointF(x, yBase - arrowH)
                << QPointF(x - 4, yBase)
                << QPointF(x + 4, yBase);
        } else {
            // 尖朝下的三角: 顶点在下, 底边在上
            //   (x, yBase+arrowH) 尖
            //   (x-4, yBase) (x+4, yBase) 底边
            tri << QPointF(x, yBase + arrowH)
                << QPointF(x - 4, yBase)
                << QPointF(x + 4, yBase);
        }
        scene()->addPolygon(tri, Qt::NoPen, QBrush(m.color));

        // ── 标签文字 ──
        auto* t = scene()->addText(m.label, f);
        t->setDefaultTextColor(m.color);
        QRectF r = t->boundingRect();

        // 文字水平居中于三角
        double tx = x - r.width() / 2.0;
        // 文字垂直位置: 在三角外侧
        double ty = (m.position >= 0)
            ? yBase - arrowH - r.height() - 1   // 上方: 在三角之上
            : yBase + arrowH + 1;                // 下方: 在三角之下
        t->setPos(tx, ty);
        t->setZValue(12);  // 高于蜡烛和量柱

        // ── 文字背景框 ──
        // 半透明深色背景提高文字在嘈杂蜡烛图上的可读性
        auto* bg = scene()->addRect(tx - 2, ty - 1,
                                     r.width() + 4, r.height() + 2,
                                     Qt::NoPen,
                                     QBrush(QColor(30, 30, 46, 180)));
        bg->setZValue(t->zValue() - 1);  // 背景在文字下层
    }
}

// ── 框选绘制 ────────────────────────────────────────────────
void KLineChart::drawSelection() {
    // ── 确定选框范围 ──
    // 选框有两个状态:
    //   1. selecting_ = true  (正在拖拽): 使用 selectStartIdx_/selectEndIdx_
    //   2. selecting_ = false (已确认):  使用 selectStartIdxConfirmed_/selectEndIdxConfirmed_
    //
    int s0 = -1, s1 = -1;
    if (selecting_) {
        s0 = qMin(selectStartIdx_, selectEndIdx_);
        s1 = qMax(selectStartIdx_, selectEndIdx_);
    } else if (selectStartIdxConfirmed_ >= 0) {
        s0 = selectStartIdxConfirmed_;
        s1 = selectEndIdxConfirmed_;
    }

    // 选框完全在可视范围外 → 不绘制
    if (s0 < startIdx_ || s1 < startIdx_ ||
        s0 >= startIdx_ + visibleCount_) return;

    // ── 裁剪到可视范围 ──
    int visS = qMax(s0, startIdx_);
    int visE = qMin(s1, startIdx_ + visibleCount_ - 1);
    if (visS > visE) return;

    // ── 选框几何 ──
    // x0/x1: 选框左右边界 (场景坐标)
    //   visS - startIdx_: 选框起始在可视区域的偏移
    //   visE - startIdx_ + 1: +1 让右边界覆盖最后一根 K 线
    //
    double x0 = PAD_LEFT + (visS - startIdx_) * barPixelW_;
    double x1 = PAD_LEFT + (visE - startIdx_ + 1) * barPixelW_;

    // y0/y1: 选框上下边界 = 绘图区顶部/底部
    double y0 = priceToY(priceMax_);  // 最高价 → 最小 Y (顶部)
    double y1 = priceToY(priceMin_);  // 最低价 → 最大 Y (底部)
    double chartW = width() - PAD_LEFT - PAD_RIGHT;

    // ── 选框底色 (半透明蓝) ──
    // QColor(137, 180, 250, 25): Catppuccin Blue 配色, alpha=25 极轻覆盖
    auto* selBg = scene()->addRect(
        qMax(x0, (double)PAD_LEFT), y0,
        qMin(x1 - x0, chartW), y1 - y0,
        Qt::NoPen, QBrush(QColor(137, 180, 250, 25)));
    selBg->setZValue(5);  // 在蜡烛之上、标签之下

    // ── 选框左右边界线 ──
    scene()->addLine(x0, y0, x0, y1, QPen(QColor(137, 180, 250, 80), 1));
    scene()->addLine(x1, y0, x1, y1, QPen(QColor(137, 180, 250, 80), 1));

    // ── 选区信息标签 (仅在已确认的选区绘制) ──
    if (selectStartIdxConfirmed_ >= 0 && s0 >= 0) {
        // 计算选区内的极值价格
        const auto& b0 = bars_[s0];
        const auto& b1 = bars_[s1];
        double selHigh = b0.high, selLow = b0.low;
        for (int i = s0; i <= s1; i++) {
            selHigh = qMax(selHigh, bars_[i].high);
            selLow  = qMin(selLow,  bars_[i].low);
        }

        // 格式化信息标签:
        //   例: "15 根K线 | 最高 102.50 | 最低 98.30 | 06-08 09:30 → 06-08 14:00"
        QString label = QString::fromUtf8(
            "%1 根K线 | 最高 %2 | 最低 %3 | %4 → %5")
            .arg(s1 - s0 + 1)
            .arg(QString::number(selHigh, 'f', 2))
            .arg(QString::number(selLow, 'f', 2))
            .arg(b0.datetime.toString("MM-dd HH:mm"))
            .arg(b1.datetime.toString("MM-dd HH:mm"));

        auto* t = scene()->addText(label);
        t->setDefaultTextColor(QColor("#cdd6f4"));  // 浅蓝白色
        QFont f; f.setPixelSize(11); t->setFont(f);
        t->setPos(x0 + 4, y0 - 20);  // 左上角定位: 选框内右侧偏移
        t->setZValue(15);  // 最顶层
    }
}

// ── 背景绘制 ────────────────────────────────────────────────
void KLineChart::drawBackground(QPainter* painter, const QRectF& rect) {
    // 覆盖默认背景以使用主题定义的背景色
    // QGraphicsView 默认背景是 QPalette::Base, 这里改为 theme_.background
    painter->fillRect(rect, theme_.background);
}

} // namespace klc
