// ═══════════════════════════════════════════════════════════════
// client/src/views/backtest_control_dialog.cpp
// ═══════════════════════════════════════════════════════════════
// 回测服务控制弹窗实现 — QProcess 进程管理 + TCP 心跳探测
//
// 架构:
//   BacktestControlDialog (QDialog)
//   ├── QProcess     → 管理回测引擎子进程
//   ├── QTimer       → 每 3 秒触发 pingServer()
//   └── QTcpSocket   → 向 127.0.0.1:9528 发送 JSON 探测/控制命令
//
// JSON 协议:
//   ping:     {"type":"ping", "id":"ctl-ping"}     → 期待 {"type":"pong", "data":{"pid":...}}
//   shutdown: {"type":"shutdown", "id":"ctl-stop"} → 优雅关闭

#include "backtest_control_dialog.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGroupBox>
#include <QMessageBox>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>

// 构造: 搭建 UI, 连接信号, 启动定时 ping, 初始探测
BacktestControlDialog::BacktestControlDialog(const QString& serverPath, QWidget* parent)
    : QDialog(parent), serverPath_(serverPath)
{
    setWindowTitle("回测服务控制");

    auto* layout = new QVBoxLayout(this);
    layout->setSpacing(12);

    // ── 状态区 ──────────────────────────────────
    auto* statusBox = new QGroupBox("服务状态", this);
    auto* statusLayout = new QVBoxLayout(statusBox);

    auto* statusRow = new QHBoxLayout();
    statusDot_ = new QLabel("🔴", this);
    statusDot_->setFixedSize(28, 28);
    statusDot_->setAlignment(Qt::AlignCenter);
    statusDot_->setStyleSheet("font-size: 20px;");
    statusRow->addWidget(statusDot_);

    statusText_ = new QLabel("离线", this);
    statusText_->setStyleSheet("color: #e06060; font-size: 16px; font-weight: bold;");
    statusRow->addWidget(statusText_, 1);
    statusLayout->addLayout(statusRow);

    infoText_ = new QLabel("", this);
    infoText_->setStyleSheet("color: #6c7086; font-size: 12px; padding-left: 36px;");
    infoText_->setWordWrap(true);
    statusLayout->addWidget(infoText_);

    layout->addWidget(statusBox);

    // ── 操作区 ──────────────────────────────────
    auto* actionBox = new QGroupBox("操作", this);
    auto* actionLayout = new QHBoxLayout(actionBox);
    actionLayout->setSpacing(10);

    auto btnStyle = [](const QString& bg, const QString& fg, const QString& border) {
        return QString(R"(
            QPushButton {
                background: %1; color: %2;
                border: 1px solid %3; border-radius: 5px;
                font-size: 13px; font-weight: 600;
                padding: 8px 20px; min-width: 80px;
            }
            QPushButton:hover { opacity: 0.9; }
            QPushButton:pressed { opacity: 0.7; }
            QPushButton:disabled { background: #2a2a3a; color: #585870; border-color: #3a3a4a; }
        )").arg(bg, fg, border);
    };

    startBtn_ = new QPushButton("启动", this);
    startBtn_->setStyleSheet(btnStyle("#2a3a2a", "#a6e0a6", "#3a5a3a"));
    actionLayout->addWidget(startBtn_);

    stopBtn_ = new QPushButton("停止", this);
    stopBtn_->setStyleSheet(btnStyle("#4a2a2a", "#e0a0a0", "#5a3a3a"));
    stopBtn_->setEnabled(false);
    actionLayout->addWidget(stopBtn_);

    restartBtn_ = new QPushButton("重启", this);
    restartBtn_->setStyleSheet(btnStyle("#3a3a20", "#e0d080", "#4a4a30"));
    restartBtn_->setEnabled(false);
    actionLayout->addWidget(restartBtn_);

    layout->addWidget(actionBox);
    layout->addStretch();

    // ── 信号连接: 按钮 → 槽函数 ──
    connect(startBtn_, &QPushButton::clicked, this, &BacktestControlDialog::startServer);
    connect(stopBtn_, &QPushButton::clicked, this, &BacktestControlDialog::stopServer);
    connect(restartBtn_, &QPushButton::clicked, this, &BacktestControlDialog::restartServer);

    // ── 定时 ping: 每 3 秒探测一次服务端 ──
    pingTimer_ = new QTimer(this);
    connect(pingTimer_, &QTimer::timeout, this, &BacktestControlDialog::pingServer);
    pingTimer_->start(3000);  // 每 3 秒 ping 一次

    // 初始探测
    QTimer::singleShot(500, this, &BacktestControlDialog::pingServer);
}

BacktestControlDialog::~BacktestControlDialog() {
    pingTimer_->stop();
    if (pingSock_) {
        pingSock_->abort();
        pingSock_->deleteLater();
    }
}

// ── 操作 ──────────────────────────────────────

// 启动回测引擎: 检查文件存在 → 创建 QProcess → 设置回调 → 启动
void BacktestControlDialog::startServer() {
    if (!QFileInfo::exists(serverPath_)) {
        QMessageBox::warning(this, "错误",
            QString("找不到回测引擎:\n%1").arg(serverPath_));
        return;
    }
    if (process_ && process_->state() == QProcess::Running) return;

    if (process_) { process_->deleteLater(); process_ = nullptr; }

    process_ = new QProcess(this);
    connect(process_, &QProcess::started, this, &BacktestControlDialog::onProcessStarted);
    connect(process_, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
            this, &BacktestControlDialog::onProcessFinished);
    connect(process_, &QProcess::errorOccurred, this, &BacktestControlDialog::onProcessError);

    process_->setProgram(serverPath_);
    process_->start();

    statusText_->setText("启动中...");
    statusText_->setStyleSheet("color: #eedd60; font-size: 16px; font-weight: bold;");
    statusDot_->setText("🟡");
    startBtn_->setEnabled(false);
    stopBtn_->setEnabled(false);
    restartBtn_->setEnabled(false);
}

// 停止回测引擎: TCP shutdown 优先, 失败时 QProcess::terminate/kill
void BacktestControlDialog::stopServer() {
    // 通过 TCP 发送 shutdown 指令
    auto* sock = new QTcpSocket(this);
    connect(sock, &QTcpSocket::connected, [sock]() {
        QJsonObject msg;
        msg["type"] = "shutdown";
        msg["id"] = "ctl-stop";
        QJsonDocument doc(msg);
        sock->write(doc.toJson(QJsonDocument::Compact) + "\n");
        sock->flush();
        sock->waitForBytesWritten(2000);
        sock->deleteLater();
    });
    connect(sock, &QTcpSocket::errorOccurred, [sock, this](QAbstractSocket::SocketError) {
        sock->deleteLater();
        // 如果发不了 shutdown，直接 kill 进程
        if (process_ && process_->state() == QProcess::Running) {
            process_->terminate();
            QTimer::singleShot(2000, this, [this]() {
                if (process_ && process_->state() == QProcess::Running)
                    process_->kill();
            });
        }
    });
    sock->connectToHost("127.0.0.1", 9528);

    statusText_->setText("停止中...");
    statusText_->setStyleSheet("color: #eedd60; font-size: 16px; font-weight: bold;");
    startBtn_->setEnabled(false);
    stopBtn_->setEnabled(false);
    restartBtn_->setEnabled(false);
}

// 重启: 先停后启, 离线时直接启动
void BacktestControlDialog::restartServer() {
    // 先停后启
    auto doStart = [this]() {
        QTimer::singleShot(1000, this, &BacktestControlDialog::startServer);
    };

    if (online_) {
        stopServer();
        QTimer::singleShot(3000, this, doStart);
    } else {
        doStart();
    }
}

// ── Ping 探测: 向 127.0.0.1:9528 发起 TCP 连接 ──
void BacktestControlDialog::pingServer() {
    if (pingSock_) {
        pingSock_->abort();
        pingSock_->deleteLater();
        pingSock_ = nullptr;
    }

    pingSock_ = new QTcpSocket(this);
    connect(pingSock_, &QTcpSocket::connected, this, &BacktestControlDialog::onPingOk);
    connect(pingSock_, &QTcpSocket::errorOccurred, this, &BacktestControlDialog::onPingFail);
    pingSock_->connectToHost("127.0.0.1", 9528);
}

// ping 连接成功: 发送 {"type":"ping"} 等待 pong 响应
void BacktestControlDialog::onPingOk() {
    // 收到 connected 信号 = 端口可达，发 ping 命令
    QJsonObject msg;
    msg["type"] = "ping";
    msg["id"] = "ctl-ping";
    QJsonDocument doc(msg);
    pingSock_->write(doc.toJson(QJsonDocument::Compact) + "\n");
    pingSock_->flush();

    // 等待响应
    connect(pingSock_, &QTcpSocket::readyRead, [this]() {
        QByteArray data = pingSock_->readAll();
        if (data.contains("pong")) {
            auto resp = QJsonDocument::fromJson(data).object();
            pingPid_ = resp["data"].toObject()["pid"].toInt();
            if (!online_) {
                startedAt_ = QDateTime::currentDateTime();
            }
            online_ = true;
            updateUi();
        }
        pingSock_->deleteLater();
        pingSock_ = nullptr;
    });

    // 超时处理
    QTimer::singleShot(2000, this, [this]() {
        if (pingSock_) {
            pingSock_->deleteLater();
            pingSock_ = nullptr;
        }
    });
}

// ping 失败: 标记离线, 更新 UI
void BacktestControlDialog::onPingFail() {
    pingSock_->deleteLater();
    pingSock_ = nullptr;
    if (online_) {
        online_ = false;
        updateUi();
    }
}

// ── 进程回调 ──────────────────────────────────

void BacktestControlDialog::onProcessStarted() {
    startedAt_ = QDateTime::currentDateTime();
    // 等待进程完全就绪后 ping 会检测到
}

void BacktestControlDialog::onProcessFinished(int exitCode) {
    Q_UNUSED(exitCode);
    process_ = nullptr;
    online_ = false;
    updateUi();
}

void BacktestControlDialog::onProcessError(QProcess::ProcessError err) {
    Q_UNUSED(err);
    process_ = nullptr;
    online_ = false;
    updateUi();
}

// ── UI 更新: 根据 online_ 状态切换控件显示 ──

QString BacktestControlDialog::formatUptime() const {
    if (!startedAt_.isValid() || !online_) return "";
    qint64 secs = startedAt_.secsTo(QDateTime::currentDateTime());
    if (secs < 60) return QString("%1 秒").arg(secs);
    if (secs < 3600) return QString("%1 分 %2 秒").arg(secs / 60).arg(secs % 60);
    return QString("%1 时 %2 分").arg(secs / 3600).arg((secs % 3600) / 60);
}

void BacktestControlDialog::updateUi() {
    if (online_) {
        statusDot_->setText("🟢");
        statusText_->setText("在线");
        statusText_->setStyleSheet("color: #60d060; font-size: 16px; font-weight: bold;");
        infoText_->setText(QString("端口: 9528  |  PID: %1  |  运行: %2\n路径: %3")
            .arg(pingPid_).arg(formatUptime()).arg(serverPath_));
        startBtn_->setEnabled(false);
        stopBtn_->setEnabled(true);
        restartBtn_->setEnabled(true);
    } else {
        statusDot_->setText("🔴");
        statusText_->setText("离线");
        statusText_->setStyleSheet("color: #e06060; font-size: 16px; font-weight: bold;");
        infoText_->setText(QString("端口: 9528\n路径: %1").arg(serverPath_));
        startBtn_->setEnabled(QFileInfo::exists(serverPath_));
        stopBtn_->setEnabled(false);
        restartBtn_->setEnabled(false);
    }
}
