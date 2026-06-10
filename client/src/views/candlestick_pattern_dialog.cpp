// ==== candlestick_pattern_dialog.cpp ===========================================
// 模块: 视图层 — 蜡烛图形态管理对话框 (实现)
//
// 核心职责:
//   1. 维护 33 种蜡烛图形态的完整元数据 (PatternDesc 静态数组)
//   2. 实现多条件筛选逻辑: 分类 × 方向 × 置信度三重过滤
//   3. 提供形态列表 → 形态详情的导航入口 (双击行)
//
// 33 种形态分类体系 (来源: 丁圣元《日本蜡烛图技术》):
//   ┌────────────┬──────────────────────────────────────┐
//   │ 单线 (11 种)│ 锤子线/上吊线/流星线/倒锤子/纺锤线/    │
//   │            │ 十字星/长腿十字/墓碑十字/蜻蜓十字/      │
//   │            │ 光头光脚/风高浪大                     │
//   ├────────────┼──────────────────────────────────────┤
//   │ 双线 (8 种) │ 吞没(看涨/看跌)/孕线(看涨/看跌)/      │
//   │            │ 刺透/乌云盖顶/平头顶/平头底             │
//   ├────────────┼──────────────────────────────────────┤
//   │ 三线 (14 种)│ 启明星/黄昏星/十字变体/三白兵/三黑鸦/   │
//   │            │ 三内升/三内降/三外升/三外降/上升三法/    │
//   │            │ 下降三法/塔形顶/塔形底                  │
//   └────────────┴──────────────────────────────────────┘

#include "candlestick_pattern_dialog.h"
#include "candlestick_pattern_detail_dialog.h"
#include <candlestick_pattern.h>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QStatusBar>
#include <QApplication>
#include <QDir>
#include <QMap>

// ── 形态描述数据结构 ──────────────────────────
// PatternDesc: 每种形态的元数据
//   分类依据: 丁圣元《日本蜡烛图技术》第4-8章
//   direction: 1=看涨(红), -1=看跌(绿), 0=中性(黄)
//   description: 包含形态特征与市场含义的双行描述

struct PatternDesc {
    csp::PatternType type;      // 形态枚举值 (与识别引擎保持一致)
    QString category;           // 分类标签: "单线" / "双线" / "三线"
    int     direction;          // 方向: 1=看涨, -1=看跌, 0=中性
    QString description;        // 形态特征 + 市场含义 (两行)
};

/// 静态获取 33 种形态的完整描述数组 (单例避免重复构造)
static const QVector<PatternDesc>& patternDescs() {
    static const QVector<PatternDesc> descs = {
        // ── 单线形态 (第4章: 单根蜡烛线) ──
        {csp::PatternType::HAMMER,            "单线",  1,
         "下跌后出现，下影线至少为实体2倍，无上影或极短。"
         "市场曾大幅下挫但被买方强力拉回，显示底部支撑强劲。"},
        {csp::PatternType::HANGING_MAN,       "单线", -1,
         "上涨后出现，外形与锤子线相同，但位置在顶部。"
         "看似多头拉回，实为派发信号，次日低开确认反转。"},
        {csp::PatternType::SHOOTING_STAR,     "单线", -1,
         "上涨后出现，上影线极长（≥实体2倍），下影极短或没有。"
         "多头试图推高但遭遇强力抛压，收盘回落至最低点附近。"},
        {csp::PatternType::INVERTED_HAMMER,   "单线",  1,
         "下跌后出现，上影线极长，形似倒置锤子。"
         "买方试探性上攻被压制，但次日若高开则确认看涨反转。"},
        {csp::PatternType::SPINNING_TOP,      "单线",  0,
         "纺锤线：实体极小，上下影线长度接近。"
         "多空力量均衡，趋势可能停顿或反转，需后续确认。"},
        {csp::PatternType::DOJI,              "单线",  0,
         "十字星：开盘价≈收盘价，多空打了个平手。"
         "趋势中出现的十字星暗示当前动能衰竭，反转概率增大。"},
        {csp::PatternType::LONG_LEGGED_DOJI,  "单线",  0,
         "长腿十字星：上下影线均很长，开盘≈收盘在中间。"
         "多空激烈争夺后回到起点，反转信号比普通十字星更强。"},
        {csp::PatternType::GRAVESTONE_DOJI,   "单线", -1,
         "墓碑十字：上影极长无下影，开收盘在最低点。"
         "多方上攻失败被完全打回，顶部反转信号强烈。"},
        {csp::PatternType::DRAGONFLY_DOJI,    "单线",  1,
         "蜻蜓十字：下影极长无上影，开收盘在最高点。"
         "空方下杀被全数接回，底部反转信号强烈。"},
        {csp::PatternType::MARUBOZU,          "单线",  0,
         "光头光脚线：无上下影线，实体饱满。"
         "阳线=多方完全主导，阴线=空方完全主导，趋势强劲。"},
        {csp::PatternType::HIGH_WAVE,         "单线",  0,
         "风高浪大线：上下影线都极长，实体极小。"
         "剧烈博弈后方向不明，往往是变盘前夕的征兆。"},

        // ── 双线形态 (第5章: 两根蜡烛线组合) ──
        {csp::PatternType::BULLISH_ENGULFING, "双线",  1,
         "看涨吞没：阴线后紧接阳线，阳线实体完全包住阴线实体。"
         "空方力量被多方一口吞没，是强烈的底部反转信号。"},
        {csp::PatternType::BEARISH_ENGULFING, "双线", -1,
         "看跌吞没：阳线后紧接阴线，阴线实体完全包住阳线实体。"
         "多方攻势被空方彻底吞噬，是强烈的顶部反转信号。"},
        {csp::PatternType::BULLISH_HARAMI,    "双线",  1,
         "看涨孕线：长阴线后出现小实体（可阳可阴），被前日实体包容。"
         "下跌动能骤然衰竭，空头力竭，是底部反转预警。"},
        {csp::PatternType::BEARISH_HARAMI,    "双线", -1,
         "看跌孕线：长阳线后出现小实体，被前日实体包容。"
         "上涨势头突然停滞，买方犹豫，是顶部反转预警。"},
        {csp::PatternType::PIERCING_LINE,     "双线",  1,
         "刺透形态：阴线后阳线低开，但收盘穿越前阴线实体的中点以上。"
         "空方低开被多方强力回补，是经典的看涨反转信号。"},
        {csp::PatternType::DARK_CLOUD_COVER,  "双线", -1,
         "乌云盖顶：阳线后阴线高开，但收盘跌入前阳线实体的中点以下。"
         "高开诱多后砸盘回落，是经典的看跌反转信号。"},
        {csp::PatternType::TWEEZER_TOP,       "双线", -1,
         "平头顶：连续两根K线高点几乎相同，构成水平阻力位。"
         "多方屡攻不破，顶部压力确认，常见于上升趋势末端。"},
        {csp::PatternType::TWEEZER_BOTTOM,    "双线",  1,
         "平头底：连续两根K线低点几乎相同，构成水平支撑位。"
         "空方屡攻不破，底部支撑确认，常见于下跌趋势末端。"},

        // ── 三线及以上形态 (第6-7章: 三根及以上蜡烛线组合) ──
        {csp::PatternType::MORNING_STAR,       "三线",  1,
         "启明星：长阴+小星线(跳空低开)+长阳(跳空高开)。"
         "空头衰竭→多空胶着→多头爆发，三阶段底反转，经典做多信号。"},
        {csp::PatternType::EVENING_STAR,       "三线", -1,
         "黄昏星：长阳+小星线(跳空高开)+长阴(跳空低开)。"
         "多头力竭→僵持→空头反扑，三阶段顶反转，经典做空信号。"},
        {csp::PatternType::MORNING_DOJI_STAR,  "三线",  1,
         "十字启明星：启明星变体，中间星线为十字星。"
         "中间十字星代表更剧烈的多空转折，反转信号强度升级。"},
        {csp::PatternType::EVENING_DOJI_STAR,  "三线", -1,
         "十字黄昏星：黄昏星变体，中间星线为十字星。"
         "十字星加剧了转折的力度，顶部信号更加可靠。"},
        {csp::PatternType::THREE_WHITE_SOLDIERS,"三线",  1,
         "三白兵：连续三根递增的饱满阳线，每根收盘接近最高价。"
         "多方步步为营稳步推进，是强势上涨的可靠信号。"},
        {csp::PatternType::THREE_BLACK_CROWS,  "三线", -1,
         "三黑鸦：连续三根递减的饱满阴线，每根收盘接近最低价。"
         "空方节节败退逐步加速，是强势下跌的可靠信号。"},
        {csp::PatternType::THREE_INSIDE_UP,    "三线",  1,
         "三内升：孕线(看涨)+第三根阳线突破孕线高点。"
         "先抑后扬→整理确认→突破启动，上升结构完整。"},
        {csp::PatternType::THREE_INSIDE_DOWN,  "三线", -1,
         "三内降：孕线(看跌)+第三根阴线跌破孕线低点。"
         "先扬后抑→整理确认→破位下行，下跌结构完整。"},
        {csp::PatternType::THREE_OUTSIDE_UP,   "三线",  1,
         "三外升：吞没(看涨)+第三根阳线创出新高。"
         "反转→确认→加速，看涨信号三要素齐全。"},
        {csp::PatternType::THREE_OUTSIDE_DOWN, "三线", -1,
         "三外降：吞没(看跌)+第三根阴线创出新低。"
         "反转→确认→加速，看跌信号三要素齐全。"},
        {csp::PatternType::RISING_THREE_METHOD,"三线",  1,
         "上升三法：长阳线+三根回调小阴线(不破长阳低点)+长阳突破。"
         "趋势中的健康回踩，整理完毕择机上攻，是上涨中继信号。"},
        {csp::PatternType::FALLING_THREE_METHOD,"三线", -1,
         "下降三法：长阴线+三根反弹小阳线(不破长阴高点)+长阴跌破。"
         "下跌趋势中的弱势反弹后继续走低，是下跌中继信号。"},
        {csp::PatternType::TOWER_TOP,          "三线", -1,
         "塔形顶：长阳+数根小实体逐步走弱+长阴吞没。"
         "多头缓慢撤退→空头突然袭击，顶部结构完成。"},
        {csp::PatternType::TOWER_BOTTOM,       "三线",  1,
         "塔形底：长阴+数根小实体逐步走稳+长阳突破。"
         "空头缓慢撤退→多头突然发力，底部结构完成。"},
    };
    return descs;
}

// ── 构造与初始化 ──────────────────────────────

CandlestickPatternDialog::CandlestickPatternDialog(QWidget* parent)
    : FramelessWindow("candlestick-pattern-dialog", parent)
{
    setupUi();     // 构建工具栏 + 表格 + 信号连接
    populateTable(); // 首次加载全部 33 种形态
}

// ── setupUi: 构建完整 UI 布局 ──────────────────
// 布局层次:
//   FramelessWindow (含状态栏)
//   └── toolbar: QHBoxLayout (统计 | 置信度滑块 | 筛选器)
//   └── table_: QTableWidget (5 列形态列表)

void CandlestickPatternDialog::setupUi() {
    setWindowTitle("蜡烛图型态管理 — 丁圣元《日本蜡烛图技术》");
    setWindowIcon("🕯️");
    resize(1000, 620);
    setMinimumSize(720, 400);

    // 状态栏显示形态总数与分类体系说明
    showStatusBar(true);
    statusBar()->showMessage("共 33 种蜡烛图形态 | 丁圣元《日本蜡烛图技术》分类体系");

    // ── 工具栏: 置信度 + 筛选控件 ──
    // 工具栏包含: 统计标签 | 置信度滑块(50-100%) | 分类筛选 | 方向筛选
    auto* toolbar = new QWidget(this);
    toolbar->setObjectName("patternToolbar");
    auto* tbLayout = new QHBoxLayout(toolbar);
    tbLayout->setContentsMargins(10, 6, 10, 6);
    tbLayout->setSpacing(16);

    // 统计标签 (显示筛选后/总数 + 方向分布)
    summaryLabel_ = new QLabel(toolbar);
    summaryLabel_->setStyleSheet("color: #a6adc8; font-size: 13px;");
    tbLayout->addWidget(summaryLabel_);

    // 全局置信度阈值滑块 (50%-100%)
    // 低于阈值的形态识别结果将不在 K 线图上绘制标记
    auto* confLabel = new QLabel("全局置信度阈值:", toolbar);
    confLabel->setStyleSheet("color: #9399b2; font-size: 12px;");
    tbLayout->addWidget(confLabel);

    confidenceSlider_ = new QSlider(Qt::Horizontal, toolbar);
    confidenceSlider_->setRange(50, 100);
    confidenceSlider_->setValue(70);
    confidenceSlider_->setFixedWidth(120);
    confidenceSlider_->setToolTip("低于阈值的形态将不显示在K线图上");
    tbLayout->addWidget(confidenceSlider_);

    confidenceLabel_ = new QLabel("0.70", toolbar);
    confidenceLabel_->setStyleSheet("color: #f5c542; font-size: 13px; font-weight: bold;");
    confidenceLabel_->setFixedWidth(36);
    tbLayout->addWidget(confidenceLabel_);

    // 置信度滑块值变化 → 更新标签 + 写入全局属性 (供 K 线绘制层读取)
    connect(confidenceSlider_, &QSlider::valueChanged, this, [this](int v) {
        double val = v / 100.0;
        confidenceLabel_->setText(QString::number(val, 'f', 2));
        QApplication::instance()->setProperty("csp_min_confidence", val);
    });

    // ── 筛选控件: 分类 + 方向双下拉框 ──
    auto* filterSep = new QLabel("|", toolbar);
    filterSep->setStyleSheet("color: #45475a; font-size: 13px; margin: 0 6px;");
    tbLayout->addWidget(filterSep);

    // 分类筛选: 全部 / 单线 / 双线 / 三线
    categoryFilter_ = new QComboBox(toolbar);
    categoryFilter_->addItems({"全部分类", "单线", "双线", "三线"});
    categoryFilter_->setFixedWidth(90);
    categoryFilter_->setStyleSheet(R"(
        QComboBox { background: #242438; color: #cdd6f4; border: 1px solid #45475a;
                    border-radius: 4px; padding: 3px 8px; font-size: 12px; }
        QComboBox:hover { border-color: #585b70; }
        QComboBox QAbstractItemView { background: #1e1e2e; color: #cdd6f4;
                    selection-background-color: #363660; border: 1px solid #45475a; }
    )");
    tbLayout->addWidget(categoryFilter_);

    // 方向筛选: 全部 / 📈看涨 / 📉看跌 / ➖中性
    directionFilter_ = new QComboBox(toolbar);
    directionFilter_->addItems({"全部方向", "📈 看涨", "📉 看跌", "➖ 中性"});
    directionFilter_->setFixedWidth(100);
    directionFilter_->setStyleSheet(categoryFilter_->styleSheet());
    tbLayout->addWidget(directionFilter_);

    // 双向联动筛选: 分类或方向改变 → 立即 applyFilter 重建表格
    connect(categoryFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CandlestickPatternDialog::applyFilter);
    connect(directionFilter_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &CandlestickPatternDialog::applyFilter);

    // ── 表格: 5 列形态列表 ──
    // 列: 分类(60px) | 形态名称(110px) | 方向(55px) | 代码(90px) | 市场含义(自适应)
    table_ = new QTableWidget(this);
    table_->setObjectName("patternTable");
    table_->setColumnCount(5);
    table_->setHorizontalHeaderLabels({
        "分类", "形态名称", "方向", "代码", "市场含义"
    });
    table_->horizontalHeader()->setStretchLastSection(true);  // 最后一列填充剩余空间
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);  // 整行选中
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);   // 不可编辑
    table_->setAlternatingRowColors(true);                        // 交替行色
    table_->verticalHeader()->setVisible(false);                 // 隐藏行号
    table_->setColumnWidth(0, 60);   // 分类
    table_->setColumnWidth(1, 110);  // 形态名称
    table_->setColumnWidth(2, 55);   // 方向
    table_->setColumnWidth(3, 90);   // 代码
    table_->verticalHeader()->setDefaultSectionSize(48); // 行高容纳两行描述文本

    // 深色主题样式 (Catppuccin Mocha 色系)
    table_->setStyleSheet(R"(
        QTableWidget#patternTable {
            background: #1e1e2e;
            color: #cdd6f4;
            gridline-color: #313244;
            border: none;
            font-size: 13px;
        }
        QTableWidget#patternTable::item {
            padding: 4px 8px;
        }
        QHeaderView::section {
            background: #181825;
            color: #a6adc8;
            font-weight: bold;
            font-size: 12px;
            padding: 6px 8px;
            border: none;
            border-bottom: 2px solid #313244;
        }
    )");

    // ── 布局组装 ──
    // FramelessWindow 的 contentLayout() 为垂直布局
    contentLayout()->addWidget(toolbar);
    contentLayout()->addWidget(table_, 1);  // 拉伸因子 1 = 填充剩余空间

    // ── 双击行 → 打开形态详情对话框 ──
    connect(table_, &QTableWidget::cellDoubleClicked,
            this, &CandlestickPatternDialog::onRowDoubleClicked);
}

// ── populateTable: 首次填充 (委托 applyFilter) ──

void CandlestickPatternDialog::populateTable() {
    applyFilter(); // 以默认"全部"筛选条件加载所有 33 种形态
}

// ── applyFilter: 核心筛选与表格重建 ──────────────
// 筛选流程:
//   1. 读取分类/方向下拉框当前值
//   2. 遍历 33 种形态, 按条件过滤
//   3. 重建 QTableWidget 所有行 (先清空, 再重填)
//   4. 更新统计标签: "共 X/Y 种 | 📈看涨:N | 📉看跌:N | ➖中性:N"

void CandlestickPatternDialog::applyFilter() {
    const auto& descs = patternDescs();
    QString selCategory = categoryFilter_ ? categoryFilter_->currentText() : "全部分类";
    QString selDirection = directionFilter_ ? directionFilter_->currentText() : "全部方向";

    // ── 第一步: 构建筛选后的元素索引列表 ──
    // 分类与方向筛选独立叠加, 任一不匹配即跳过
    QVector<int> filteredIndices;
    for (int i = 0; i < descs.size(); ++i) {
        const auto& d = descs[i];

        // 分类筛选: 非"全部分类"时严格匹配 category 字段
        if (selCategory != "全部分类" && d.category != selCategory) continue;

        // 方向筛选: 看涨(direction>0), 看跌(direction<0), 中性(direction=0)
        if (selDirection == "📈 看涨" && d.direction <= 0) continue;
        if (selDirection == "📉 看跌" && d.direction >= 0) continue;
        if (selDirection == "➖ 中性" && d.direction != 0) continue;

        filteredIndices.append(i);
    }

    // ── 第二步: 重建表格 ──
    table_->setRowCount(0);
    table_->setRowCount(filteredIndices.size());

    int bullish = 0, bearish = 0, neutral = 0;

    for (int row = 0; row < filteredIndices.size(); ++row) {
        const auto& d = descs[filteredIndices[row]];
        QString name = csp::CandlestickPatterns::patternName(d.type);

        // 方向统计 (用于工具栏)
        if (d.direction > 0) bullish++;
        else if (d.direction < 0) bearish++;
        else neutral++;

        // 辅助: 创建不可编辑的表格项
        auto makeItem = [](const QString& text, const QColor& fg = QColor("#cdd6f4")) {
            auto* item = new QTableWidgetItem(text);
            item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            item->setForeground(fg);
            return item;
        };

        // 列 0: 分类 — 颜色编码 (蓝=单线, 黄=双线, 绿=三线)
        //          UserRole 存储原始 descs 索引, 供双击查找
        QColor catColor = d.category == "单线" ? QColor("#89b4fa") :
                          d.category == "双线" ? QColor("#f5c542") :
                                                  QColor("#a6e3a1");
        auto* catItem = makeItem(d.category, catColor);
        QFont catFont = catItem->font();
        catFont.setBold(true);
        catItem->setFont(catFont);
        catItem->setData(Qt::UserRole, filteredIndices[row]); // 存原始数组索引
        table_->setItem(row, 0, catItem);

        // 列 1: 形态名称 (中文)
        table_->setItem(row, 1, makeItem(name, QColor("#cdd6f4")));

        // 列 2: 方向 — 颜色编码 (红=看涨, 绿=看跌, 黄=中性)
        QString dirText;
        QColor dirColor;
        if (d.direction > 0) {
            dirText = "📈 看涨";
            dirColor = QColor("#ef5350");  // 涨红
        } else if (d.direction < 0) {
            dirText = "📉 看跌";
            dirColor = QColor("#26a69a");  // 跌绿
        } else {
            dirText = "➖ 中性";
            dirColor = QColor("#f5c542");  // 中性黄
        }
        auto* dirItem = makeItem(dirText, dirColor);
        QFont dirFont = dirItem->font();
        dirFont.setBold(true);
        dirItem->setFont(dirFont);
        table_->setItem(row, 2, dirItem);

        // 列 3: 代码 (S=单线编号, D=双线编号, T=三线编号)
        //       便于开发调试时快速定位枚举值
        int typeInt = static_cast<int>(d.type);
        QString codeStr;
        if (typeInt < 20)      codeStr = QString("S%1").arg(typeInt, 2, 10, QChar('0'));
        else if (typeInt < 40) codeStr = QString("D%1").arg(typeInt - 20, 2, 10, QChar('0'));
        else                   codeStr = QString("T%1").arg(typeInt - 40, 2, 10, QChar('0'));
        table_->setItem(row, 3, makeItem(codeStr, QColor("#9399b2")));

        // 列 4: 市场含义 (形态特征 + 市场心理, 两行描述)
        table_->setItem(row, 4, makeItem(d.description, QColor("#bac2de")));
    }

    // ── 第三步: 更新统计标签 ──
    int shown = filteredIndices.size();
    int total = descs.size();
    summaryLabel_->setText(QString("共 %1/%2 种  |  📈 看涨: %3  |  📉 看跌: %4  |  ➖ 中性: %5")
        .arg(shown).arg(total).arg(bullish).arg(bearish).arg(neutral));
}

// ── onRowDoubleClicked: 双击打开形态详情 ─────────
// 流程:
//   1. 从首列 QTableWidgetItem 的 UserRole 取原始 descs 索引
//   2. 构造 CandlestickPatternDetailDialog (含 QPainter 自绘图例 + 完整分析)
//   3. 设置为非模态 + 关闭即销毁 (WA_DeleteOnClose)

void CandlestickPatternDialog::onRowDoubleClicked(int row) {
    const auto& descs = patternDescs();

    // 从首列 UserRole 取原始索引 (因为筛选后表格行 ≠ 原始数组行)
    auto* item = table_->item(row, 0);
    if (!item) return;
    int origIdx = item->data(Qt::UserRole).toInt();
    if (origIdx < 0 || origIdx >= descs.size()) return;

    const auto& d = descs[origIdx];
    // 创建非模态详情窗口 — 用户可同时打开多个形态对比
    auto* dlg = new CandlestickPatternDetailDialog(
        d.type, d.category, d.direction, this);
    dlg->setAttribute(Qt::WA_DeleteOnClose);  // 关闭时自动释放内存
    dlg->show();
}
