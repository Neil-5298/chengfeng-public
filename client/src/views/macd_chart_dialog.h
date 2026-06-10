// ═══════════════════════════════════════════════════════════════
// client/src/views/macd_chart_dialog.h
// ═══════════════════════════════════════════════════════════════
// MACD 曲线图多周期窗口
//
// Qt 组件体系位置:
//   应用层 (Views) → MacdChartDialog : FramelessWindow → 独立弹窗
//                  → MacdChartView : QGraphicsView → 嵌入 QMdiSubWindow
//
// 核心设计:
//   - QMdiArea 多周期子窗口: 在 MDI 容器中为每个周期创建独立子窗口,
//     支持平铺/级联/最小化/自由调整大小, 默认平铺显示全部周期
//   - QGraphicsView 自绘: 不使用 QChart, 直接在 QGraphicsScene 上
//     用 QPainterPath 绘制 DIF/DEA 线, 用 QGraphicsRectItem 绘制 MACD 柱
//   - 降采样: 柱子在密集显示时按 barStep 跳步绘制, 线正常画 (保证流畅)
//   - 交互: 拖拽平移、滚轮缩放 (以鼠标位置为中心)、十字线跟踪、
//     悬浮信息框 (显示日期/DIF/DEA/MACD 值)
//   - 颜色方案: DIF=白色, DEA=粉色, MACD柱=红涨绿跌, 零轴=灰色
// ═══════════════════════════════════════════════════════════════

#pragma once
#include "frameless_window.h"
#include "../core/macd_storage.h"
#include <QGraphicsView>
#include <QMdiArea>
#include <QMap>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QGraphicsLineItem>
#include <QGraphicsRectItem>
#include <QGraphicsTextItem>

/// @brief MACD 多周期图表窗口
///
/// 继承自 FramelessWindow (无边框窗口), 内部使用 QMdiArea 容器
/// 为每个有数据的周期创建 MacdChartView 子窗口。
///
/// 信号/槽: 无对外信号, 内部自闭环
///
/// MDI 布局结构:
///   ┌─────────────────────────────────────┐
///   │  QMdiArea (暗色背景 #1e1e2e)        │
///   │  ┌──────────┐ ┌──────────┐         │
///   │  │ 周线 MACD │ │ 日线 MACD │         │
///   │  └──────────┘ └──────────┘         │
///   │  ┌──────────┐ ┌──────────┐         │
///   │  │60min MACD │ │15min MACD │  ...   │
///   │  └──────────┘ └──────────┘         │
///   └─────────────────────────────────────┘
class MacdChartDialog : public FramelessWindow {
    Q_OBJECT
public:
    /// @param tsCode        合约代码
    /// @param allPeriodData 所有周期 MACD 数据 (key=周期名, value=MACD 序列)
    /// @param fast/slow/sig EMA 参数 (用于标题)
    explicit MacdChartDialog(const QString& tsCode,
                              const QMap<QString, QVector<MacdRow>>& allPeriodData,
                              int fast, int slow, int sig,
                              QWidget* parent = nullptr);

private:
    void setupUi();
    /// @brief 为指定周期创建 QMdiSubWindow + MacdChartView
    void createSubWindow(const QString& period, const QVector<MacdRow>& data);

    QString tsCode_;                           ///< 合约代码
    QMap<QString, QVector<MacdRow>> allData_;  ///< 所有周期 MACD 数据
    int fast_, slow_, sig_;                    ///< EMA 参数
    QMdiArea* mdiArea_ = nullptr;              ///< MDI 容器
};

// ── 单周期 MACD 曲线绘制组件 ───────────────────

/// @brief 单个周期的 MACD 曲线图 (QGraphicsView 自绘)
///
/// 继承自 QGraphicsView, 直接在 QGraphicsScene 上绘制 MACD 三线。
/// 不依赖 QChart, 纯 QPainter 绑制, 性能可控。
///
/// 交互能力:
///   - 鼠标拖拽: 水平平移, 浏览历史区域
///   - 滚轮缩放: 以鼠标位置为中心放大/缩小可见范围
///   - 十字线: 鼠标移动时水平和垂直虚线跟随
///   - 悬浮信息框: 显示当前十字线位置的数据详情
///
/// 绘制元素 (drawChart):
///   1. 背景网格 (4段水平线)
///   2. 零轴 (灰色实线)
///   3. DIF 线 (白色路径) + DEA 线 (粉色路径)
///   4. MACD 柱 (降采样矩形条, 红涨绿跌)
///   5. 标题 + Y 轴标签 (DIF/DEA/MACD 最新值)
///   6. 坐标轴 + X 轴时间标签
///   7. 十字线 (虚线段, 置顶 zValue=100)
///   8. 悬浮信息框 (半透明背景 + 文本, zValue=101/102)
class MacdChartView : public QGraphicsView {
    Q_OBJECT
public:
    /// @param period 周期名 (如 "日线")
    /// @param data   MACD 数据序列 (正序: 最早→最新)
    explicit MacdChartView(const QString& period, const QVector<MacdRow>& data, QWidget* parent = nullptr);
    void setData(const QVector<MacdRow>& data);

protected:
    /// @brief 窗口大小变化时重新绘制
    void resizeEvent(QResizeEvent* event) override;

    // 鼠标交互
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void enterEvent(QEnterEvent* event) override;
    void leaveEvent(QEvent* event) override;

private:
    /// @brief 核心绘制: 清除 scene 后重新计算并绘制所有元素
    void drawChart();

    /// @brief 创建十字线对象 (虚线, 置顶)
    void createCrosshair();

    /// @brief 根据鼠标位置更新悬浮信息框内容
    /// @param scenePos scene 坐标
    void updateCursorInfo(const QPointF& scenePos);

    QString period_;                  ///< 周期名
    QVector<MacdRow> data_;           ///< MACD 数据 (正序)
    QGraphicsScene* scene_ = nullptr; ///< 绘图场景

    // ── 交互状态 ──
    int maxVisibleBars_ = 500;   ///< MACD 柱最多显示数量 (防重叠, 线不受限)
    double xOffset_ = 0;         ///< 水平偏移 (0~1, 0=最右/最新, 1=最左/最早)
    double visibleRange_ = 1.0;  ///< 可见数据比例 (0.01~1.0, 1.0=全部)
    bool dragging_ = false;      ///< 是否正在拖拽
    QPoint lastMousePos_;        ///< 上次鼠标位置 (拖拽增量计算)

    // ── 十字线 ──
    QGraphicsLineItem* crossH_ = nullptr;  ///< 水平虚线
    QGraphicsLineItem* crossV_ = nullptr;  ///< 垂直虚线

    // ── 悬浮信息框 ──
    QGraphicsRectItem* cursorInfoBg_   = nullptr;  ///< 半透明背景框
    QGraphicsTextItem* cursorInfoText_ = nullptr;  ///< 信息文本
};
