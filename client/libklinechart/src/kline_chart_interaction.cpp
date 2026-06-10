// =============================================================================
// libklinechart/src/kline_chart_interaction.cpp
// =============================================================================
// 模块: libklinechart — K 线图表控件 交互层 (KLineChart 成员实现之一)
//
// 本文件实现 KLineChart 的全部交互逻辑:
//   鼠标事件 (按下/移动/释放/双击) — 平移、十字光标、框选;
//   滚轮缩放 (焦点保持); 右键菜单; 窗口尺寸变化;
//   框选/形态标记的状态管理 (setSelectionMode / clearSelection /
//   currentSelection / setPatternMarkers / showPatternMarkers)。
//
// 与 kline_chart.cpp (核心: 生命周期/数据/坐标映射/renderAll) 及
// kline_chart_draw.cpp (图层绘制) 同属一个类的拆分实现。
//
#include "../include/kline_chart.h"
#include <QWheelEvent>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QContextMenuEvent>
#include <QMenu>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QtMath>

namespace klc {

// ── 滚轮缩放 ────────────────────────────────────────────────
void KLineChart::wheelEvent(QWheelEvent* event) {
    // angleDelta().y(): 滚轮滚动角度 (正值=向上滚/放大, 负值=向下滚/缩小)
    int delta = event->angleDelta().y();

    // 保存旧的可见根数 (用于计算焦点保持)
    int oldVisible = cfg_.visibleBars;

    // ── 缩放步长: ±30 根 ──
    // delta > 0 (向上滚/放大): 减少可见根数 (更聚焦)
    // delta < 0 (向下滚/缩小): 增加可见根数 (看更多)
    // qMax(20, ...): 确保最小可见 20 根 (不至于放大到只剩单根)
    cfg_.visibleBars = qMax(20,
        delta > 0 ? cfg_.visibleBars - 30
                  : qMin(bars_.size(), cfg_.visibleBars + 30));

    // ── 焦点保持 (Focus Preservation) ──
    // 缩放时保持鼠标光标所在 K 线在视图中的相对位置不变
    //
    // 算法:
    //   1. 获取光标所在 K 线索引 (cursorIdx)
    //   2. 计算光标在所有可见 K 线中的相对位置 (fraction ∈ [0,1])
    //      fraction = (cursorIdx - startIdx_) / oldVisible
    //   3. 按 fraction 映射到新的 startIdx_:
    //      startIdx_ = cursorIdx - fraction × newVisibleCount
    //
    // 效果: 光标指向的 K 线在缩放前后保持在窗口中的同一相对位置，
    //       放大时周围 K 线被"推开"，缩小时周围 K 线"聚拢"
    //
    int cursorIdx = barIndexAtX(event->position().x());
    if (cursorIdx >= 0 && cursorIdx < bars_.size() && oldVisible > 0) {
        double fraction = (double)(cursorIdx - startIdx_) / oldVisible;
        startIdx_ = cursorIdx - qRound(fraction * cfg_.visibleBars);
        startIdx_ = qBound(0, startIdx_,
                           qMax(0, bars_.size() - cfg_.visibleBars));
    } else {
        // 光标无效时回退到默认行为 (显示最新数据)
        startIdx_ = qMax(0, bars_.size() - cfg_.visibleBars);
    }

    recalcPriceRange();
    renderAll();
}

// ── 鼠标按下 ────────────────────────────────────────────────
void KLineChart::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        // 左键按下时隐藏十字光标 (避免干扰)
        crosshair_.visible = false;

        if (selectionMode_) {
            // ── 选图模式: 开始框选 ──
            int idx = barIndexAtX(event->pos().x());
            if (idx >= 0 && idx < bars_.size()) {
                selectStartIdx_ = idx;    // 记录框选起点
                selectEndIdx_   = idx;    // 初始终点=起点
                selecting_ = true;         // 进入框选状态
                selectStartIdxConfirmed_ = -1;  // 清除上次确认的选区
                selectEndIdxConfirmed_   = -1;
                renderAll();               // 立即绘制选框
            }
        } else {
            // ── 默认模式: 左键平移 ──
            panStartIdx_ = startIdx_;      // 记录平移起始位置
            panStartPos_ = event->pos();    // 记录鼠标起始位置
            leftDragging_ = true;           // 进入平移拖拽状态
        }
    } else if (event->button() == Qt::MiddleButton) {
        // ── 中键始终平移 (与选图模式无关) ──
        panStartIdx_ = startIdx_;
        panStartPos_ = event->pos();
        leftDragging_ = true;
        crosshair_.visible = false;
    }
}

// ── 鼠标移动 ────────────────────────────────────────────────
void KLineChart::mouseMoveEvent(QMouseEvent* event) {
    // ── 场景 1: 框选模式 (鼠标拖拽更新选框) ──
    if (selecting_) {
        int idx = barIndexAtX(event->pos().x());
        // 只有当鼠标指向的 K 线索引改变时才重绘 (减少不必要的重绘)
        if (idx >= 0 && idx < bars_.size() && idx != selectEndIdx_) {
            selectEndIdx_ = idx;  // 更新框选终点
            renderAll();           // 实时重绘选框
        }
        return;  // 框选时不做十字光标和平移
    }

    // ── 场景 2: 平移拖拽模式 ──
    if (leftDragging_) {
        // dx: 从拖拽起点到当前位置的像素偏移 (正=右移鼠标)
        double dx = event->pos().x() - panStartPos_.x();

        if (barPixelW_ > 0) {
            // 像素偏移 → K 线根数偏移:
            //   shift = round(dx / barPixelW_)
            //   鼠标右移 (dx>0) → shift>0 → startIdx_ 减少 (看更晚数据)
            //   鼠标左移 (dx<0) → shift<0 → startIdx_ 增加 (看更早数据)
            int shift = qRound(dx / barPixelW_);

            // newStart = 原始起点 - 偏移量 (鼠标右移=减少起点=向右看)
            int newStart = panStartIdx_ - shift;

            // 钳位到有效范围
            newStart = qBound(0, newStart,
                              qMax(0, bars_.size() - visibleCount_));

            // 仅在起点实际变化时重绘
            if (newStart != startIdx_) {
                startIdx_ = newStart;
                recalcPriceRange();  // 可见区间改变 → 重算价格范围
                renderAll();
            }
        }
        return;  // 平移时不做十字光标
    }

    // ── 场景 3: 默认模式 — 十字光标跟随 ──
    if (!bars_.isEmpty()) {
        int idx = barIndexAtX(event->pos().x());
        if (idx >= 0 && idx < bars_.size()) {
            crosshair_.visible = true;
            const auto& b = bars_[idx];

            // 填充十字光标数据
            crosshair_.barIndex = idx;
            crosshair_.bar = b;

            // 竖线 X: 定位在 K 线水平中心
            //   公式: PAD_LEFT + (idx - startIdx_) × barPixelW_ + barPixelW_/2
            double mouseY = event->pos().y();
            crosshair_.pos = QPointF(
                PAD_LEFT + (idx - startIdx_) * barPixelW_ + barPixelW_ / 2.0,
                mouseY  // 横线 Y: 跟随鼠标实际 Y 坐标
            );

            // 反算鼠标 Y → 价格 (用于价格标签显示)
            crosshair_.priceLabel = QString::number(yToPrice(mouseY), 'f', 2);

            // 时间标签: 格式 yyyy-MM-dd HH:mm
            crosshair_.timeLabel = b.datetime.toString("yyyy-MM-dd HH:mm");

            renderAll();  // 重绘以显示十字光标

            // 通知外部 (如 data-panel 的信息显示)
            emit crosshairMoved(crosshair_);
        }
    }
}

// ── 鼠标释放 ────────────────────────────────────────────────
void KLineChart::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton) {
        if (selecting_) {
            // ── 框选结束 ──
            selecting_ = false;

            // 确认选区: 取起点/终点的 min/max (支持从左到右或从右到左框选)
            selectStartIdxConfirmed_ = qMin(selectStartIdx_, selectEndIdx_);
            selectEndIdxConfirmed_   = qMax(selectStartIdx_, selectEndIdx_);

            renderAll();  // 绘制确认后的选框 (含标签)
            emit selectionChanged(selectStartIdxConfirmed_,
                                  selectEndIdxConfirmed_);
        }
        leftDragging_ = false;  // 结束平移
    }
    if (event->button() == Qt::MiddleButton) {
        leftDragging_ = false;  // 中键释放也结束平移
    }
}

// ── 双击重置 ────────────────────────────────────────────────
void KLineChart::mouseDoubleClickEvent(QMouseEvent*) {
    // 双击: 清除选区 + 恢复默认可见根数 + 重绘
    clearSelection();
    cfg_.visibleBars = 200;  // 恢复默认 200 根 (ChartConfig 默认值)
    recalcPriceRange();
    renderAll();
}

// ── 右键菜单 ────────────────────────────────────────────────
void KLineChart::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);

    // 标题行: 显示并支持点击复制到剪贴板
    if (!title_.isEmpty()) {
        auto* titleAction = menu.addAction(title_);
        QObject::connect(titleAction, &QAction::triggered, [this]() {
            QApplication::clipboard()->setText(title_);
        });
        menu.addSeparator();  // 分隔线
    }

    // 重置视图菜单项
    menu.addAction("🔄 重置视图", [this]() {
        cfg_.visibleBars = 200;  // 恢复默认 200 根
        recalcPriceRange();
        renderAll();
    });

    // 在鼠标全局位置显示菜单
    menu.exec(event->globalPos());
}

// ── 窗口大小变化 ────────────────────────────────────────────
void KLineChart::resizeEvent(QResizeEvent*) {
    // 窗口尺寸变化 → 图表可用区域变化 → 需要重算坐标映射 + 全量重绘
    recalcPriceRange();
    renderAll();
}

// ── 选图模式开关 ────────────────────────────────────────────
void KLineChart::setSelectionMode(bool on) {
    selectionMode_ = on;
    if (!on) clearSelection();  // 退出选图模式时清除现有选区
}

// ── 清除选区 ────────────────────────────────────────────────
void KLineChart::clearSelection() {
    // 重置所有选图状态
    selectStartIdx_ = selectEndIdx_ = -1;
    selectStartIdxConfirmed_ = selectEndIdxConfirmed_ = -1;
    selecting_ = false;
    renderAll();  // 重绘以移除选框
}

// ── 当前选区查询 ────────────────────────────────────────────
KLineChart::Selection KLineChart::currentSelection() const {
    // 优先级: 已确认选区 > 正在拖拽选区 > 无选区
    if (selectStartIdxConfirmed_ >= 0)
        return {selectStartIdxConfirmed_, selectEndIdxConfirmed_};
    if (selecting_)
        return {qMin(selectStartIdx_, selectEndIdx_),
                qMax(selectStartIdx_, selectEndIdx_)};
    return {-1, -1};  // 无效值表示无选区
}

// ── 形态标记 ────────────────────────────────────────────────
void KLineChart::setPatternMarkers(const QVector<PatternMarker>& markers) {
    markers_ = markers;
    renderAll();  // 刷新以显示/更新标记
}

void KLineChart::showPatternMarkers(bool show) {
    showMarkers_ = show;
    renderAll();  // 切换可见性 → 重绘
}

} // namespace klc
