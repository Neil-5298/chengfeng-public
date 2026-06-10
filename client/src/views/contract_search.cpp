// ==== contract_search.cpp =======================================================
// 模块: 视图层 — 合约快速搜索框 (实现)
//
// 搜索流程:
//   1. buildIndex() — 扫描所有 .db 构建 SearchResult 向量
//   2. onTextChanged() — 对索引评分排序, 取前 POPUP_MAX 条填充弹窗
//   3. showPopup() — 定位弹窗到输入框正下方 (mapToGlobal)
//   4. onItemClicked() — 关闭弹窗, 发出 contractSelected 信号
//
// 评分算法 (matchScore):
//   100 — 精确匹配 (如输入 "FU2605" 精确命中)
//    80 — 前缀匹配 (如输入 "FU2" 匹配 FU2xxx 系列)
//    60 — 包含匹配 (如输入 "2605" 包含在 FU2605 中)
//    40 — 中文名匹配 (如输入 "燃料" 匹配 "燃料油2605")
//     0 — 不匹配

#include "contract_search.h"
#include <QApplication>
#include <QScreen>
#include <QScrollBar>

// ── 构造: 初始化输入框 + 弹窗 + 信号连接 ──────

ContractSearch::ContractSearch(const QString& dataDir, QWidget* parent)
    : QWidget(parent), dataDir_(dataDir)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 4);
    layout->setSpacing(0);

    // ── 搜索输入框 ──
    input_ = new QLineEdit(this);
    input_->setObjectName("contractSearchInput");
    input_->setPlaceholderText("🔍 搜索合约 (代码/品种名)");
    input_->setClearButtonEnabled(true);
    input_->setFixedHeight(32);
    layout->addWidget(input_);

    // ── 下拉弹窗 (独立顶层 Qt::Popup 窗口) ──
    // 使用 Qt::Popup 确保点击外部自动关闭
    popup_ = new QListWidget;
    popup_->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint);
    popup_->setAttribute(Qt::WA_TranslucentBackground, false);
    popup_->setObjectName("contractSearchPopup");
    popup_->setMaximumHeight(400);
    popup_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    popup_->setFocusPolicy(Qt::NoFocus);  // 不抢焦点, 保持输入框活跃

    // Catppuccin Mocha 深色主题
    popup_->setStyleSheet(R"(
        QListWidget#contractSearchPopup {
            background: #1e1e2e;
            border: 1px solid #89b4fa;
            border-radius: 0 0 6px 6px;
            padding: 4px;
        }
        QListWidget#contractSearchPopup::item {
            padding: 8px 12px;
            color: #cdd6f4;
            font-size: 13px;
            border-bottom: 1px solid #2a2a3e;
        }
        QListWidget#contractSearchPopup::item:hover {
            background: #292942;
            color: #cdd6f4;
        }
        QListWidget#contractSearchPopup::item:selected {
            background: #363660;
        }
    )");

    // ── 信号连接 ──
    // 输入变化 → 触发搜索
    connect(input_, &QLineEdit::textChanged, this, &ContractSearch::onTextChanged);
    // 点击弹窗项 → 选中合约
    connect(popup_, &QListWidget::itemClicked, this, &ContractSearch::onItemClicked);

    // 回车键 → 选中弹窗第一项 (最快匹配)
    connect(input_, &QLineEdit::returnPressed, [this]() {
        if (popup_->count() > 0 && popup_->isVisible()) {
            onItemClicked(popup_->item(0));  // 模拟点击第一项
        }
    });

    setFixedHeight(42);
}

// ── setDataDir: 切换数据目录并重建索引 ─────────

void ContractSearch::setDataDir(const QString& dataDir) {
    dataDir_ = dataDir;
    refresh();
}

// ── refresh: 重建索引 ──────────────────────────

void ContractSearch::refresh() {
    buildIndex();
}

// ── buildIndex: 扫描所有合约构建 SearchResult 索引 ──
// 遍历 dataDir_ 下每个子目录 (品种) 内的 .db 文件

void ContractSearch::buildIndex() {
    index_.clear();
    QDir base(dataDir_);
    if (!base.exists()) return;

    // 品种中文名映射 (与 contract_info_dialog 保持一致)
    QMap<QString, QString> cnames;
    cnames["fu"] = "燃料油"; cnames["ma"] = "甲醇"; cnames["sc"] = "原油";
    cnames["rb"] = "螺纹钢"; cnames["hc"] = "热卷"; cnames["bu"] = "沥青";
    cnames["ao"] = "氧化铝"; cnames["cf"] = "棉花"; cnames["sa"] = "纯碱";
    cnames["fg"] = "玻璃"; cnames["c"] = "玉米"; cnames["pp"] = "聚丙烯";

    // 遍历品种目录
    for (const auto& entry : base.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QString vname = cnames.value(entry, entry);  // 取中文名, 无映射则用目录名
        QDir vdir(dataDir_ + "/" + entry);
        // 遍历该品种下的所有 .db 文件
        for (const auto& db : vdir.entryList({"*.db"}, QDir::Files)) {
            QString contract = db.chopped(3);  // 去除 ".db" 后缀 → 合约代码
            SearchResult r;
            r.contract = contract;
            r.variety = entry;
            r.name = vname + contract.mid(entry.size());  // 如 "燃料油2605"
            r.dbPath = dataDir_ + "/" + entry + "/" + db;
            index_.append(r);
        }
    }
}

// ── matchScore: 四级匹配评分 ───────────────────
// 返回值越大匹配度越高, >0 才显示在弹窗中

int ContractSearch::matchScore(const SearchResult& r, const QString& keyword) const {
    QString kw = keyword.toUpper();  // 统一转大写 (不区分大小写)

    // 精确代码匹配 (如输入 "FU2605")
    if (r.contract.toUpper() == kw) return 100;

    // 前缀匹配 (如输入 "FU2")
    if (r.contract.toUpper().startsWith(kw)) return 80;

    // 包含匹配 (如输入 "2605")
    if (r.contract.toUpper().contains(kw)) return 60;

    // 中文名匹配 (如输入 "燃料")
    if (r.name.contains(keyword, Qt::CaseInsensitive)) return 40;

    return 0;  // 不匹配
}

// ── onTextChanged: 输入变化 → 评分排序 → 填充弹窗 ──

void ContractSearch::onTextChanged(const QString& text) {
    // 少于 2 个字符: 不触发搜索
    if (text.length() < MIN_CHARS) {
        popup_->hide();
        return;
    }

    // ── 第一步: 对所有结果评分 ──
    QVector<QPair<int, int>> scored;  // <评分, 索引>
    for (int i = 0; i < index_.size(); i++) {
        int s = matchScore(index_[i], text);
        if (s > 0) scored.append({s, i});
    }

    // ── 第二步: 降序排序 (高分在前) ──
    std::sort(scored.begin(), scored.end(), [](auto& a, auto& b) { return a.first > b.first; });

    // ── 第三步: 取前 POPUP_MAX 条填充弹窗 ──
    popup_->clear();
    int count = qMin(scored.size(), POPUP_MAX);
    for (int i = 0; i < count; i++) {
        const auto& r = index_[scored[i].second];
        // 格式化显示: "FU2605  FU  |  燃料油2605"
        auto* item = new QListWidgetItem(
            QString("%1  %2  |  %3").arg(r.contract, -10, ' ')
                                     .arg(r.variety.toUpper(), -4)
                                     .arg(r.name));
        // 隐式存储路径和合约代码 (供 onItemClicked 使用)
        item->setData(Qt::UserRole, r.dbPath);
        item->setData(Qt::UserRole + 1, r.contract);
        popup_->addItem(item);
    }

    if (popup_->count() > 0)
        showPopup();
    else
        popup_->hide();
}

// ── showPopup: 定位弹窗到输入框正下方 ────────────
// 使用 mapToGlobal 将输入框局部坐标转为屏幕绝对坐标

void ContractSearch::showPopup() {
    QPoint pos = input_->mapToGlobal(QPoint(0, input_->height()));
    int w = qMax(input_->width(), 260);  // 最小宽度 260px
    popup_->setFixedWidth(w);
    popup_->move(pos);
    popup_->show();
    popup_->raise();  // 确保在最顶层
}

// ── onItemClicked: 确定选中结果 ──────────────────
// 从 QListWidgetItem 的 UserRole 中取出 dbPath

void ContractSearch::onItemClicked(QListWidgetItem* item) {
    QString dbPath = item->data(Qt::UserRole).toString();
    QString name = item->data(Qt::UserRole + 1).toString();
    input_->setText(name);   // 回填输入框
    popup_->hide();          // 关闭弹窗
    emit contractSelected(dbPath, name);
}
