# 乘风系统 (ChengFeng Trading System)

> 小而美的期货量化交易系统 —— C++17 / Qt6 三模块架构 + Python 策略绑定。
> 少依赖、少抽象层，整个系统可打包带走。

## 这是什么

一套从 0 到 1 独立设计开发的轻量级期货量化系统，覆盖 **行情数据管理 → K线可视化 → 策略回测** 全链路：

```
┌─────────────────────────────────────────────────────────────┐
│                        chengfeng/                            │
│                                                              │
│  ┌──────────────┐   JSON over TCP    ┌──────────────────┐    │
│  │   server/    │ ←────── 9527 ────→ │     client/      │    │
│  │  数据服务端   │   (同步进度推送)     │   Qt6 Widgets    │    │
│  │  Qt6 Core    │                    │  K线/MACD/形态    │    │
│  │  7×24 常驻   │                    │  合约浏览/数据面板  │    │
│  └──────┬───────┘                    └────────┬─────────┘    │
│         │            ┌──────────────┐         │              │
│         │            │   backtest/  │ ← 9528  │              │
│         └─ SQLite ──→│  C++ 回测引擎 │←────────┘              │
│            (data/)   │  + pybind11  │                        │
│                      └──────┬───────┘                        │
│                             ↓                                │
│                    Python 子类化策略                          │
│                                                              │
│  common/ — 共享基础库: cf::net / cf::data / cf::time          │
└─────────────────────────────────────────────────────────────┘
```

| 模块 | 技术 | 职责 |
|------|------|------|
| `server/` | C++ Qt6 Core（无 GUI） | 7×24 常驻；DataSyncService 定时自动拉取行情（天勤 TQSDK）、数据质检；Socket 推送同步进度 |
| `client/` | C++ Qt6 Widgets | K线图表、MACD 指标、蜡烛图形态识别、合约浏览、数据面板、日志查看 |
| `backtest/` | C++ Qt6 Core + pybind11 | 事件驱动回测引擎：限价/市价撮合、净额持仓、账户资金/保证金管理、绩效统计；导出 Python 模块支持子类化写策略 |
| `common/` | C++ 静态库 | `cf::net`（JSON-over-TCP 封包 + SocketServer）、`cf::data`（行情类型 Bar + MarketReader）、`cf::time`（北京时间 ⇄ epoch 毫秒）、vendored sqlite3 |

### 数据规模（私有数据库，不随仓库分发）

- 12 个期货品种（燃料油、甲醇、原油、螺纹钢、热卷、沥青、氧化铝、棉花、纯碱、玻璃、玉米、聚丙烯）
- 900+ 个合约，日线 21.9 万+ 根，分钟线 7500 万+ 根，跨度 2019–2026
- SQLite 标准化存储：每合约一个 `.db`，含日线 + 分钟线 + 元数据

## 构建

依赖：CMake ≥ 3.18、Qt 6.x、Python 3.10+ 与 pybind11（`pip install pybind11`，回测绑定需要）、GCC/Clang（C++17）。

```bash
# 顶层 umbrella 一键构建三个模块
cmake -S . -B build \
  -DQT_PREFIX=/path/to/Qt/6.x/gcc_64 \
  -DPYBIND11_DIR=$(python3 -m pybind11 --cmakedir)
cmake --build build -j

# 配置账号（数据同步需要天勤/tushare 账号，免费注册）
cp server/config/config.example.ini server/config/config.ini
# 编辑 config.ini 填入账号，并按实际部署位置调整 [paths]
```

> 注：源码内默认根目录为 `/opt/chengfeng`，按实际部署位置调整 `config.ini` 的 `[paths]` 段。
> 路径集中化配置在重构计划中。

## 写一个策略（Python）

回测引擎核心为 C++，经 pybind11 trampoline 导出。策略继承 `backtest.StrategyBase`，每根 K 线回调 `on_bar`，返回订单列表：

```python
import backtest

class MyStrategy(backtest.StrategyBase):
    def on_bar(self, index: int, bar, account) -> list:
        ...  # 计算信号
        o = backtest.Order()
        o.direction = backtest.Direction.BUY   # BUY / SELL
        o.type = backtest.OrderType.LIMIT      # 限价 / 市价
        o.price, o.volume = bar.close, 1
        return [o]

    def on_trade(self, trade):
        ...  # 成交回调
```

```bash
python backtest/python/run_backtest.py --db <合约.db> --strategy ma_cross
```

内置示例策略：双均线交叉（Python 版 `backtest/python/strategies/ma_cross.py`，C++ 版 `backtest/src/strategy/ma_cross.cpp`）。
回测输出 JSON 报告：绩效统计、逐笔成交明细。

## 数据从哪来

行情数据通过 [天勤 TQSDK](https://www.shinnytech.com/tianqin/)（免费）拉取，交易日历等辅助数据来自 [tushare](https://tushare.pro/)。
仓库不包含任何行情数据（数据源授权所限）。配置好 `config.ini` 后：

```bash
server/scripts/tqsdk/batch_all_varieties.py   # 全量拉取
server/scripts/tqsdk/incremental_update.py    # 增量更新
server/scripts/check/check_min1_integrity.py  # 分钟线完整性检查（逐日逐段扫描真缺口）
```

## 设计取向

- **小而美**：不引入消息队列/ORM/大框架，本地 TCP + SQLite + 纯 C++，单机即全部。
- **三模块独立 CMake 工程** + 共享基础库，顶层 umbrella 编排，可单独构建任一模块。
- **C++ 做引擎，Python 做策略**：性能关键路径（撮合、统计、数据扫描）全部 C++，策略迭代用 Python。
- 持续重构：const 正确性、统一错误处理、命名约定、死代码清理（开发历史约 100 commits，因含行情数据保留在私有仓库）。

## License

源码仅作技术展示与学习用途。行情数据版权归各数据源所有。
