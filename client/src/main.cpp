// ==== main.cpp - 乘风系统客户端入口 =====================================================
//
// 模块职责:
//   应用程序入口 — 初始化 Qt 运行时、加载全局样式、解析数据目录、
//   创建主启动器窗口并启动事件循环。
//
// 启动流程:
//   ┌─────────────────────────────────────────────────────────────┐
//   │ 1. 日志初始化                                               │
//   │    spdlog::set_level(debug) + set_pattern(时间戳+级别+消息)  │
//   │                                                             │
//   │ 2. QApplication 创建                                        │
//   │    应用名: "乘风系统", 版本: "1.0.0"                         │
//   │                                                             │
//   │ 3. 应用图标生成 (createAppIcon)                              │
//   │    动态绘制: 深蓝底 + 🌊 emoji + "乘风" 文字                │
//   │    用于托盘、窗口标题栏统一图标                              │
//   │                                                             │
//   │ 4. QSS 样式加载                                              │
//   │    优先: {appDir}/../resources/style.qss                    │
//   │    回退: {cwd}/resources/style.qss                          │
//   │                                                             │
//   │ 5. 数据目录解析                                              │
//   │    优先级: 命令行参数 > 自动推断 > 默认路径                  │
//   │                                                             │
//   │ 6. 主启动器创建 (MainLauncher)                               │
//   │    MainLauncher 内部完成窗口注册、子模块初始化                │
//   │    → 进入事件循环 app.exec()                                │
//   └─────────────────────────────────────────────────────────────┘
//
// 模块导航:
//   main.cpp
//   ├── MainLauncher (views/main_launcher.h)
//   │   ├── ContractModel (core/contract_model.h)   — 合约品种树
//   │   ├── KlineLoaderThread (core/kline_data_loader.h) — 后台 K线加载
//   │   ├── WindowRegistry (core/window_registry.h) — 窗口注册表
//   │   ├── ServerConnector (network/server_connector.h) — 服务端通信
//   │   └── ... 各类面板和数据面板视图
//   ├── resources/style.qss — 全局深色主题样式
//   └── data/tqsdk/contracts/ — 合约 SQLite 数据库
//
// 设计决策:
//   1. 动态绘制图标 — 避免依赖外部图像文件，确保图标在任何部署环境中可用
//   2. 多路径回退 — 数据目录和 QSS 样式支持多级回退，增强部署灵活性
//   3. 命令行参数 — 第一个参数直接作为数据目录路径，方便开发/测试切换数据集
//   4. 单窗口 + 多面板架构 — MainLauncher 为主窗口，内聚所有功能面板
//
// 环境依赖:
//   - Qt 6.x (Widgets, Network)
//   - spdlog (日志库)
//   - 字体: 系统需安装支持 emoji 的字体（如 Noto Color Emoji）
//
// ========================================================================================

#include <QApplication>
#include <QFile>
#include <QDir>
#include <QPainter>
#include <QPixmap>
#include <QIcon>
#include "views/main_launcher.h"
#include "spdlog/spdlog.h"

// ── 应用图标生成 ───────────────────────────────────────────────────

// 动态绘制应用程序图标 — 深蓝底圆形 + 海浪 emoji + "乘风" 文字
//
// 设计:
//   尺寸: 64×64（通过参数可配置，生成多分辨率图标时复用）
//   配色: 背景 #1a4a6e（深海蓝），文字 #ffffff（纯白）
//   元素:
//     - 最底层: 圆形（QPainter::drawEllipse）
//     - 中间层: 🌊 emoji（居中偏上，字号为画布的 45%）
//     - 顶层: "乘风" 中文（偏下，字号为画布的 20%，加粗）
//
// 返回: QIcon（可在 setWindowIcon / setIcon 中使用）
//
// 问题: emoji 渲染依赖系统字体，部分 Linux 发行版可能缺少
//       Noto Color Emoji 字体导致显示为方框，但不影响功能
static QIcon createAppIcon(int size = 64) {
    QPixmap pix(size, size);
    pix.fill(Qt::transparent);

    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing);  // 抗锯齿 → 圆形边缘光滑

    // 圆形背景
    p.setBrush(QColor("#1a4a6e"));  // 深海蓝
    p.setPen(Qt::NoPen);            // 无边框
    p.drawEllipse(2, 2, size - 4, size - 4);  // 留 2px 边距

    // emoji 海浪 — 居中偏上
    QFont emojiFont;
    emojiFont.setPixelSize(size * 0.45);  // 约 29px (for 64)
    p.setFont(emojiFont);
    p.drawText(QRect(0, size * 0.05, size, size * 0.6), Qt::AlignCenter, "🌊");

    // "乘风" 文字 — 底部居中
    QFont textFont;
    textFont.setPixelSize(size * 0.2);  // 约 13px (for 64)
    textFont.setBold(true);
    p.setFont(textFont);
    p.setPen(Qt::white);
    p.drawText(QRect(0, size * 0.5, size, size * 0.45), Qt::AlignCenter, "乘风");

    p.end();  // 结束绘制（QPixmap 释放 painter 后可用）
    return QIcon(pix);
}

// ── main 入口 ──────────────────────────────────────────────────────

// 应用程序主入口 — 初始化全系统并启动 Qt 事件循环
//
// 参数:
//   argc, argv — 标准 main 参数
//   argv[1] — 可选的合约数据目录路径（覆盖自动检测）
//
// 返回值: app.exec() 的返回码（0 = 正常退出）
int main(int argc, char* argv[]) {
    // ── 第1步: 日志初始化 ──
    // 设置为 debug 级别以在开发阶段获取最详细的日志输出
    // 日志格式: [2026-06-08 09:37:05.123] [debug] 消息内容
    //   %Y-%m-%d %H:%M:%S.%e = 日期 时间.毫秒
    //   %^%l%$               = 彩色日志级别
    //   %v                    = 消息正文
    spdlog::set_level(spdlog::level::debug);
    spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] %v");

    // ── 第2步: QApplication 创建 ──
    // 应用名称和版本用于窗口标题、关于对话框、托盘提示等
    QApplication app(argc, argv);
    app.setApplicationName("乘风系统");
    app.setApplicationVersion("1.0.0");

    // ── 第3步: 应用图标 ──
    // 统一托盘和窗口图标，避免显示默认 Qt 图标
    QIcon appIcon = createAppIcon();
    app.setWindowIcon(appIcon);

    // ── 第4步: 加载全局 QSS 样式 ──
    // QSS (Qt Style Sheets) 实现统一的深色主题外观
    //
    // 路径策略（多级回退）:
    //   优先: {appDir}/../resources/style.qss   (部署环境，从 out/bin/ 向上)
    //   回退: {cwd}/resources/style.qss         (开发环境，从项目根目录)
    //
    // 若两个路径都不可用，应用程序将以系统默认样式运行（灰色）
    QString qssPath = QApplication::applicationDirPath() + "/../resources/style.qss";
    if (!QFile::exists(qssPath)) {
        qssPath = QDir::currentPath() + "/resources/style.qss";
    }
    QFile qssFile(qssPath);
    if (qssFile.open(QFile::ReadOnly)) {
        app.setStyleSheet(qssFile.readAll());
        qssFile.close();
    }

    // ── 第5步: 数据目录解析 ──
    // 多层优先级确定合约数据所在目录:
    //
    //   1. 命令行参数 (argv[1]) — 最高优先级
    //      用法: ./chengfeng-client /path/to/contract_data
    //
    //   2. 自动推断 — 从可执行文件所在目录向上查找
    //      {appDir}/../data/tqsdk/contracts    (out/ → 项目根)
    //      {appDir}/../../data/tqsdk/contracts  (out/ → 再向上)
    //
    //   3. 工作目录推断
    //      {cwd}/data/tqsdk/contracts
    //
    //   4. 绝对路径回退
    //      /opt/chengfeng/data/tqsdk/contracts
    //
    //   5. 默认值
    //      "data/tqsdk/contracts"（相对路径，最后兜底）
    //
    //   使用 QDir::exists() 验证每个候选路径，取第一个存在的。
    //   使用 QDir::absolutePath() 转换为绝对路径（避免相对路径跨模块问题）。
    QString dataDir;
    if (argc > 1) {
        dataDir = argv[1];  // 命令行参数优先
    } else {
        QStringList candidates = {
            QApplication::applicationDirPath() + "/../data/tqsdk/contracts",    // out/ → 项目根
            QApplication::applicationDirPath() + "/../../data/tqsdk/contracts", // out/bin/ → 项目根
            QDir::currentPath() + "/data/tqsdk/contracts",                     // 当前工作目录
            "/opt/chengfeng/data/tqsdk/contracts"  // 硬编码绝对路径
        };
        for (const auto& p : candidates) {
            if (QDir(p).exists()) {
                dataDir = QDir(p).absolutePath();  // 转换为绝对路径
                break;
            }
        }
        if (dataDir.isEmpty()) dataDir = "data/tqsdk/contracts";  // 最终兜底
    }

    // ── 第6步: 创建主启动器并进入事件循环 ──
    // MainLauncher 是应用程序的主窗口和所有子模块的容器。
    // 它在构造函数中完成:
    //   - 窗口注册 (WindowRegistry)
    //   - 合约树模型创建 (ContractModel)
    //   - K线加载线程启动 (KlineLoaderThread)
    //   - 服务端连接建立 (ServerConnector)
    //   - UI 布局与信号槽连接
    //   - 默认加载首个合约（优先加载 fu2305）
    //
    // MainLauncher 销毁顺序:
    //   析构 → 停止 K线加载线程 → 断开服务端连接 → 保存窗口状态
    MainLauncher launcher(dataDir);
    launcher.setWindowIcon(appIcon);
    launcher.show();

    // Qt 事件循环 — 阻塞直到所有窗口关闭或调用 quit()
    // 事件循环处理顺序: 网络事件 → 定时器 → 绘制事件 → 用户输入
    return app.exec();
}
