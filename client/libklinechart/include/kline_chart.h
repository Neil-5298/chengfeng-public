// =============================================================================
// libklinechart/include/kline_chart.h
// =============================================================================
// 模块: libklinechart — K 线图表控件 (头文件)
//
// 职责:
//   基于 QGraphicsView/QGraphicsScene 实现高性能原生 K 线图表控件。
//   支持交互操作 (缩放/平移/十字光标/框选/右键菜单)、周期切换、
//   成交量绘制、形态标记叠加渲染。
//
// 设计决策:
//   1. QGraphicsView 而非 QPainter::paintEvent — 场景图 (scene graph) 模型
//      支持 item 级别的独立管理和 Z-order，十字光标/选框/形态标记等
//      叠加层无需手动维护绘制顺序。
//   2. FullViewportUpdate 模式 — 每次交互 (鼠标移动/缩放/平移) 触发全量重绘。
//      在可见 K 线 < 300 根时性能充足 (每帧 < 2ms)，简化了脏区域追踪逻辑。
//      如未来扩展到近万根时需改为 SmartViewportUpdate + 脏矩形优化。
//   3. 无数据复制 — 所有绘制直接从 bars_ 读取引用，避免临时数据构造。
//   4. 像素级精确布局 — barPixelW_ 为浮点数，用 (chartW / visibleCount_) 计算，
//      确保 K 线完全填充绘制区域，无右侧截断或空白。
//
// 核心算法:
//   - 价格→Y坐标映射: priceToY(y) = PAD_TOP + (priceMax - price) / range * chartH
//     (屏幕坐标系 Y 轴向下，所以高价对应小 Y 值)
//   - 降采样策略: 无数据降采样 (bars_ 全量保留)，可视范围通过 startIdx_ +
//     visibleCount_ 窗口控制。缩放只修改 visibleCount_，平移只修改 startIdx_。
//   - 动态留白: 价格范围 ±5%，避免蜡烛紧贴图表边框。
//
// 使用方式:
//   #include "kline_chart.h"
//   auto* chart = new KLineChart(parent);
//   chart->loadData(bars);          // 加载数据
//   chart->setPeriod(Period::DAILY); // 设置周期
//   chart->setTheme(theme);          // 自定义皮肤
//   connect(chart, &KLineChart::crosshairMoved, ...);
//
#pragma once

#include <QGraphicsView>
#include <QGraphicsScene>
#include "klinechart_global.h"

namespace klc {

// ── KLineChart 类 ──────────────────────────────────────────
/// @brief K 线图表控件类
///
/// 继承 QGraphicsView 实现原生 K 线绘制。作为独立 .so 动态库导出，
/// data-panel 等上层项目通过链接 libklinechart.so 使用。
///
/// 功能维度:
///   - 数据: loadData/setPeriod
///   - 外观: setTheme/setConfig/setVisibleBars/setTitle/scrollBars
///   - 交互: 鼠标缩放(滚轮)/平移(左键拖拽)/十字光标/框选(选图模式)
///   - 叠加: 形态标记(箭头+文字)、选区半透明色块
///
/// 坐标系统说明 (QGraphicsView 场景坐标):
///   - 原点 (0,0) = 控件左上角 (widget 坐标)
///   - X 轴: 从左到右递增, 数据索引方向
///   - Y 轴: 从上到下递增, 价格下降方向 (高价在上 = 小Y)
///   - 绘制区域受 PAD_TOP/PAD_BOTTOM/PAD_LEFT/PAD_RIGHT 约束
///   - 成交量区域占据底部 VOL_HEIGHT 像素
///
class KLineChart : public QGraphicsView {
    Q_OBJECT
public:
    /// @brief 构造函数
    /// @param parent 父 widget (默认 nullptr)
    ///
    /// 初始化行为:
    ///   - 创建 QGraphicsScene 作为绘制画布
    ///   - 关闭抗锯齿 (K 线绘制需要像素精度)
    ///   - 隐藏滚动条
    ///   - 启用鼠标追踪 (tracking) 驱动十字光标实时更新
    ///   - 设置 FullViewportUpdate 确保每次 renderAll() 全量刷新
    ///
    explicit KLineChart(QWidget* parent = nullptr);

    // ── 数据接口 ──────────────────────────────────────────
    /// @brief 加载 K 线数据并重置视图
    /// @param bars 完整 K 线数据列表
    ///
    /// 加载逻辑:
    ///   1. 替换内部 bars_ 成员
    ///   2. startIdx_ 设为尾端 (默认显示最近数据), 即 bars_.size() - visibleBars
    ///   3. 重新计算价格/成交量范围
    ///   4. 触发全量重绘
    ///
    void loadData(const QVector<Bar>& bars);

    /// @brief 设置当前周期
    /// @param period 目标周期枚举值
    ///
    /// 注意: 本方法仅设置 period_ 标签，不触发数据合成。
    /// 周期合成由 PeriodSynthesizer 在上层完成，合成结果通过 loadData() 传入。
    /// 周期变化主要影响时间标签的格式化 (HH:mm  vs MM-dd)。
    ///
    void setPeriod(Period period);

    // ── 外观接口 ──────────────────────────────────────────
    /// @brief 设置图表主题 (颜色方案)
    /// @param theme ChartTheme 实例
    void setTheme(const ChartTheme& theme);

    /// @brief 设置图表布局配置
    /// @param config ChartConfig 实例 (控制 K 线宽度、可见根数等)
    void setConfig(const ChartConfig& config);

    /// @brief 设置可见 K 线根数 (缩放控制)
    /// @param count 目标可见根数
    void setVisibleBars(int count);

    /// @brief 设置图表标题 (显示于右键菜单)
    /// @param title 标题字符串
    void setTitle(const QString& title) { title_ = title; }

    /// @brief 按 K 线根数平移视图
    /// @param delta 平移增量 (>0 右移/看更早数据, <0 左移/看更晚数据)
    ///
    /// 边界处理: startIdx_ 被钳位在 [0, bars_.size() - visibleCount_] 范围。
    ///
    void scrollBars(int delta);

    /// @brief 获取当前可见 K 线根数
    /// @return 实际渲染的 K 线数量
    int  visibleBars() const { return visibleCount_; }

    // ── 形态标记接口 ──────────────────────────────────────
    /// @brief 设置形态标记列表
    /// @param markers PatternMarker 列表
    void setPatternMarkers(const QVector<PatternMarker>& markers);

    /// @brief 控制形态标记显示/隐藏
    /// @param show true=显示, false=隐藏
    void showPatternMarkers(bool show);

    /// @brief 查询形态标记可见状态
    /// @return 当前是否显示形态标记
    bool patternMarkersVisible() const { return showMarkers_; }

    // ── 状态查询 ──────────────────────────────────────────
    /// @brief 获取当前周期
    Period    currentPeriod() const { return period_; }

    /// @brief 获取总 K 线数量
    int       totalBars()     const { return bars_.size(); }

    /// @brief 获取当前十字光标状态
    Crosshair crosshair()     const { return crosshair_; }

signals:
    /// @brief 十字光标移动信号 (鼠标悬停时每移动一次像素发射一次)
    /// @param ch 当前十字光标完整状态
    void crosshairMoved(const Crosshair& ch);

    /// @brief 框选完成信号 (鼠标左键释放时发射)
    /// @param startIdx 选区起始 K 线索引
    /// @param endIdx   选区结束 K 线索引
    void selectionChanged(int startIdx, int endIdx);

public:
    // ── 框选 (选图模式) ──────────────────────────────────
    /// @brief 清除当前选区
    void clearSelection();

    /// @brief 启用/禁用选图模式
    /// @param on true=进入选图模式 (左键拖拽框选), false=默认平移模式
    void setSelectionMode(bool on);

    /// @brief 查询选图模式状态
    bool selectionMode() const { return selectionMode_; }

    /// @brief 选框区间数据结构
    struct Selection { int start = -1; int end = -1; };

    /// @brief 获取当前选区范围
    /// @return Selection 结构，start/end 为 -1 表示无选区
    Selection currentSelection() const;

protected:
    // ── 交互事件重载 ─────────────────────────────────────
    void wheelEvent(QWheelEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void contextMenuEvent(QContextMenuEvent* event) override;

    /// @brief 绘制背景色 (覆盖 QGraphicsView 默认背景)
    /// @param painter QPainter 实例
    /// @param rect 绘制区域
    void drawBackground(QPainter* painter, const QRectF& rect) override;

private:
    // ── 计算与渲染 ───────────────────────────────────────
    /// @brief 重新计算当前可见区间的价格范围和成交量范围
    ///
    /// 遍历 visibleCount_ 根 K 线，更新 priceMin_/priceMax_/volMax_。
    /// 应用动态留白: 相对范围时 ±5%，绝对范围过小时 ±2%。
    ///
    void recalcPriceRange();

    /// @brief 全量渲染入口 — 清空场景并重绘所有图层
    ///
    /// 绘制顺序 (同层 Z-order 递增):
    ///   1. drawGrid()        — 网格线 (Z=0)
    ///   2. drawCandles()     — 蜡烛图 (Z=0)
    ///   3. drawVolumeBars()  — 成交量柱 (Z=0)
    ///   4. drawSelection()   — 选区色块 (Z=5~15)
    ///   5. drawPatternMarkers() — 形态标记 (Z=12)
    ///   6. drawPriceLabels() — 价格轴标签 (Z=0, 位于左侧)
    ///   7. drawTimeLabels()  — 时间轴标签 (Z=10, 位于底部)
    ///   8. drawCrosshair()   — 十字光标 (条件渲染)
    ///
    void renderAll();

    // ── 图层绘制 ─────────────────────────────────────────
    void drawCandles();
    void drawVolumeBars();
    void drawSelection();
    void drawGrid();
    void drawCrosshair();
    void drawPatternMarkers();
    void drawPriceLabels();
    void drawTimeLabels();

    // ── 坐标转换 ─────────────────────────────────────────
    /// @brief 价格 → 场景 Y 坐标
    /// @param price 价格
    /// @return 场景 Y 坐标 (高价=小Y, 低价=大Y)
    ///
    /// 公式: Y = PAD_TOP + (priceMax - price) / range × chartH
    /// 其中 chartH = height() - PAD_TOP - PAD_BOTTOM - VOL_HEIGHT
    ///
    double priceToY(double price) const;

    /// @brief 场景 Y 坐标 → 价格 (反向映射)
    /// @param y 场景 Y 坐标
    /// @return 对应价格
    double yToPrice(double y) const;

    /// @brief 场景 X 坐标 → K 线索引 (全局 bars_ 下标)
    /// @param x 场景 X 坐标
    /// @return 对应 K 线索引, 越界时钳位到 [startIdx_, bars_.size()-1]
    int    barIndexAtX(double x) const;

    // ── 数据成员 ─────────────────────────────────────────
    QVector<Bar> bars_;         ///< 完整 K 线数据 (不降采样, 按需增删)
    Period       period_ = Period::DAILY;  ///< 当前周期
    ChartTheme   theme_;        ///< 当前主题
    ChartConfig  cfg_;          ///< 当前布局配置
    Crosshair    crosshair_;    ///< 十字光标状态

    // ── 可视范围状态 ─────────────────────────────────────
    double priceMin_  = 0;      ///< 当前可见区间最低价 (含留白)
    double priceMax_  = 0;      ///< 当前可见区间最高价 (含留白)
    double volMax_    = 0;      ///< 当前可见区间最大成交量
    int    startIdx_  = 0;      ///< 当前显示起始索引 (在 bars_ 中的下标)
    int    visibleCount_ = 0;   ///< 当前可见 K 线根数
    double barPixelW_  = 6.0;   ///< 每根 K 线实际占用的场景像素宽度 (浮点)

    // ── 交互状态 ─────────────────────────────────────────
    bool   selectionMode_ = false;    ///< 选图模式开关
    bool   selecting_  = false;        ///< 正在框选 (鼠标左键未释放)
    int    selectStartIdx_ = -1;       ///< 框选起点 (拖拽中实时更新)
    int    selectEndIdx_   = -1;       ///< 框选终点 (拖拽中实时更新)
    int    selectStartIdxConfirmed_ = -1;  ///< 已确认选区的起点 (鼠标释放后锁定)
    int    selectEndIdxConfirmed_   = -1;  ///< 已确认选区的终点 (鼠标释放后锁定)
    bool   leftDragging_ = false;     ///< 左键平移拖拽中 (非选图模式)
    int    panStartIdx_ = 0;          ///< 平移拖拽开始时的 startIdx_ (用于增量计算)
    QPointF panStartPos_;             ///< 平移拖拽开始时的鼠标位置

    // ── 附加数据 ─────────────────────────────────────────
    QString title_;                   ///< 图表标题 (右键菜单显示)
    QVector<PatternMarker> markers_;  ///< 形态标记列表
    bool   showMarkers_ = true;       ///< 是否显示形态标记

    // ── 布局常量 ─────────────────────────────────────────
    /// 布局常量说明 (单位: 像素, QGraphicsView 场景坐标):
    ///
    ///   ┌──────────── width() ────────────┐
    ///   │←PAD_LEFT→├── 绘图区 ──┤←PAD_RIGHT→│  ← PAD_TOP
    ///   │           │   (蜡烛图)  │           │
    ///   │   价格     │            │   价格     │
    ///   │   标签     │   网格线    │   标签     │  ← chartH
    ///   │           │  (4×4)     │           │
    ///   ├───────────┼────────────┼───────────┤
    ///   │           │  成交量柱   │           │  ← VOL_HEIGHT
    ///   │           │            │           │
    ///   │           │  时间标签   │           │  ← PAD_BOTTOM
    ///   └───────────┴────────────┴───────────┘
    ///
    static constexpr int PAD_TOP    = 30;  ///< 顶部内边距 (像素)
    static constexpr int PAD_BOTTOM = 25;  ///< 底部内边距 (用于时间标签)
    static constexpr int PAD_LEFT   = 70;  ///< 左侧内边距 (用于价格标签)
    static constexpr int PAD_RIGHT  = 15;  ///< 右侧内边距
    static constexpr int VOL_HEIGHT = 70;  ///< 成交量区域高度 (位于蜡烛图下方)
};

} // namespace klc
