// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_chart_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// MACD 曲线图多周期窗口实现
//   QMdiArea 内嵌每周期 MACD 三线图, QGraphicsView 自绘
//   绘制 DIF(白色 #cdd6f4) / DEA(粉色 #f38ba8) / MACD柱(红 #ef5350 涨 / 绿 #26a69a 跌)
//
// 架构:
//   MacdChartDialog (FramelessWindow)
//   ├── QMdiArea → 容纳所有周期子窗口
//   │   ├── QMdiSubWindow "周线 MACD" → MacdChartView
//   │   ├── QMdiSubWindow "日线 MACD" → MacdChartView
//   │   ├── ... (60min, 15min, 5min, 3min, 1min)
//   │   └── MacdChartView (QGraphicsView)
//   │       ├── QGraphicsScene
//   │       │   ├── QPainterPath (DIF 线 / DEA 线)
//   │       │   ├── QGraphicsRectItem* (MACD 柱)
//   │       │   ├── QGraphicsLineItem* (十字线)
//   │       │   └── QGraphicsTextItem* + QGraphicsRectItem* (悬浮信息框)

#include "macd_chart_dialog.h"
#include <QVBoxLayout>
#include <QMdiSubWindow>
#include <QMdiArea>
#include <QGraphicsScene>
#include <QGraphicsLineItem>
#include <QPen>
#include <QPainterPath>
#include <algorithm>

// ═══════════════════════════════════════════
// MacdChartDialog — MDI 容器窗口
// ═══════════════════════════════════════════
MacdChartDialog::MacdChartDialog(const QString& tsCode,
                                   const QMap<QString, QVector<MacdRow>>& allPeriodData,
                                   int fast, int slow, int sig,
                                   QWidget* parent)
    : FramelessWindow("macd-chart-dialog", parent),
      tsCode_(tsCode), allData_(allPeriodData), fast_(fast), slow_(slow), sig_(sig)
{
    setupUi();
}

// 搭建 MDI 界面: 暗色主题, 按固定周期顺序 (周→1min) 创建子窗口, 默认平铺
void MacdChartDialog::setupUi() {
    setWindowTitle(tsCode_ + " MACD曲线图");
    resize(1200, 800);
    setMinimumSize(600, 400);

    // MDI 容器: 支持水平和垂直滚动条
    mdiArea_ = new QMdiArea(this);
    mdiArea_->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    mdiArea_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    // 暗色主题: Catppuccin Mocha 配色
    mdiArea_->setBackground(QColor("#1e1e2e"));
    mdiArea_->setStyleSheet(R"(
        QMdiArea { background: #1e1e2e; }
        QMdiSubWindow {
            background: #242438;
            border: 1px solid #45475a;
        }
        QMdiSubWindow:title {
            background: #242438;
            color: #f9e2af;
            font-size: 12px;
            font-weight: bold;
            padding: 6px 12px;
        }
    )");

    contentLayout()->addWidget(mdiArea_);

    // 按固定顺序创建子窗口: 大周期在上, 便于对比周线/日线趋势与分钟线细节
    static const QStringList kPeriods = {"周线","日线","60min","15min","5min","3min","1min"};
    for (const auto& period : kPeriods) {
        if (allData_.contains(period) && !allData_[period].isEmpty()) {
            createSubWindow(period, allData_[period]);
        }
    }

    // 默认平铺: 自动等分空间, 方便一屏对比所有周期
    if (mdiArea_->subWindowList().size() > 0) {
        mdiArea_->tileSubWindows();
    }
}

// 为指定周期创建 MDI 子窗口 (QMdiSubWindow + MacdChartView)
void MacdChartDialog::createSubWindow(const QString& period, const QVector<MacdRow>& data) {
    auto* view = new MacdChartView(period, data);
    auto* sub = mdiArea_->addSubWindow(view);
    sub->setWindowTitle(period + " MACD");
    sub->setAttribute(Qt::WA_DeleteOnClose);
    sub->resize(350, 250);
    sub->show();
}

// ═══════════════════════════════════════════
// MacdChartView — QGraphicsView 自绘图表
// ═══════════════════════════════════════════

// 初始化 QGraphicsView: 抗锯齿, 全视口更新, 暗色背景, 初始显示最近 50 根柱
MacdChartView::MacdChartView(const QString& period, const QVector<MacdRow>& data, QWidget* parent)
    : QGraphicsView(parent), period_(period), data_(data)
{
    scene_ = new QGraphicsScene(this);
    setScene(scene_);
    setRenderHint(QPainter::Antialiasing, true);
    setViewportUpdateMode(QGraphicsView::FullViewportUpdate);
    setBackgroundBrush(QColor("#1e1e2e"));
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setStyleSheet("border: none;");

    // 初始显示最近50根柱（清晰可读）
    if (data_.size() > 50) {
        visibleRange_ = 50.0 / data_.size();
        xOffset_ = 0;
    }

    if (!data_.isEmpty()) drawChart();
}

void MacdChartView::setData(const QVector<MacdRow>& data) {
    data_ = data;
    drawChart();
}

void MacdChartView::resizeEvent(QResizeEvent* event) {
    QGraphicsView::resizeEvent(event);
    if (!data_.isEmpty()) drawChart();
}

// 核心绘制算法
//
// 坐标系:
//   左上角 (paddingLeft, paddingTop) → 右下角 (width-padR, height-padB)
//   Y 轴: 上 = yMax (DIF/DEA 最高), 下 = yMin (DIF/DEA 最低)
//   零轴: zeroY = 映射 y=0 到 Y 坐标
//   MACD 柱: 从零轴向上 (红涨) / 向下 (绿跌) 绘制
//
// 降采样: 可见柱子数 > maxVisibleBars_ 时, barStep > 1, 跳步绘制柱子
//          线不受限制, 全部绘制 (保证曲线平滑)
void MacdChartView::drawChart() {
    scene_->clear();
    if (data_.isEmpty()) return;

    const double w = viewport()->width();
    const double h = viewport()->height();
    const double paddingLeft = 60, paddingRight = 20, paddingTop = 20, paddingBottom = 30;
    const double chartW = w - paddingLeft - paddingRight;
    const double chartH = h - paddingTop - paddingBottom;
    const int totalN = data_.size();

    // ── 计算可见数据范围 ──
    int visibleN = std::max(1, (int)(totalN * visibleRange_));
    int startIdx = (int)((totalN - visibleN) * (1.0 - xOffset_));
    int endIdx = startIdx + visibleN;
    if (endIdx > totalN) endIdx = totalN;
    if (startIdx < 0) startIdx = 0;
    visibleN = endIdx - startIdx;
    if (visibleN < 1) return;

    // ── 降采样步长（柱在密集时按步长跳着画，线正常画） ──
    int barStep = 1;
    if (visibleN > maxVisibleBars_) {
        barStep = visibleN / maxVisibleBars_ + 1;
    }

    // ── 计算 Y 轴范围 (仅可见数据) ──
    double yMin = 1e18, yMax = -1e18;
    double macdAbsMax = 0;
    for (int i = startIdx; i < endIdx; i++) {
        const auto& r = data_[i];
        yMin = std::min({yMin, r.dif, r.dea});
        yMax = std::max({yMax, r.dif, r.dea});
        macdAbsMax = std::max(macdAbsMax, std::abs(r.macd));
    }
    if (yMax == yMin) { yMax += 1; yMin -= 1; }  // 防止除零

    // 零轴 Y 坐标和 MACD 柱缩放系数
    const double zeroY = paddingTop + chartH * (yMax / (yMax - yMin));
    const double macdScale = chartH * 0.25 / (macdAbsMax > 0 ? macdAbsMax : 1);

    // ── 背景网格 ──
    QPen gridPen(QColor("#313244"), 0.5);
    for (int i = 0; i <= 4; i++) {
        double y = paddingTop + chartH * i / 4.0;
        scene_->addLine(paddingLeft, y, paddingLeft + chartW, y, gridPen);
    }

    // ── 零轴 ──
    scene_->addLine(paddingLeft, zeroY, paddingLeft + chartW, zeroY, QPen(QColor("#585b70"), 1));

    // ── DIF 线 (白色) ──
    // ── DEA 线 (粉色) ──
    // 使用 QPainterPath 绘制平滑折线, 逐点添加可见范围内的数据
    QPainterPath difPath;
    QPainterPath deaPath;
    bool difStarted = false, deaStarted = false;

    for (int i = startIdx; i < endIdx; i++) {
        int vi = i - startIdx;  // 可见索引
        double x = paddingLeft + chartW * vi / (visibleN - 1);
        const auto& r = data_[i];

        // DIF
        double difY = paddingTop + chartH * (yMax - r.dif) / (yMax - yMin);
        if (!difStarted) { difPath.moveTo(x, difY); difStarted = true; }
        else difPath.lineTo(x, difY);

        // DEA
        double deaY = paddingTop + chartH * (yMax - r.dea) / (yMax - yMin);
        if (!deaStarted) { deaPath.moveTo(x, deaY); deaStarted = true; }
        else deaPath.lineTo(x, deaY);

        // MACD 柱 — 降采样（只画 barStep 步长的柱子）
        if (r.macd != 0 && vi % barStep == 0) {
            double macdTop = zeroY - r.macd * macdScale;
            double barW = std::max(1.0, chartW / (visibleN / barStep) * 0.6);
            QColor barColor = r.macd >= 0 ? QColor("#ef5350") : QColor("#26a69a");
            scene_->addRect(x - barW/2, std::min(zeroY, macdTop), barW, std::abs(macdTop - zeroY),
                           Qt::NoPen, barColor);
        }
    }

    // 添加到 scene: DIF=白线宽1.5, DEA=粉线宽1.5
    scene_->addPath(difPath, QPen(QColor("#cdd6f4"), 1.5));
    scene_->addPath(deaPath, QPen(QColor("#f38ba8"), 1.5));

    // ── 标题 (左上角) ──
    auto* title = scene_->addText(period_ + " MACD");
    title->setDefaultTextColor(QColor("#cdd6f4"));
    title->setPos(paddingLeft + 5, 2);
    QFont titleFont;
    titleFont.setPointSize(9);
    titleFont.setBold(true);
    title->setFont(titleFont);

    // ── Y 轴标签 (可见范围内最新值) ──
    const auto& latest = data_[endIdx - 1];
    auto* difLabel = scene_->addText(QString("DIF:%1").arg(latest.dif, 0, 'f', 2));
    difLabel->setDefaultTextColor(QColor("#cdd6f4"));
    difLabel->setPos(paddingLeft + 5, 16);
    QFont labelFont;
    labelFont.setPointSize(8);
    difLabel->setFont(labelFont);

    auto* deaLabel = scene_->addText(QString("DEA:%1").arg(latest.dea, 0, 'f', 2));
    deaLabel->setDefaultTextColor(QColor("#f38ba8"));
    deaLabel->setPos(paddingLeft + 100, 16);
    deaLabel->setFont(labelFont);

    auto* macdLabel = scene_->addText(QString("MACD:%1").arg(latest.macd, 0, 'f', 2));
    macdLabel->setDefaultTextColor(latest.macd >= 0 ? QColor("#ef5350") : QColor("#26a69a"));
    macdLabel->setPos(paddingLeft + 200, 16);
    macdLabel->setFont(labelFont);

    // ── 坐标轴 ──
    scene_->addLine(paddingLeft, paddingTop, paddingLeft, paddingTop + chartH, QPen(QColor("#45475a"), 1));
    scene_->addLine(paddingLeft, paddingTop + chartH, paddingLeft + chartW, paddingTop + chartH, QPen(QColor("#45475a"), 1));

    // ── X 轴时间标签（可见范围内） ──
    if (visibleN > 0) {
        QString dtFmt = (period_ == "日线" || period_ == "周线") ? "MM-dd" : "HH:mm";
        int step = std::max(1, visibleN / 6);
        for (int i = startIdx; i < endIdx; i += step) {
            int vi = i - startIdx;
            double x = paddingLeft + chartW * vi / (visibleN - 1);
            auto* dtLabel = scene_->addText(data_[i].datetime.toString(dtFmt));
            dtLabel->setDefaultTextColor(QColor("#6c7086"));
            QFont dtFont;
            dtFont.setPointSize(7);
            dtLabel->setFont(dtFont);
            dtLabel->setPos(x - 15, paddingTop + chartH + 2);
        }
        // 最后一个
        double x = paddingLeft + chartW;
        auto* dtLabel = scene_->addText(data_[endIdx - 1].datetime.toString(dtFmt));
        dtLabel->setDefaultTextColor(QColor("#6c7086"));
        QFont dtFont;
        dtFont.setPointSize(7);
        dtLabel->setFont(dtFont);
        dtLabel->setPos(x - 15, paddingTop + chartH + 2);
    }

    // ── 十字线: 最后添加, 设置最高 zValue 保持渲染层级在顶层 ──
    createCrosshair();
}

// ── 创建十字线组件 ──
// 初始化不可见, 鼠标进入视口时显示; zValue=100 保证在所有绘制元素之上
void MacdChartView::createCrosshair() {
    QPen crossPen(QColor("#585b70"), 0.5, Qt::DashLine);
    crossH_ = scene_->addLine(0, 0, 0, 0, crossPen);
    crossV_ = scene_->addLine(0, 0, 0, 0, crossPen);
    crossH_->setZValue(100);
    crossV_->setZValue(100);
    crossH_->setVisible(false);
    crossV_->setVisible(false);

    // 悬浮信息框: 半透明深色背景 + 亮色文字
    cursorInfoBg_ = scene_->addRect(0, 0, 160, 80, QPen(QColor("#45475a")), QBrush(QColor(30, 30, 46, 220)));
    cursorInfoText_ = scene_->addText("", QFont("monospace", 9));
    cursorInfoText_->setDefaultTextColor(QColor("#cdd6f4"));
    cursorInfoBg_->setZValue(101);
    cursorInfoText_->setZValue(102);
    cursorInfoBg_->setVisible(false);
    cursorInfoText_->setVisible(false);
}

// ── 更新悬浮信息框 ──
void MacdChartView::updateCursorInfo(const QPointF& sp) {
    if (!cursorInfoBg_ || !cursorInfoText_ || data_.isEmpty()) return;

    const double padL = 60, padR = 20;
    const double chartW = viewport()->width() - padL - padR;
    if (chartW <= 0) return;

    int totalN = data_.size();
    int visibleN = std::max(1, (int)(totalN * visibleRange_));
    int startIdx = (int)((totalN - visibleN) * (1.0 - xOffset_));
    if (startIdx < 0) startIdx = 0;

    int vi = (int)((sp.x() - padL) / chartW * (visibleN - 1) + 0.5);
    vi = std::clamp(vi, 0, visibleN - 1);
    int dataIdx = startIdx + vi;
    if (dataIdx < 0 || dataIdx >= data_.size()) {
        cursorInfoBg_->setVisible(false);
        cursorInfoText_->setVisible(false);
        return;
    }

    const auto& row = data_[dataIdx];
    bool isDaily = (period_ == "日线" || period_ == "周线");
    QString dtStr = row.datetime.toString(isDaily ? "yyyy-MM-dd" : "yyyy-MM-dd HH:mm");
    QString info = QString("%1\nDIF:  %2\nDEA:  %3\nMACD: %4")
        .arg(dtStr)
        .arg(row.dif, 0, 'f', 4)
        .arg(row.dea, 0, 'f', 4)
        .arg(row.macd, 0, 'f', 4);
    cursorInfoText_->setPlainText(info);

    // 定位信息框（十字线右下方，避免超出边界）
    double bx = sp.x() + 12;
    double by = sp.y() + 8;
    QRectF bounds = scene_->sceneRect();
    double bw = cursorInfoBg_->rect().width();
    double bh = cursorInfoBg_->rect().height();
    if (bx + bw > bounds.right())  bx = sp.x() - bw - 12;
    if (by + bh > bounds.bottom()) by = sp.y() - bh - 8;
    cursorInfoBg_->setPos(bx, by);
    cursorInfoText_->setPos(bx + 4, by + 2);
    cursorInfoBg_->setVisible(true);
    cursorInfoText_->setVisible(true);
}

// ── 鼠标拖拽平移 ──
// 计算 delta 像素 → xOffset 变化量, 水平滚动历史数据
void MacdChartView::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = true;
        lastMousePos_ = event->pos();
        setCursor(Qt::ClosedHandCursor);
    }
    QGraphicsView::mousePressEvent(event);
}

// ── 鼠标移动: 拖拽平移 + 十字线跟踪 ──
void MacdChartView::mouseMoveEvent(QMouseEvent* event) {
    // 拖拽平移
    if (dragging_) {
        QPoint delta = event->pos() - lastMousePos_;
        lastMousePos_ = event->pos();
        double w = viewport()->width();
        if (w > 0 && visibleRange_ > 0) {
            // delta 像素 → xOffset 变化: 负号 = 左拖往右移
            double dx = -delta.x() / (w * visibleRange_);
            xOffset_ = std::clamp(xOffset_ + dx, 0.0, 1.0);
        }
        drawChart();
    }

    // 十字线跟踪: 映射鼠标位置到 scene 坐标, 更新十字线和信息框
    if (crossH_ && crossV_) {
        QPointF sp = mapToScene(event->pos());
        QRectF bounds = scene_->sceneRect();
        crossH_->setLine(bounds.left(), sp.y(), bounds.right(), sp.y());
        crossV_->setLine(sp.x(), bounds.top(), sp.x(), bounds.bottom());
        crossH_->setVisible(true);
        crossV_->setVisible(true);
        updateCursorInfo(sp);
    }

    QGraphicsView::mouseMoveEvent(event);
}

void MacdChartView::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        dragging_ = false;
        setCursor(Qt::ArrowCursor);
    }
    QGraphicsView::mouseReleaseEvent(event);
}

// ── 滚轮缩放: 以鼠标位置为中心 ──
// zoomFactor=1.15, 向上=放大(缩小 visibleRange_), 向下=缩小
// 缩放后调整 xOffset 保持鼠标指向的数据点位置不变
void MacdChartView::wheelEvent(QWheelEvent* event) {
    const double zoomFactor = 1.15;
    double oldRange = visibleRange_;

    if (event->angleDelta().y() > 0) {
        visibleRange_ /= zoomFactor;  // 放大
    } else {
        visibleRange_ *= zoomFactor;  // 缩小
    }
    visibleRange_ = std::clamp(visibleRange_, 0.01, 1.0);

    // 以鼠标位置为中心缩放: 调整 xOffset 保持指向的数据点位置不变
    if (oldRange != visibleRange_ && visibleRange_ < 1.0) {
        double mouseXRatio = event->position().x() / viewport()->width();
        xOffset_ = std::clamp(xOffset_ + (1.0 - oldRange / visibleRange_) * mouseXRatio, 0.0, 1.0);
    }

    if (visibleRange_ >= 1.0) xOffset_ = 0;  // 显示全部时锁定在最右

    drawChart();
    QGraphicsView::wheelEvent(event);
}

// ── 鼠标进出: 控制十字线和信息框的显示/隐藏 ──
void MacdChartView::enterEvent(QEnterEvent* event) {
    if (crossH_) { crossH_->setVisible(true); crossV_->setVisible(true); }
    if (cursorInfoBg_) { cursorInfoBg_->setVisible(true); cursorInfoText_->setVisible(true); }
    QGraphicsView::enterEvent(event);
}

void MacdChartView::leaveEvent(QEvent* event) {
    if (crossH_) { crossH_->setVisible(false); crossV_->setVisible(false); }
    if (cursorInfoBg_) { cursorInfoBg_->setVisible(false); cursorInfoText_->setVisible(false); }
    QGraphicsView::leaveEvent(event);
}
