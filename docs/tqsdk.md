# 天勤 TQSDK 数据源

> 最后更新: 2026-06-01 13:30 (UTC+8)

## 账号信息

| 项目 | 值 |
|------|-----|
| 用户名 | zlg |
| 密码 | leigang@1698 |
| SDK 版本 | 3.10.0 |
| 状态 | ⚠️ 试用期（到期时间待确认） |
| 官方文档 | https://www.shinnytech.com/tqsdk |
| 专业版购买 | https://www.shinnytech.com/tqsdk-buy/ |

---

## 核心 API

### 已使用

| API | 用途 | 限制 |
|------|------|------|
| `get_kline_serial` | 实时 K 线序列（自动更新） | 单次上限 10000 根，周期 ≤ 28天 |
| `get_kline_data_series` | 按时间范围拉历史 K 线 | **仅限专业版**，不支持实时更新 |
| `get_quote` | 实时盘口行情 | 需要 `wait_update()` 驱动 |

### `get_kline_serial` 详解

```python
api.get_kline_serial(symbol, duration_seconds, data_length=200, adj_type=None)
```

- `symbol`: `SHFE.fu2605` 格式（交易所.品种合约）
- `duration_seconds`: 60=分钟, 3600=小时, 86400=日线
- `data_length`: 最大 10000 根
- 返回序列**实时更新**，适合在线策略

### `get_kline_data_series` 详解

```python
api.get_kline_data_series(symbol, duration_seconds, start_dt, end_dt)
```

- 按时间范围拉取，不限制数据量
- 用于历史回补：从上市日拉到最新
- **专业版独占**，试用期可用
- 返回 DataFrame，**不自动更新**，不要在循环内调用

### `get_quote` 详解

```python
quote = api.get_quote('SHFE.fu2605')
api.wait_update()
print(quote.last_price, quote.bid_price1, quote.ask_price1)
```

---

## 品种前缀映射

| 品种 | 品种代码 | 交易所 | TQSDK 前缀 | 主力连续 |
|------|:----:|--------|------|------|
| 燃料油 | FU | SHFE | `SHFE.fu` | `KQ.m@SHFE.fu` |
| 甲醇 | MA | CZCE | `CZCE.MA` | `KQ.m@CZCE.MA` |
| 原油 | SC | INE | `INE.sc` | `KQ.m@INE.sc` |
| 螺纹钢 | RB | SHFE | `SHFE.rb` | `KQ.m@SHFE.rb` |
| 热卷 | HC | SHFE | `SHFE.hc` | `KQ.m@SHFE.hc` |
| 沥青 | BU | SHFE | `SHFE.bu` | `KQ.m@SHFE.bu` |
| 氧化铝 | AO | SHFE | `SHFE.ao` | `KQ.m@SHFE.ao` |
| 棉花 | CF | CZCE | `CZCE.CF` | `KQ.m@CZCE.CF` |
| 纯碱 | SA | CZCE | `CZCE.SA` | `KQ.m@CZCE.SA` |
| 玻璃 | FG | CZCE | `CZCE.FG` | `KQ.m@CZCE.FG` |
| 玉米 | C | DCE | `DCE.c` | `KQ.m@DCE.c` |
| 聚丙烯 | PP | DCE | `DCE.pp` | `KQ.m@DCE.pp` |

---

## 交易所代码

| 代码 | 全称 | 说明 |
|------|------|------|
| CFFEX | 中金所 | 股指/国债期货 |
| SHFE | 上期所 | 金属/能源/化工 |
| DCE | 大商所 | 农产品/化工 |
| CZCE | 郑商所 | 农产品/化工 |
| INE | 上海国际能源 | 原油/燃料油 |
| GFEX | 广期所 | 碳排放/新能源 |

---

## 使用脚本

所有天勤脚本位于 `scripts/tqsdk/`：

| 脚本 | 说明 | 核心 API |
|------|------|------|
| `batch_all_varieties.py` | 多品种批量拉取日线+分钟线 | `get_kline_serial` + `get_kline_data_series` |
| `incremental_update.py` | 增量更新（DataSyncService 调用） | `get_kline_data_series` |
| `daily_sync.py` | 日线同步守护 | `get_kline_data_series` |
| `build_contract_db.py` | 单合约建库 | 同上 |
| `backfill_min1_all.py` | 分钟线历史回补 | `get_kline_data_series` |
| `fix_min1_gaps.py` | min1 缺口修复 | `get_kline_data_series` |
| `download_min.py` | 主力连续分钟线 | `get_kline_serial` |
| `fetch_data.py` | 主力连续日线 | `get_kline_serial` |
| `patch_missing_ma.py` | MA 缺失合约补拉 | `get_kline_data_series` |

---

## 数据流向

```
┌─────────────────────────────────────────┐
│  天勤 TQSDK                              │
│  ├─ get_kline_serial (实时，≤10000根)     │
│  └─ get_kline_data_series (历史回补)      │
│              │                           │
│              ▼ UTC → BJT 转换            │
│         pandas DataFrame                 │
│              │                           │
│              ▼ to_sql                    │
│   data/tqsdk/contracts/{品种}/{CODE}.db  │
│   ├── daily          (日线 86400s)        │
│   ├── min1           (1分钟 60s)          │
│   └── contract_info  (合约元数据)         │
└─────────────────────────────────────────┘
```

---

## 关键注意事项

- **时间转换**：天勤返回 UTC，必须转北京时间（+8h）后存储
- **10000 根限制**：`get_kline_serial` 单次上限 10000 根，历史回补必须用 `get_kline_data_series`
- **专业版依赖**：`get_kline_data_series` 仅专业版可用。试用期结束后可能失效，需要购买或切换方案
- **过期降级**：试用期到期后 `get_kline_serial` 的 data_length 可能从 10000 降到 8000
- **合约代码格式**：`交易所代码.品种合约`（如 `SHFE.fu2605`），不是 `FU2605.SHF`
- **断线重连**：`TqApi` 内置自动重连，但长时间任务建议加 try/except 保护
- **速率限制**：免费版有请求频次限制，批量脚本已内置延迟

---

## 使用记录

| 日期 | 操作 | 结果 |
|------|------|:--:|
| 2026-05-27 | 12品种全量数据拉取（907合约） | ✅ |
| 2026-05-28 | min1 历史回补 (+1338万分钟线) | ✅ |
| 2026-05-29 | min1 缺口修复 (197合约) | ✅ |
| 2026-06-01 | 增量更新 (+213日线 +11269分钟线) | ✅ |
| 2026-06-01 | server DataSyncService 接入定时调度 | ✅ |

---

## 待办

- [ ] 确认试用期到期时间，评估是否购买专业版
- [ ] 试用期到期后评估备选方案（tuShare `ft_mins` 等）
- [ ] 如购买专业版，更新 API 配额信息
