// ==== candlestick_pattern_detail_dialog.cpp ====================================
// 模块: 视图层 — 蜡烛图形态详情窗口 (构造与 UI 布局)
//
// 本文件仅负责窗口装配: 上方 PatternDiagramWidget 图例 + 下方可滚动 HTML 富文本。
// 拆分后的协作单元:
//   - pattern_diagram_widget.cpp — PatternDiagramWidget (QPainter 自绘 K 线图例)
//   - pattern_diagram_data.cpp   — buildDiagram() (32 种形态的图例数据)
//   - pattern_detail_text.cpp    — buildDetailText() (四段式 HTML 分析文本)

#include "candlestick_pattern_detail_dialog.h"
#include <QScrollArea>
#include <QStatusBar>
#include <QFrame>

CandlestickPatternDetailDialog::CandlestickPatternDetailDialog(
        csp::PatternType type, const QString& category, int direction,
        QWidget* parent)
    : FramelessWindow("candlestick-detail", parent)
{
    setupUi(type, category, direction);
}

// setupUi: 组装详情窗口布局
//
// 布局层次:
//   FramelessWindow
//   └── diagram_ (PatternDiagramWidget, 固定高度 230-280px)
//   └── scrollArea (QScrollArea, 可滚动区域)
//       └── infoLabel_ (QLabel, 支持 HTML 富文本渲染)

void CandlestickPatternDetailDialog::setupUi(csp::PatternType type,
                                              const QString& category,
                                              int direction) {
    QString name = csp::CandlestickPatterns::patternName(type);
    setWindowTitle(QString("蜡烛图型态详情 — %1").arg(name));
    setWindowIcon("🕯️");
    resize(620, 720);
    setMinimumSize(480, 600);

    showStatusBar(true);
    statusBar()->showMessage(QString("依据: 丁圣元《日本蜡烛图技术》| %1 | %2")
        .arg(category).arg(name));

    // ── 图例组件: QPainter 自绘 K 线图 ──
    // 高度限制 230-280px, 确保图例不会过大挤占分析文本空间
    PatternDiagramData dia = buildDiagram(type);
    diagram_ = new PatternDiagramWidget(this);
    diagram_->setMinimumHeight(230);
    diagram_->setMaximumHeight(280);
    diagram_->setDiagram(dia);

    // ── 滚动区域: 容纳 HTML 富文本分析 ──
    // 使用 QScrollArea 确保长文本可滚动查看
    auto* scrollArea = new QScrollArea(this);
    scrollArea->setObjectName("patternDetailScroll");
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setAttribute(Qt::WA_StyledBackground, false);
    scrollArea->setStyleSheet(
        "#patternDetailScroll { background: #181825; border: none; }"
        "#patternDetailScroll > QWidget > QWidget { background: #181825; }"
        "QScrollBar:vertical { background: #181825; width: 8px; }"
        "QScrollBar::handle:vertical { background: #45475a; border-radius: 4px; }");
    scrollArea->viewport()->setAutoFillBackground(false);

    // QLabel 作为 HTML 渲染目标
    infoLabel_ = new QLabel();
    infoLabel_->setObjectName("patternDetailLabel");
    infoLabel_->setWordWrap(true);               // 自动换行
    infoLabel_->setTextFormat(Qt::RichText);     // 支持 HTML 标签和 CSS
    infoLabel_->setContentsMargins(16, 8, 16, 16);
    infoLabel_->setAttribute(Qt::WA_StyledBackground, false);
    infoLabel_->setStyleSheet("#patternDetailLabel { background: #181825; }");
    infoLabel_->setText(buildDetailText(type, category, direction));
    scrollArea->setWidget(infoLabel_);

    // ── 布局组装 ──
    // contentLayout() 为 FramelessWindow 提供的垂直布局
    contentLayout()->addWidget(diagram_);
    contentLayout()->addWidget(scrollArea, 1);  // 拉伸因子 1 = 填充剩余空间
}
