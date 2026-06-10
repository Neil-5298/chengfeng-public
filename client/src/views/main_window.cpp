// ==== main_window.cpp ==== main_window.cpp ==== main_window.cpp ====
// client/src/views/main_window.cpp
// ============================================================================
// 实现文件：MainWindow 类 — 乘风系统数据面板窗口（合约三栏浏览器）
// ============================================================================
// 本文件实现三栏式合约浏览窗口的 UI 构建、数据加载、图表交互和形态识别逻辑。
// 与 main_window.h 配合使用，是乘风系统客户端最核心的数据分析界面。
// ============================================================================

#include <kline_chart.h>            // K线图表渲染组件
#include <period_synthesizer.h>     // 周期合成器（多周期数据推导）
#include "main_window.h"
#include "contract_tree.h"          // 合约树形视图（QTreeView 子类）
#include "info_panel.h"             // 信息面板（合约详情 + 形态识别）
#include "../core/contract_model.h" // 合约数据模型
#include <QMenuBar>
#include <QStatusBar>
#include <QSplitter>
#include <QVBoxLayout>
#include <QLabel>
#include <QActionGroup>
#include <QAction>
#include <QMenu>
#include <QClipboard>
#include <QApplication>
#include <QEvent>
#include <QMouseEvent>
#include <QComboBox>
#include <QToolButton>
#include <QPushButton>
#include <QHBoxLayout>
#include <QSet>
#include <algorithm>
#include "../core/kline_data_loader.h" // K线数据加载器（后台线程）
#include <candlestick_pattern.h>        // 蜡烛图型态识别算法

// ═══════════════════════════════════════════════════════════════════════════
// ── 构造 ─────────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 构造函数：注册窗口 ID 为 "contract-viewer"，构建三栏式 UI 布局
MainWindow::MainWindow(const QString& dataDir, QWidget* parent)
    : FramelessWindow("contract-viewer", parent)
{
    setupUi(dataDir);
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 外部接口 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 从外部指定选中某个合约（由 ContractInfoDialog 双击触发）
// 先确保窗口可见并获得焦点，再触发合约加载流程
void MainWindow::selectContract(const QString& dbPath, const QString& contractName) {
    show();
    raise();
    activateWindow();
    onContractSelected(dbPath, contractName);
}


// ═══════════════════════════════════════════════════════════════════════════
// ── 周期名称转换 ─────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 将 klc::Period 枚举值转换为人类可读的周期简称
// 映射关系：MIN1→"1m", MIN5→"5m", DAILY→"D", WEEKLY→"W" 等
QString MainWindow::periodName(klc::Period p) {
    switch (p) {
        case klc::Period::MIN1:  return "1m";
        case klc::Period::MIN3:  return "3m";
        case klc::Period::MIN5:  return "5m";
        case klc::Period::MIN15: return "15m";
        case klc::Period::MIN30: return "30m";
        case klc::Period::HOUR1: return "1h";
        case klc::Period::DAILY: return "D";
        case klc::Period::WEEKLY:return "W";
        default:                 return "?";
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 周期切换 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// K线周期切换响应
// 切换流程：
//   1. 同步 QComboBox 选中项（使用 blockSignals 避免递归触发）
//   2. 优先从 barCache_ 缓存读取数据（秒级响应）
//   3. 缓存未命中 → 设置加载中状态 → 通过 loaderThread_ 异步加载
void MainWindow::onPeriodChanged(klc::Period period) {
    if (currentDb_.isEmpty()) return;  // 未选中合约，忽略
    currentPeriod_ = period;

    // 同步下拉框选中项（blockSignals 防止触发 currentIndexChanged 递归）
    periodCombo_->blockSignals(true);
    for (int i = 0; i < periodCombo_->count(); i++) {
        if (static_cast<klc::Period>(
                periodCombo_->itemData(i).toInt()) == period) {
            periodCombo_->setCurrentIndex(i);
            break;
        }
    }
    periodCombo_->blockSignals(false);

    // 优先从缓存读取（已加载过的周期数据）
    if (barCache_.contains(period)) {
        chart_->loadData(barCache_[period]);
        chart_->setPeriod(period);
        chartTitleLabel_->setText("kline");
        chart_->setTitle("contract-viewer-kline");
        statusBar()->showMessage(
            QString("已加载 %1 根K线").arg(barCache_[period].size()));
    } else {
        // 缓存未命中 → 显示加载状态 → 后台异步加载
        periodLoading_ = true;
        chart_->loadData({});  // 先清空旧数据，避免显示过期图表
        chart_->setPeriod(period);
        chartTitleLabel_->setText("kline (加载中...)");
        statusBar()->showMessage("正在加载数据...");
        // 向后台线程请求加载指定周期的数据
        loaderThread_->loader()->loadPeriod(period);
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 合约选择 ─────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 合约树节点选中响应
// 切换流程：
//   1. 更新窗口标题为 "乘风系统 — {合约名称}"
//   2. 清空旧合约的数据缓存（barCache_）
//   3. 重置加载状态标志
//   4. 向后台线程请求加载该合约的全部周期数据（loadContract）
//   5. 同步加载日线数据（最快，通常只需数百行）
//   6. 通知信息面板加载合约基本信息
void MainWindow::onContractSelected(const QString& dbPath, const QString& name) {
    currentDb_ = dbPath;
    currentContractName_ = name;
    setWindowTitle(QString("乘风系统 — %1").arg(name));

    // 清空旧合约的全部周期缓存
    barCache_.clear();
    periodLoading_ = false;

    // 启动后台加载（将所有周期的数据预加载到缓存）
    // loadContract 会在后台加载 DAILY → MIN1 → MIN5 → ... 等全部周期数据
    loaderThread_->loader()->loadContract(dbPath);

    // 先同步加载日线（最快的周期，几百行数据即可显示）
    // 其他周期在后台异步加载完成后通过 onDataReady 回调逐周期填充
    onPeriodChanged(klc::Period::DAILY);

    // 信息面板加载合约基本信息（合约规格、交易参数等）
    info_->loadData(dbPath);
    info_->showPatterns({});  // 清空上一个合约的形态识别结果
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 后台数据就绪 ─────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 后台 K线数据加载完成回调（由 KlineDataLoader 在加载完毕后通过信号触发）
// 数据流处理：
//   1. 存入 barCache_ 缓存（供后续周期切换时复用）
//   2. 若是当前选中周期 → 立即更新图表显示
//   3. 若形态识别已激活 → 执行 candlestick_pattern::scan() 并在图表标注
// 注意：该回调在 Qt 事件循环中执行（信号槽跨线程排队），线程安全
void MainWindow::onDataReady(klc::Period period, QVector<klc::Bar> bars) {
    // 存入缓存（覆盖旧数据或新增周期）
    barCache_[period] = bars;

    // 仅当前选中周期需要更新图表
    if (period == currentPeriod_) {
        chart_->loadData(bars);

        // 如果之前处于加载中状态，恢复正常标题
        if (periodLoading_) {
            periodLoading_ = false;
            chartTitleLabel_->setText("kline");
            chart_->setTitle("contract-viewer-kline");
        }

        // ── 形态识别 ─────────────────────────────────────────────────
        // 仅在形态识别已激活且数据足够（至少 2 根 K线）时执行
        if (patternRecogActive_ && bars.size() >= 2) {
            // 将 klc::Bar 转换为 csp::Bar 格式供形态识别算法使用
            QVector<csp::Bar> cspBars;
            cspBars.reserve(bars.size());
            for (const auto& b : bars) {
                cspBars.append({
                    b.datetime, b.open, b.high, b.low, b.close, b.volume
                });
            }

            // 执行形态扫描（这是 CPU 密集操作，约扫描 20+ 种蜡烛图型态）
            rawPatternResults_ = csp::CandlestickPatterns::scan(cspBars);

            // 更新信息面板的形态列表（支持按类型筛选和置信度排序）
            info_->showPatterns(rawPatternResults_);

            // 在图表上添加形态标记（箭头/图标标注）
            rebuildPatternMarkers();

            statusBar()->showMessage(
                QString("已加载 %1 根K线").arg(bars.size()));
        } else {
            statusBar()->showMessage(
                QString("已加载 %1 根K线").arg(bars.size()));
        }
    }
}

// ═══════════════════════════════════════════════════════════════════════════
// ── 形态标注重建 ────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════

// 根据信息面板的形态类型筛选条件重建图表的形态标注
// 流程：
//   1. 从 info_ 获取当前启用的形态类型列表
//   2. 筛选 rawPatternResults_ 中符合类型且置信度 ≥ 0.70 的结果
//   3. 按置信度降序排序（高置信度优先显示）
//   4. 去重：同一根 K线位置只保留置信度最高的形态
//   5. 根据形态方向着色（涨=红色/跌=绿色/中性=黄色）
//   6. 生成简化中文标签（如 "锤""吞↑""三↓"等）
void MainWindow::rebuildPatternMarkers() {
    // 获取信息面板中已启用的形态类型（用户可通过 UI 筛选）
    auto enabledTypes = info_->enabledPatternTypes();
    QSet<int> enabledSet(enabledTypes.begin(), enabledTypes.end());

    QVector<klc::PatternMarker> markers;

    // 形态识别未激活或无结果时，清空标注
    if (!patternRecogActive_ || rawPatternResults_.isEmpty()) {
        chart_->setPatternMarkers(markers);
        return;
    }

    // 按置信度降序排序（高置信度的形态优先）
    auto filtered = rawPatternResults_;
    std::sort(filtered.begin(), filtered.end(),
        [](const csp::PatternResult& a, const csp::PatternResult& b) {
            return a.confidence > b.confidence;
        });

    // 筛选 + 去重
    QSet<int> seenPositions;  // 已标注的 K线位置（去重）
    for (const auto& r : filtered) {
        // 跳过低置信度结果
        if (r.confidence < 0.70) continue;
        // 跳过未启用的形态类型
        if (!enabledSet.contains(static_cast<int>(r.type))) continue;
        // 跳过已有更高置信度形态的位置
        if (seenPositions.contains(r.endBar)) continue;
        seenPositions.insert(r.endBar);

        // 形态方向着色：看涨=红色(f06060)、看跌=绿色(60d060)、中性=黄色(f0c060)
        QColor c = (r.direction > 0)  ? QColor("#f06060") :
                   (r.direction < 0) ? QColor("#60d060") :
                                        QColor("#f0c060");

        // 简化中文标签（2-3 字，适合在 K线图顶部展示）
        QString shortLabel;
        switch (r.type) {
            case csp::PatternType::HAMMER:           shortLabel = "锤"; break;
            case csp::PatternType::HANGING_MAN:      shortLabel = "吊"; break;
            case csp::PatternType::SHOOTING_STAR:    shortLabel = "流"; break;
            case csp::PatternType::INVERTED_HAMMER:  shortLabel = "倒"; break;
            case csp::PatternType::DOJI:
            case csp::PatternType::LONG_LEGGED_DOJI:
            case csp::PatternType::GRAVESTONE_DOJI:
            case csp::PatternType::DRAGONFLY_DOJI:
                shortLabel = "十"; break;
            case csp::PatternType::BULLISH_ENGULFING:  shortLabel = "吞↑"; break;
            case csp::PatternType::BEARISH_ENGULFING:  shortLabel = "吞↓"; break;
            case csp::PatternType::PIERCING_LINE:      shortLabel = "刺"; break;
            case csp::PatternType::DARK_CLOUD_COVER:   shortLabel = "云"; break;
            case csp::PatternType::BULLISH_HARAMI:     shortLabel = "孕↑"; break;
            case csp::PatternType::BEARISH_HARAMI:     shortLabel = "孕↓"; break;
            case csp::PatternType::MORNING_STAR:
            case csp::PatternType::MORNING_DOJI_STAR:
                shortLabel = "启"; break;
            case csp::PatternType::EVENING_STAR:
            case csp::PatternType::EVENING_DOJI_STAR:
                shortLabel = "昏"; break;
            case csp::PatternType::THREE_WHITE_SOLDIERS: shortLabel = "三↑"; break;
            case csp::PatternType::THREE_BLACK_CROWS:    shortLabel = "三↓"; break;
            default: shortLabel = r.label.left(2); break;  // 其他类型取前 2 字符
        }

        // 添加到标注列表
        markers.append(klc::PatternMarker{
            r.endBar,         // K线位置索引
            shortLabel,       // 显示标签
            c,                // 标注颜色
            r.direction       // 方向（+1看涨, -1看跌, 0中性）
        });
    }

    // 应用到图表
    chart_->setPatternMarkers(markers);

    // 显示统计
    int cnt = markers.size();
    if (cnt > 0)
        statusBar()->showMessage(QString("形态标记: %1 个").arg(cnt));
}
