// ==== main_window_ui.cpp =======================================================
// MainWindow 实现之一 — 三栏式窗口 UI 构建 (setupUi)
//
// 自 main_window.cpp 抽出 setupUi(): 左栏合约树 + 中栏 K线图工具栏 + 右栏信息面板,
// QSplitter 水平排列, 并初始化后台 KlineLoaderThread 数据加载线程。
// 数据加载/周期切换/形态标注等槽逻辑仍在 main_window.cpp。

#include <kline_chart.h>
#include <period_synthesizer.h>
#include "main_window.h"
#include "contract_tree.h"
#include "info_panel.h"
#include "../core/contract_model.h"
#include "../core/kline_data_loader.h"
#include <candlestick_pattern.h>
#include <QMenuBar>
#include <QStatusBar>
#include <QSplitter>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QActionGroup>
#include <QAction>
#include <QMenu>
#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QEvent>
#include <QMouseEvent>
#include <QComboBox>
#include <QToolButton>
#include <QPushButton>
#include <QAbstractItemView>

// ═══════════════════════════════════════════════════════════════════════════
// ── UI 构建 ──────────────────────────────────────────────────────────────
// ═══════════════════════════════════════════════════════════════════════════
// setupUi 构建完整的三栏式布局，包含以下组件：
//   【左栏】合约树（ContractTree）+ 过滤条（全部/交易中）
//   【中栏】K线图表（KLineChart）+ 工具栏（周期/缩放/滚动/模式切换/面板显隐）
//   【右栏】信息面板（InfoPanel）
// 三栏通过 QSplitter 水平排列，默认宽度比例 250:700:330
// ═══════════════════════════════════════════════════════════════════════════

void MainWindow::setupUi(const QString& dataDir) {
    setWindowTitle("数据面板");
    setWindowIcon("📈");
    resize(1280, 720);

    // ── 状态栏 ──────────────────────────────────────────────────────────
    showStatusBar(true);
    statusBar()->showMessage("就绪");

    // ── 面板标题创建辅助函数 ───────────────────────────────────────────
    // 为每个面板创建统一的标题标签，支持点击复制名称和右键菜单
    auto makeTitle = [](const QString& display, const QString& fullName) -> QLabel* {
        auto* label = new QLabel(display);
        label->setFixedHeight(28);
        label->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        label->setContentsMargins(10, 0, 0, 0);
        label->setStyleSheet(R"(
            background: #181825;
            color: #a6adc8;
            font-size: 12px;
            font-weight: bold;
            border-bottom: 1px solid #313244;
        )");

        // 点击标题直接复制名称到剪贴板
        label->setCursor(Qt::PointingHandCursor);
        label->setToolTip("点击复制名称");

        // CopyFilter：将点击事件转换为剪贴板复制操作
        class CopyFilter : public QObject {
        public:
            QString copyName;
            explicit CopyFilter(const QString& name, QObject* parent = nullptr)
                : QObject(parent), copyName(name) {}
            bool eventFilter(QObject* obj, QEvent* event) override {
                if (event->type() == QEvent::MouseButtonPress) {
                    Q_UNUSED(obj);
                    QApplication::clipboard()->setText(copyName);
                }
                return false;  // 返回 false 允许事件继续传播
            }
        };
        label->installEventFilter(new CopyFilter(fullName, label));

        // 右键菜单：显示完整名称并提供复制操作
        label->setContextMenuPolicy(Qt::CustomContextMenu);
        QObject::connect(label, &QLabel::customContextMenuRequested,
            [label, fullName]() {
                QMenu menu;
                auto* t = menu.addAction(fullName);
                QObject::connect(t, &QAction::triggered, [fullName]() {
                    QApplication::clipboard()->setText(fullName);
                });
                menu.exec(QCursor::pos());
            });
        return label;
    };

    // ── 三列布局（每列带标题）──────────────────────────────────────────
    // QSplitter 允许用户拖拽调整三列宽度
    auto* splitter = new QSplitter(Qt::Horizontal, this);

    // ═══════════════════════════════════════════════════════════════════════
    // 【左栏】合约列表
    // ═══════════════════════════════════════════════════════════════════════
    model_ = new ContractModel(dataDir, this);
    tree_  = new ContractTree(model_, this);

    // ContractModel 重建合约树后，通知树视图全部折叠（保持整洁初始状态）
    connect(model_, &ContractModel::treeRebuilt, tree_, [this]() {
        tree_->collapseAll();
    });

    // ── 合约范围过滤条 ────────────────────────────────────────────────
    // 两个互斥按钮：全部 / 交易中，用于筛选显示所有合约或仅显示交易中合约
    auto* filterBar = new QWidget();
    filterBar->setFixedHeight(30);
    filterBar->setStyleSheet(
        "background: #181825; border-bottom: 1px solid #313244;");
    auto* filterLayout = new QHBoxLayout(filterBar);
    filterLayout->setContentsMargins(4, 2, 4, 2);
    filterLayout->setSpacing(4);

    // 筛选按钮工厂：创建可切换的按钮（checkable），包含统一的 Catppuccin 主题样式
    auto makeFilterBtn = [](const QString& text) -> QPushButton* {
        auto* btn = new QPushButton(text);
        btn->setCheckable(true);
        btn->setFixedHeight(24);
        btn->setStyleSheet(R"(
            QPushButton {
                background: #242438; color: #a6adc8;
                border: 1px solid #45475a; border-radius: 4px;
                font-size: 11px; padding: 2px 8px;
            }
            QPushButton:hover { background: #313244; color: #cdd6f4; }
            QPushButton:checked { background: #363660; color: #89b4fa; border-color: #89b4fa; }
        )");
        return btn;
    };

    auto* allBtn = makeFilterBtn("全部");
    allBtn->setChecked(true);  // 默认选中"全部"
    auto* tradingBtn = makeFilterBtn("交易中");

    filterLayout->addWidget(allBtn);
    filterLayout->addWidget(tradingBtn);
    filterLayout->addStretch();

    // 按钮互斥逻辑：点击一个取消另一个
    connect(allBtn, &QPushButton::clicked, [this, allBtn, tradingBtn]() {
        allBtn->setChecked(true);
        tradingBtn->setChecked(false);
        model_->setTradingOnly(false);  // 显示所有合约
    });
    connect(tradingBtn, &QPushButton::clicked, [this, allBtn, tradingBtn]() {
        allBtn->setChecked(false);
        tradingBtn->setChecked(true);
        model_->setTradingOnly(true);   // 仅显示交易中合约
    });

    // 左栏容器组装：标题 + 过滤条 + 树形视图
    leftPanel_ = new QWidget();
    auto* leftLayout = new QVBoxLayout(leftPanel_);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->setSpacing(0);
    leftLayout->addWidget(makeTitle("contract-list", "contract-viewer-contract-list"));
    leftLayout->addWidget(filterBar);
    leftLayout->addWidget(tree_, 1);  // stretch=1，占据剩余空间
    splitter->addWidget(leftPanel_);

    // ═══════════════════════════════════════════════════════════════════════
    // 【中栏】K线图 + 工具栏
    // ═══════════════════════════════════════════════════════════════════════
    chart_ = new klc::KLineChart(this);
    chart_->setPeriod(klc::Period::DAILY);  // 默认日线周期

    // 工具栏按钮工厂：创建统一风格的工具按钮
    // 固定 26x24 尺寸，Catppuccin Mocha 主题配色
    auto makeToolBtn = [](const QString& text, const QString& tip) -> QToolButton* {
        auto* btn = new QToolButton();
        btn->setText(text);
        btn->setToolTip(tip);
        btn->setFixedSize(26, 24);
        btn->setStyleSheet(R"(
            QToolButton {
                background: #242438; color: #a6adc8;
                border: 1px solid #45475a; border-radius: 4px;
                font-size: 12px; font-weight: bold;
            }
            QToolButton:hover { background: #313244; color: #cdd6f4; }
            QToolButton:pressed { background: #1e1e30; }
        )");
        return btn;
    };

    // ── K线工具栏 ──────────────────────────────────────────────────────
    auto* klineToolbar = new QWidget();
    klineToolbar->setFixedHeight(32);
    klineToolbar->setStyleSheet(
        "background: #181825; border-bottom: 1px solid #313244;");
    auto* tbLayout = new QHBoxLayout(klineToolbar);
    tbLayout->setContentsMargins(6, 2, 6, 2);
    tbLayout->setSpacing(4);

    // ── 周期下拉选择框 ────────────────────────────────────────────────
    // 使用 QComboBox 提供 8 种周期选项，默认选中 D（日线）
    periodCombo_ = new QComboBox();
    periodCombo_->setFixedWidth(70);
    periodCombo_->setStyleSheet(R"(
        QComboBox {
            background: #242438; color: #cdd6f4;
            border: 1px solid #45475a; border-radius: 4px;
            padding: 2px 6px; font-size: 12px;
        }
        QComboBox:hover { border-color: #585b70; }
        QComboBox::drop-down { border: none; width: 16px; }
        QComboBox QAbstractItemView {
            background: #1e1e2e; color: #cdd6f4;
            selection-background-color: #363660;
            border: 1px solid #45475a;
        }
    )");

    // 周期选项定义：标签文本 → 枚举值映射
    struct CpItem { QString label; klc::Period p; };
    const CpItem comboPeriods[] = {
        {"1m", klc::Period::MIN1},   {"3m", klc::Period::MIN3},
        {"5m", klc::Period::MIN5},   {"15m", klc::Period::MIN15},
        {"30m", klc::Period::MIN30}, {"1h", klc::Period::HOUR1},
        {"D",  klc::Period::DAILY},  {"W",  klc::Period::WEEKLY},
    };
    for (const auto& item : comboPeriods) {
        periodCombo_->addItem(item.label, static_cast<int>(item.p));
        // 标记 DAILY 的索引位置（倒数第二项）
        if (item.p == klc::Period::DAILY)
            periodCombo_->setCurrentIndex(periodCombo_->count() - 2);
    }
    tbLayout->addWidget(periodCombo_);

    tbLayout->addSpacing(8);

    // ── 缩放按钮 ──────────────────────────────────────────────────────
    // +: 放大（减少可见 K线数量）| −: 缩小（增加可见 K线数量）
    auto* zoomInBtn  = makeToolBtn("+", "放大 (减少K线数)");
    auto* zoomOutBtn = makeToolBtn("−", "缩小 (增加K线数)");
    tbLayout->addWidget(zoomInBtn);
    tbLayout->addWidget(zoomOutBtn);

    tbLayout->addSpacing(4);

    // ── 滚动按钮 ──────────────────────────────────────────────────────
    // ◀: 向左滚动 | ▶: 向右滚动 | ↺: 重置视图为默认 200 根 K线
    auto* scrollLeftBtn  = makeToolBtn("◀", "向左滚动");
    auto* scrollRightBtn = makeToolBtn("▶", "向右滚动");
    auto* resetBtn       = makeToolBtn("↺", "重置视图");
    tbLayout->addWidget(scrollLeftBtn);
    tbLayout->addWidget(scrollRightBtn);
    tbLayout->addWidget(resetBtn);

    tbLayout->addStretch();

    // ── 选图模式按钮 ──────────────────────────────────────────────────
    // 激活后可在图表上拖拽选择矩形区域，用于查看选定区间的价格统计
    selectModeBtn_ = makeToolBtn("📐", "选图模式");
    selectModeBtn_->setCheckable(true);
    // 选中态样式：红色高亮
    selectModeBtn_->setStyleSheet(selectModeBtn_->styleSheet() +
        "QToolButton:checked { background: #3a2020; color: #f06060; border-color: #f06060; }");
    tbLayout->addWidget(selectModeBtn_);

    // ── 形态识别按钮 ──────────────────────────────────────────────────
    // 激活后自动扫描当前 K线数据中的蜡烛图型态，标注在图表上
    patternRecogBtn_ = makeToolBtn("🔍", "形态识别");
    patternRecogBtn_->setCheckable(true);
    // 选中态样式：紫色高亮
    patternRecogBtn_->setStyleSheet(patternRecogBtn_->styleSheet() +
        "QToolButton:checked { background: #201a3a; color: #cba6f7; border-color: #cba6f7; }");
    tbLayout->addWidget(patternRecogBtn_);

    // ── 面板显隐按钮 ──────────────────────────────────────────────────
    // 📋: 切换左侧合约列表 | ℹ: 切换右侧信息面板
    toggleListBtn_ = makeToolBtn("📋", "显示/隐藏合约列表");
    toggleListBtn_->setCheckable(true);
    toggleListBtn_->setChecked(true);  // 默认显示
    // 选中态样式：蓝色高亮
    toggleListBtn_->setStyleSheet(toggleListBtn_->styleSheet() +
        "QToolButton:checked { background: #363660; color: #89b4fa; border-color: #89b4fa; }");
    tbLayout->addWidget(toggleListBtn_);

    toggleInfoBtn_ = makeToolBtn("ℹ", "显示/隐藏信息面板");
    toggleInfoBtn_->setCheckable(true);
    toggleInfoBtn_->setChecked(true);  // 默认显示
    toggleInfoBtn_->setStyleSheet(toggleInfoBtn_->styleSheet() +
        "QToolButton:checked { background: #363660; color: #89b4fa; border-color: #89b4fa; }");
    tbLayout->addWidget(toggleInfoBtn_);

    // 中栏容器组装：标题 + 工具栏 + K线图表
    auto* centerPanel = new QWidget();
    auto* centerLayout = new QVBoxLayout(centerPanel);
    centerLayout->setContentsMargins(0, 0, 0, 0);
    centerLayout->setSpacing(0);
    chartTitleLabel_ = makeTitle("kline", "contract-viewer-kline");
    centerLayout->addWidget(chartTitleLabel_);
    centerLayout->addWidget(klineToolbar);
    centerLayout->addWidget(chart_, 1);  // stretch=1，K线图占据中栏剩余空间
    splitter->addWidget(centerPanel);

    // ── 工具栏信号连接 ────────────────────────────────────────────────

    // 周期下拉框切换 → 调用 onPeriodChanged 加载新周期数据
    connect(periodCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
        [this](int idx) {
            auto p = static_cast<klc::Period>(
                periodCombo_->itemData(idx).toInt());
            if (p != currentPeriod_) onPeriodChanged(p);
        });

    // 放大按钮：减少可见 K线数量（从图表右侧裁剪），下限 20 根
    connect(zoomInBtn, &QToolButton::clicked, [this]() {
        if (currentDb_.isEmpty()) return;
        int newCount = qMax(20, chart_->visibleBars() - 30);
        chart_->setVisibleBars(newCount);
    });

    // 缩小按钮：增加可见 K线数量（向图表右侧扩展），上限为 totalBars
    connect(zoomOutBtn, &QToolButton::clicked, [this]() {
        if (currentDb_.isEmpty()) return;
        int newCount = qMin(chart_->totalBars(), chart_->visibleBars() + 30);
        chart_->setVisibleBars(newCount);
    });

    // 向左滚动：偏移 -10 根 K线
    connect(scrollLeftBtn, &QToolButton::clicked, [this]() {
        chart_->scrollBars(-10);
    });

    // 向右滚动：偏移 +10 根 K线
    connect(scrollRightBtn, &QToolButton::clicked, [this]() {
        chart_->scrollBars(10);
    });

    // 重置视图：恢复到默认 200 根可见 K线
    connect(resetBtn, &QToolButton::clicked, [this]() {
        chart_->setVisibleBars(200);
    });

    // 选图模式切换
    connect(selectModeBtn_, &QToolButton::toggled, [this](bool checked) {
        chart_->setSelectionMode(checked);
    });

    // 形态识别开关
    // 激活时立即对当前周期的 K线数据执行形态扫描
    // 关闭时清除图表上的形态标记和信息面板的形态列表
    connect(patternRecogBtn_, &QToolButton::toggled, [this](bool checked) {
        patternRecogActive_ = checked;
        if (checked) {
            // 如果当前周期数据已在缓存中，立即执行识别
            if (barCache_.contains(currentPeriod_))
                onDataReady(currentPeriod_, barCache_[currentPeriod_]);
        } else {
            // 关闭识别：清除标记和列表
            chart_->setPatternMarkers({});
            info_->showPatterns({});
        }
    });

    // 左侧合约列表显隐
    connect(toggleListBtn_, &QToolButton::toggled, [this](bool checked) {
        leftPanel_->setVisible(checked);
    });

    // 右侧信息面板显隐
    connect(toggleInfoBtn_, &QToolButton::toggled, [this](bool checked) {
        rightPanel_->setVisible(checked);
    });

    // ═══════════════════════════════════════════════════════════════════════
    // 【右栏】信息面板
    // ═══════════════════════════════════════════════════════════════════════
    info_ = new InfoPanel(this);
    rightPanel_ = new QWidget();
    auto* rightLayout = new QVBoxLayout(rightPanel_);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(0);
    rightLayout->addWidget(
        makeTitle("contract-info", "contract-viewer-contract-info"));
    rightLayout->addWidget(info_, 1);  // stretch=1，信息面板占据右栏剩余空间
    splitter->addWidget(rightPanel_);

    // 设置三栏初始比例：左250 / 中700 / 右330
    splitter->setSizes({250, 700, 330});

    // 将 splitter 添加到无边框窗口的内容布局中
    contentLayout()->addWidget(splitter);

    // ── 跨组件信号连接 ────────────────────────────────────────────────

    // 合约树选中 → 加载合约数据
    connect(tree_, &ContractTree::contractSelected,
            this, &MainWindow::onContractSelected);

    // K线图十字光标移动 → 信息面板显示对应位置的价格信息
    connect(chart_, &klc::KLineChart::crosshairMoved,
            info_, &InfoPanel::onCrosshair);

    // 信息面板形态类型筛选变化 → 重建图表上的形态标记（仅显示筛选后的形态）
    connect(info_, &InfoPanel::patternFilterChanged, this, [this]() {
        rebuildPatternMarkers();
    });

    // ── 后台数据加载线程 ──────────────────────────────────────────────
    // KlineLoaderThread 在独立线程中异步加载合约 K线数据，
    // 通过 KlineDataLoader::dataReady 信号传递结果到主线程
    loaderThread_ = new chengfeng::KlineLoaderThread();
    connect(loaderThread_->loader(), &chengfeng::KlineDataLoader::dataReady,
            this, &MainWindow::onDataReady);
}
