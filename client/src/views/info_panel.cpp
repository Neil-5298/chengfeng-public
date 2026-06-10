// ==== info_panel.cpp =============================================================
// 模块: 视图层 — 信息面板 (实现)
//
// 三个页签的核心逻辑:
//
// Tab 1 — 合约信息:
//   loadData() → DataReader → contract_info 表元数据 + daily/min1 行数统计
//   HTML 表格渲染: 基本信息 / 数据统计 / 完整性检查
//
// Tab 2 — K线详情:
//   onCrosshair() → 解析 klc::Crosshair 结构体
//   渲染 HTML: OHLCV 表 (五要素) + 影线分析 (上影/下影/实体长度)
//   颜色编码: 涨=绿, 跌=红, 最高=绿, 最低=红
//
// Tab 3 — K线形态:
//   showPatterns() → 接收 KLineChart 扫描后的形态结果
//   applyPatternFilter() → 分类筛选 × 方向筛选 × 勾选状态三重过滤
//   聚合统计: 同类型多次出现仅显示一行 + 次数 + 最大置信度
//   勾选状态跨筛选持久: checkedPatternTypes_ QSet<int> 不随筛选清除
//
// 信号流:
//   QListWidget::itemChanged → 更新 checkedPatternTypes_ → emit patternFilterChanged()
//   selectAllBtn_::clicked → 全选/全不选 → 批量更新勾选 → emit patternFilterChanged()
//   QComboBox::currentIndexChanged → applyPatternFilter() → 仅重建列表 (不发出信号)

#include "info_panel.h"
#include "../core/data_reader.h"
#include <QVBoxLayout>
#include <QScrollArea>
#include <QMenu>
#include <QContextMenuEvent>
#include <QApplication>
#include <QClipboard>
#include <QFrame>
#include <QHBoxLayout>
#include <algorithm>

// ── 构造: 初始化三页签 UI ─────────────────────

InfoPanel::InfoPanel(QWidget* parent) : QWidget(parent) {
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    // ── QTabWidget 容器 ──
    tabs_ = new QTabWidget(this);
    tabs_->setStyleSheet(R"(
        QTabWidget::pane { border: none; background: #1e1e2e; }
        QTabBar::tab {
            padding: 6px 12px; font-size: 12px;
            background: #242438; color: #6c7086;
            border: 1px solid #45475a; border-bottom: none;
        }
        QTabBar::tab:selected {
            background: #1e1e2e; color: #89b4fa;
            border-bottom: 2px solid #89b4fa;  /* 选中页签蓝色底线 */
        }
    )");

    // ═══════════════════════════════════════════════
    // Tab 1: 合约信息 — HTML 表格 (基本信息 + 数据统计 + 完整性)
    // ═══════════════════════════════════════════════

    infoText_ = new QLabel("请选择合约");
    infoText_->setWordWrap(true);
    infoText_->setStyleSheet("padding: 8px; font-size: 13px; color: #cdd6f4; background: #1e1e2e;");
    infoText_->setAlignment(Qt::AlignTop);  // 顶部对齐 (长文本从顶部开始)
    auto* scroll1 = new QScrollArea;
    scroll1->setWidget(infoText_);
    scroll1->setWidgetResizable(true);
    scroll1->setStyleSheet("QScrollArea { border: none; }");
    tabs_->addTab(scroll1, "合约信息");

    // ═══════════════════════════════════════════════
    // Tab 2: K线详情 — 十字光标悬停时显示 OHLCV 和影线分析
    // ═══════════════════════════════════════════════

    candleDetail_ = new QLabel("鼠标移到K线上查看详情");
    candleDetail_->setWordWrap(true);
    candleDetail_->setStyleSheet("padding: 8px; font-size: 13px; color: #cdd6f4; background: #1e1e2e;");
    candleDetail_->setAlignment(Qt::AlignTop);
    auto* scroll2 = new QScrollArea;
    scroll2->setWidget(candleDetail_);
    scroll2->setWidgetResizable(true);
    scroll2->setStyleSheet("QScrollArea { border: none; }");
    tabs_->addTab(scroll2, "K线详情");

    // ═══════════════════════════════════════════════
    // Tab 3: K线形态 — 可勾选形态列表 + 分类/方向筛选
    // ═══════════════════════════════════════════════

    auto* patternContainer = new QWidget();
    patternContainer->setStyleSheet("background: #1e1e2e;");
    auto* patternLayout = new QVBoxLayout(patternContainer);
    patternLayout->setContentsMargins(4, 4, 4, 4);
    patternLayout->setSpacing(4);

    // ── 顶部工具栏: 标题 | 分类筛选 | 方向筛选 | 全选按钮 ──
    auto* patternHeader = new QHBoxLayout();
    auto* headerLabel = new QLabel("📊 K线形态");
    headerLabel->setStyleSheet("color:#89b4fa;font-size:13px;font-weight:bold;");
    patternHeader->addWidget(headerLabel);

    // 分类筛选下拉框
    patternCatFilter_ = new QComboBox();
    patternCatFilter_->addItems({"全部", "单线", "双线", "三线"});
    patternCatFilter_->setFixedWidth(56);
    patternCatFilter_->setStyleSheet(R"(
        QComboBox { background:#242438; color:#a6adc8; border:1px solid #45475a;
                    border-radius:3px; padding:1px 4px; font-size:10px; }
        QComboBox:hover { border-color:#585b70; }
        QComboBox QAbstractItemView { background:#1e1e2e; color:#cdd6f4;
                    selection-background-color:#363660; font-size:11px; }
    )");
    patternHeader->addWidget(patternCatFilter_);

    // 方向筛选下拉框
    patternDirFilter_ = new QComboBox();
    patternDirFilter_->addItems({"全部", "📈看涨", "📉看跌", "➖中性"});
    patternDirFilter_->setFixedWidth(70);
    patternDirFilter_->setStyleSheet(patternCatFilter_->styleSheet());
    patternHeader->addWidget(patternDirFilter_);

    patternHeader->addStretch();

    // 全选/全不选切换按钮
    selectAllBtn_ = new QPushButton("全选");
    selectAllBtn_->setFixedSize(50, 22);
    selectAllBtn_->setStyleSheet(R"(
        QPushButton { background:#242438; color:#a6adc8; border:1px solid #45475a;
                      border-radius:3px; font-size:11px; }
        QPushButton:hover { background:#313244; color:#cdd6f4; }
    )");
    patternHeader->addWidget(selectAllBtn_);
    patternLayout->addLayout(patternHeader);

    // 分隔线
    auto* separator = new QFrame();
    separator->setFrameShape(QFrame::HLine);
    separator->setStyleSheet("color: #313244;");
    patternLayout->addWidget(separator);

    // ── 形态列表 (可勾选) ──
    patternList_ = new QListWidget();
    patternList_->setStyleSheet(R"(
        QListWidget { background:#1e1e2e; border:none; color:#cdd6f4; font-size:12px; }
        QListWidget::item { padding: 3px 4px; border-bottom: 1px solid #313244; }
        QListWidget::item:hover { background: #2a2a3e; }
    )");
    patternList_->setSpacing(1);
    patternLayout->addWidget(patternList_, 1);  // 填充剩余空间

    auto* scroll3 = new QScrollArea;
    scroll3->setWidget(patternContainer);
    scroll3->setWidgetResizable(true);
    scroll3->setStyleSheet("QScrollArea { border: none; }");
    tabs_->addTab(scroll3, "K线形态");

    layout->addWidget(tabs_);
    setMinimumWidth(280);

    // ═══════════════════════════════════════════════
    // 信号连接 — 形态筛选 (Tab 3)
    // ═══════════════════════════════════════════════

    // 单个形态勾选/取消 → 更新 checkedPatternTypes_ + 发出 filterChanged
    // 注意: blockSignals 模式下此项不触发 (applyPatternFilter 使用 blockSignals 防止循环)
    connect(patternList_, &QListWidget::itemChanged, this, [this](QListWidgetItem* item) {
        if (!item || !(item->flags() & Qt::ItemIsUserCheckable)) return;
        int type = item->data(Qt::UserRole).toInt();
        if (item->checkState() == Qt::Checked)
            checkedPatternTypes_.insert(type);
        else
            checkedPatternTypes_.remove(type);
        updateSelectAllLabel();
        emit patternFilterChanged();  // 通知主窗口重绘 K 线形态标记
    });

    // 全选/全不选按钮
    connect(selectAllBtn_, &QPushButton::clicked, this, [this]() {
        // 按钮文字 "全选" → 执行全选 → 改为 "全不选"; 反之亦然
        bool allChecked = (selectAllBtn_->text() == QString::fromUtf8("全选"));
        for (int i = 0; i < patternList_->count(); i++) {
            auto* item = patternList_->item(i);
            if (!item || !(item->flags() & Qt::ItemIsUserCheckable)) continue;
            int type = item->data(Qt::UserRole).toInt();
            if (allChecked) checkedPatternTypes_.insert(type);
            else            checkedPatternTypes_.remove(type);
            item->setCheckState(allChecked ? Qt::Checked : Qt::Unchecked);
        }
        // itemChanged 信号已在上面的循环中逐条触发 → patternFilterChanged 也已发出
    });

    // 分类筛选变化 → 重建列表 (不改变勾选状态)
    connect(patternCatFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &InfoPanel::applyPatternFilter);
    // 方向筛选变化 → 重建列表 (不改变勾选状态)
    connect(patternDirFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &InfoPanel::applyPatternFilter);
}

// ═══════════════════════════════════════════════════════════════
// Tab 1: 合约信息 — loadData
// ═══════════════════════════════════════════════════════════════

void InfoPanel::loadData(const QString& dbPath) {
    DataReader reader(dbPath);
    if (!reader.isOpen()) { infoText_->setText("无法打开"); return; }

    // 读取合约元数据
    auto info = reader.readContractInfo();
    // 统计日线和分钟线数据行数
    int dailyCount = reader.rowCount("daily");
    int min1Count  = reader.rowCount("min1");

    // ── 构建 HTML 表格 ──
    QString text = QString("<h3>%1</h3>").arg(info.name) + "<table>";
    auto row = [&](const QString& k, const QString& v) {
        text += QString("<tr><td><b>%1</b></td><td>%2</td></tr>").arg(k, v);
    };

    // 第一部分: 基本信息
    row("代码", info.symbol);
    row("交易所", info.exchange);
    row("上市日", info.listDate);
    row("退市日", info.delistDate);
    row("乘数", QString::number(info.multiplier) + " 吨/手");
    row("最小变动", QString::number(info.priceTick) + " 元");

    // 第二部分: 数据统计
    text += "</table><hr><h4>数据统计</h4><table>";
    row("日线", QString::number(dailyCount) + " 根");
    row("日线范围", info.dailyStart + " ~ " + info.dailyEnd);
    row("分钟线", QString::number(min1Count) + " 根");
    row("分钟线范围", info.min1Start + " ~ " + info.min1End);

    // 第三部分: 完整性检查
    // >20000 根分钟线 ≈ 约3个月的1分钟K线, 数据基本完整
    text += "</table><hr><h4>完整性</h4>";
    if (min1Count > 20000)
        text += "<span style='color:#4c4'>✅ 分钟线完整</span>";
    else if (min1Count > 0)
        text += "<span style='color:#c94'>⚠️ 分钟线不完整</span>";
    else
        text += "<span style='color:#c44'>❌ 无分钟线</span>";

    infoText_->setText(text);
}

// ═══════════════════════════════════════════════════════════════
// Tab 2: K线详情 — onCrosshair
// ═══════════════════════════════════════════════════════════════

void InfoPanel::onCrosshair(const klc::Crosshair& ch) {
    // 十字光标不可见 → 显示占位文字
    if (!ch.visible) {
        candleDetail_->setText("鼠标移到K线上查看详情");
        return;
    }

    const auto& b = ch.bar;
    // 计算涨跌幅 (相对开盘价)
    double change = b.open > 0 ? (b.close - b.open) / b.open * 100 : 0;
    QString dir = change >= 0 ? "📈" : "📉";
    QColor c = change >= 0 ? QColor("#4c4") : QColor("#c44");
    QString colorHex = change >= 0 ? "#40c040" : "#c04040";

    // ── 构建 OHLCV HTML 表格 ──
    // 开盘=灰色中性, 最高=绿色, 最低=红色, 收盘=涨跌色
    QString text = QString("<h3>%1 K线详情</h3>").arg(ch.timeLabel) + "<table>";
    auto row = [&](const QString& k, const QString& v) {
        text += QString("<tr><td><b>%1</b></td><td>%2</td></tr>").arg(k, v);
    };
    auto rowColor = [&](const QString& k, const QString& v, const QString& color) {
        text += QString("<tr><td><b>%1</b></td><td style='color:%2'>%3</td></tr>")
                    .arg(k, color, v);
    };

    row("时间", ch.timeLabel);
    text += "</table><hr><h4>OHLCV</h4><table>";
    rowColor("开盘", QString::number(b.open, 'f', 2),  "#c0c0d0");   // 中性灰
    rowColor("最高", QString::number(b.high, 'f', 2),   "#40c040");   // 绿色
    rowColor("最低", QString::number(b.low, 'f', 2),    "#c04040");   // 红色
    rowColor("收盘", QString::number(b.close, 'f', 2),  colorHex);    // 涨绿跌红
    row("成交量", QString::number(b.volume, 'f', 0));
    row("持仓量", QString::number(b.openOi, 'f', 0));

    text += "</table><hr><table>";
    row("涨跌", QString("%1 %2%").arg(dir).arg(QString::number(change, 'f', 2)));

    // 振幅 = (最高 - 最低) / 开盘价 × 100%
    row("振幅", QString::number((b.high - b.low) / qMax(b.open, 0.01) * 100, 'f', 2) + "%");

    // ── 影线分析 ──
    // 仅当实体明显时 (bodyH > 0.01) 才显示影线分析
    // bodyH = |close - open|, upperWick = high - max(open,close), lowerWick = min(open,close) - low
    double bodyH = qAbs(b.close - b.open);
    double upperWick = b.high - qMax(b.open, b.close);
    double lowerWick = qMin(b.open, b.close) - b.low;
    if (bodyH > 0.01) {
        text += "</table><hr><h4>影线</h4><table>";
        row("上影线", QString::number(upperWick, 'f', 2));
        row("下影线", QString::number(lowerWick, 'f', 2));
        row("实体",   QString::number(bodyH, 'f', 2));
    }

    candleDetail_->setText(text);
}

// ═══════════════════════════════════════════════════════════════
// Tab 3: K线形态 — showPatterns
// ═══════════════════════════════════════════════════════════════

void InfoPanel::showPatterns(const QVector<csp::PatternResult>& results) {
    patternResults_ = results;

    // 首次填充: 默认全选所有检出的形态类型
    if (checkedPatternTypes_.isEmpty()) {
        for (const auto& r : results)
            checkedPatternTypes_.insert(static_cast<int>(r.type));
    }
    applyPatternFilter();
}

// patternCategory: 根据 PatternType 枚举值范围确定分类
//   0-19: 单线形态
//   20-39: 双线形态
//   40+: 三线形态
static QString patternCategory(csp::PatternType type) {
    int t = static_cast<int>(type);
    if (t < 20) return "单线";
    if (t < 40) return "双线";
    return "三线";
}

// ── applyPatternFilter: 分类 × 方向筛选 + 重建形态列表 ──
// 核心算法:
//   1. 遍历 patternResults_, 按分类/方向筛选
//   2. 聚合统计: typeCount[type]++, typeMaxConf[type] = max(conf)
//   3. 按枚举值排序 (保证显示顺序稳定)
//   4. 重建 QListWidget (blockSignals 避免触发 itemChanged)
//   5. 从 checkedPatternTypes_ 恢复每个 item 的勾选状态

void InfoPanel::applyPatternFilter() {
    QString selCat = patternCatFilter_ ? patternCatFilter_->currentText() : "全部";
    QString selDir = patternDirFilter_ ? patternDirFilter_->currentText() : "全部";

    // ── 第一步: 按类型聚合统计 ──
    QMap<csp::PatternType, int> typeCount;     // 出现次数
    QMap<csp::PatternType, int> typeMaxConf;   // 最大置信度 (百分比)
    QMap<csp::PatternType, int> typeDirection; // 方向 (1/-1/0)

    for (const auto& r : patternResults_) {
        // 分类筛选
        if (selCat != "全部" && patternCategory(r.type) != selCat) continue;
        // 方向筛选
        if (selDir == "📈看涨" && r.direction <= 0) continue;
        if (selDir == "📉看跌" && r.direction >= 0) continue;
        if (selDir == "➖中性" && r.direction != 0) continue;

        typeCount[r.type]++;
        int conf100 = static_cast<int>(r.confidence * 100);
        typeMaxConf[r.type] = qMax(typeMaxConf[r.type], conf100);
        typeDirection[r.type] = r.direction;
    }

    // ── 第二步: 按枚举值升序排序 ──
    auto types = typeCount.keys();
    std::sort(types.begin(), types.end(), [](csp::PatternType a, csp::PatternType b) {
        return static_cast<int>(a) < static_cast<int>(b);
    });

    // ── 第三步: 重建列表 (blockSignals 防循环触发) ──
    patternList_->blockSignals(true);
    patternList_->clear();

    if (types.isEmpty()) {
        auto* item = new QListWidgetItem("无匹配形态");
        item->setFlags(Qt::NoItemFlags);  // 不可交互
        item->setForeground(QColor("#6c7086"));
        patternList_->addItem(item);
        patternList_->blockSignals(false);
        updateSelectAllLabel();
        return;
    }

    for (auto type : types) {
        int cnt = typeCount[type];
        int confPct = typeMaxConf[type];
        int dir = typeDirection[type];

        // 方向图标: 🔴=看涨, 🟢=看跌
        QString dirIcon = (dir > 0)  ? QString::fromUtf8(" 🔴") :
                           (dir < 0) ? QString::fromUtf8(" 🟢") : "";

        // 格式化: "形态名🔴 ×次数 (置信度%)"
        QString label = QString("%1%2 ×%3 (%4%)")
            .arg(csp::CandlestickPatterns::patternName(type), dirIcon)
            .arg(cnt).arg(confPct);

        auto* item = new QListWidgetItem(label);
        item->setFlags(Qt::ItemIsUserCheckable | Qt::ItemIsEnabled | Qt::ItemIsSelectable);

        // 从 checkedPatternTypes_ 恢复勾选状态 (跨筛选持久化)
        bool wasChecked = checkedPatternTypes_.contains(static_cast<int>(type));
        item->setCheckState(wasChecked ? Qt::Checked : Qt::Unchecked);

        item->setData(Qt::UserRole, static_cast<int>(type));
        patternList_->addItem(item);
    }

    patternList_->blockSignals(false);
    updateSelectAllLabel();
}

// ── updateSelectAllLabel: 更新全选按钮文字 ──────
// 统计当前可见项 (有 ItemIsUserCheckable 标志) 的勾选比例:
//   全部勾选 → "全不选"  否则 → "全选"

void InfoPanel::updateSelectAllLabel() {
    int total = 0, checked = 0;
    for (int i = 0; i < patternList_->count(); i++) {
        auto* item = patternList_->item(i);
        if (item && (item->flags() & Qt::ItemIsUserCheckable)) {
            total++;
            if (item->checkState() == Qt::Checked) checked++;
        }
    }
    if (total == 0) {
        selectAllBtn_->setText(QString::fromUtf8("全选"));
        return;
    }
    selectAllBtn_->setText(checked == total ? QString::fromUtf8("全不选")
                                            : QString::fromUtf8("全选"));
}

// ── enabledPatternTypes: 获取勾选的形态类型 ──────

QVector<int> InfoPanel::enabledPatternTypes() const {
    QVector<int> types;
    for (int t : checkedPatternTypes_)
        types.append(t);
    return types;
}

// ── 右键菜单: 复制快捷键 ────────────────────────

void InfoPanel::contextMenuEvent(QContextMenuEvent* event) {
    QMenu menu(this);
    auto* titleAction = menu.addAction("contract-viewer-contract-info");
    QObject::connect(titleAction, &QAction::triggered, []() {
        QApplication::clipboard()->setText("contract-viewer-contract-info");
    });
    menu.exec(event->globalPos());
}
