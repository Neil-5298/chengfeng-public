// ═══════════════════════════════════════════════════════════════
// client/src/views/server_control_widget.cpp
// ═══════════════════════════════════════════════════════════════
// 服务端控制组件实现 — 三态切换 + 按钮信号转发
//
// 架构:
//   ServerControlWidget (QWidget)
//   ├── statusDot_ (QLabel)  → 状态指示灯
//   ├── statusText_ (QLabel) → 状态文字
//   ├── versionText_ (QLabel)→ 版本信息
//   └── actionBtn_ (QPushButton) → emit startRequested/stopRequested

#include "server_control_widget.h"
#include <QHBoxLayout>

// 构造: 初始化布局 (状态行 + 版本信息 + 操作按钮)
ServerControlWidget::ServerControlWidget(QWidget* parent) : QWidget(parent) {
    setObjectName("serverControlWidget");

    auto* mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(8, 6, 8, 6);
    mainLayout->setSpacing(4);

    auto* statusRow = new QHBoxLayout();
    statusRow->setSpacing(6);

    statusDot_ = new QLabel("⚫", this);
    statusDot_->setFixedSize(18, 18);
    statusDot_->setAlignment(Qt::AlignCenter);
    statusDot_->setStyleSheet("font-size: 14px;");

    statusText_ = new QLabel("服务端未连接", this);
    statusText_->setStyleSheet("color: #a6adc8; font-size: 13px; font-weight: 600;");
    statusRow->addWidget(statusDot_);
    statusRow->addWidget(statusText_, 1);

    mainLayout->addLayout(statusRow);

    versionText_ = new QLabel("", this);
    versionText_->setStyleSheet("color: #585b70; font-size: 11px; padding-left: 24px;");
    versionText_->setVisible(false);
    mainLayout->addWidget(versionText_);

    actionBtn_ = new QPushButton("启动服务", this);
    actionBtn_->setFixedHeight(28);
    actionBtn_->setStyleSheet(R"(
        QPushButton {
            background: #2a3a2a; color: #a6e0a6;
            border: 1px solid #3a5a3a; border-radius: 5px;
            font-size: 12px; font-weight: 600; padding: 0 12px;
        }
        QPushButton:hover { background: #345034; }
        QPushButton:pressed { background: #1e3020; }
    )");
    mainLayout->addWidget(actionBtn_);

    // 按钮点击: 根据当前状态发送不同信号 (由父窗口处理实际启停逻辑)
    connect(actionBtn_, &QPushButton::clicked, [this]() {
        if (online_) emit stopRequested();
        else emit startRequested();
    });

    setStyleSheet(R"(
        #serverControlWidget {
            background: #181825;
            border-top: 1px solid #313244;
        }
    )");
}

void ServerControlWidget::setOnline(bool online, const QString& version) {
    online_ = online;
    starting_ = false;
    version_ = version;
    updateUi();
}

void ServerControlWidget::setStarting(bool starting) {
    starting_ = starting;
    updateUi();
}

// ── 三态 UI 更新 ──
void ServerControlWidget::updateUi() {
    if (starting_) {
        statusDot_->setText("🟡");
        statusDot_->setStyleSheet("font-size: 14px;");
        statusText_->setText("正在启动...");
        statusText_->setStyleSheet("color: #eedd60; font-size: 13px; font-weight: 600;");
        actionBtn_->setText("启动中...");
        actionBtn_->setEnabled(false);
        actionBtn_->setStyleSheet(R"(
            QPushButton {
                background: #3a3a20; color: #888860;
                border: 1px solid #4a4a30; border-radius: 5px;
                font-size: 12px; padding: 0 12px;
            }
        )");
        versionText_->setVisible(false);
    } else if (online_) {
        statusDot_->setText("🟢");
        statusDot_->setStyleSheet("font-size: 14px;");
        statusText_->setText("服务端在线");
        statusText_->setStyleSheet("color: #60d060; font-size: 13px; font-weight: 600;");
        actionBtn_->setText("停止服务");
        actionBtn_->setEnabled(true);
        actionBtn_->setStyleSheet(R"(
            QPushButton {
                background: #4a2a2a; color: #e0a0a0;
                border: 1px solid #5a3a3a; border-radius: 5px;
                font-size: 12px; font-weight: 600; padding: 0 12px;
            }
            QPushButton:hover { background: #5a3535; }
            QPushButton:pressed { background: #3a2020; }
        )");
        if (!version_.isEmpty()) {
            versionText_->setText(version_);
            versionText_->setVisible(true);
        }
    } else {
        statusDot_->setText("🔴");
        statusDot_->setStyleSheet("font-size: 14px;");
        statusText_->setText("服务端离线");
        statusText_->setStyleSheet("color: #e06060; font-size: 13px; font-weight: 600;");
        actionBtn_->setText("启动服务");
        actionBtn_->setEnabled(true);
        actionBtn_->setStyleSheet(R"(
            QPushButton {
                background: #2a3a2a; color: #a6e0a6;
                border: 1px solid #3a5a3a; border-radius: 5px;
                font-size: 12px; font-weight: 600; padding: 0 12px;
            }
            QPushButton:hover { background: #345034; }
            QPushButton:pressed { background: #1e3020; }
        )");
        versionText_->setVisible(false);
    }
}
