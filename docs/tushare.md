# tuShare 数据源

> 最后更新: 2026-06-01 13:22 (UTC+8)
> Token 已验证 ✅ | 积分: 2120

## 账号信息

| 项目 | 值 |
|------|-----|
| 积分 | 2120 |
| 注册日期 | — |
| 文档入口 | https://tushare.pro/document/2 |

---

## 接口清单

### ✅ 已接入

| # | 接口 | 用途 | 文档 | 积分 |
|:--:|------|------|------|:--:|
| 1 | `fut_basic` | 合约列表（上市日/退市日/乘数等） | [doc_id=135](https://tushare.pro/document/2?doc_id=135) | 2000 |
| 2 | `fut_daily` | 期货日线行情 | [doc_id=138](https://tushare.pro/document/2?doc_id=138) | 2000 |
| 3 | `fut_trade_cal` | 交易日历 | [doc_id=467](https://tushare.pro/document/2?doc_id=467) | 2000 |

### 🟡 待接入

| # | 接口 | 用途 | 文档 | 积分 | 测试 | 优先级 |
|:--:|------|------|------|:--:|:--:|:--:|
| 4 | `fut_mapping` | 主力/连续合约 → 月合约映射 | [doc_id=189](https://tushare.pro/document/2?doc_id=189) | 2000 | ✅ | ⭐⭐⭐ |
| 5 | `fut_wsr` | 仓单日报（库存变化，基本面分析） | [doc_id=140](https://tushare.pro/document/2?doc_id=140) | 2000 | ✅ | ⭐⭐ |
| 6 | `fut_holding` | 每日成交持仓排名（市场情绪） | [doc_id=139](https://tushare.pro/document/2?doc_id=139) | 2000 | ✅ | ⭐⭐ |
| 7 | `fut_settle` | 结算参数（保证金、手续费率） | [doc_id=141](https://tushare.pro/document/2?doc_id=141) | 2000 | ✅ | ⭐⭐ |
| 8 | `fut_index_daily` | 南华期货指数（品种整体走势） | [doc_id=468](https://tushare.pro/document/2?doc_id=468) | 2000 | ✅ | ⭐ |
| 9 | `ft_limit` | 涨跌停价格（风险管理） | [doc_id=368](https://tushare.pro/document/2?doc_id=368) | 5000 | ❌ | ⭐ |

### 🔴 受限/不适用

| # | 接口 | 用途 | 限制 | 文档 |
|:--:|------|------|------|------|
| 10 | `ft_mins` | 历史分钟行情 | 需单独开权限 | [doc_id=313](https://tushare.pro/document/2?doc_id=313) |
| 11 | `rt_fut_min` | 实时分钟行情 | 需单独开权限 | [doc_id=340](https://tushare.pro/document/2?doc_id=340) |
| 12 | 期货Tick | Tick 高频行情 | csv 网盘交付，收费 | [doc_id=314](https://tushare.pro/document/2?doc_id=314) |
| — | `fut_weekly_monthly` | 周/月线行情 | min1 可合成，无需 | [doc_id=337](https://tushare.pro/document/2?doc_id=337) |
| — | `fut_weekly_detail` | 品种交易周报 | 监管数据，非核心 | [doc_id=216](https://tushare.pro/document/2?doc_id=216) |

---

## Python SDK 用法

```python
import tushare as ts

pro = ts.pro_api('291ad0…5686')

# ── 合约列表 ──
df = pro.fut_basic(exchange='SHFE', fut_type='1',
                   fields='ts_code,symbol,name,list_date,delist_date')

# ── 日线 ──
df = pro.fut_daily(ts_code='FU2505.SHF', start_date='20250101', end_date='20250601')

# ── 交易日历 ──
df = pro.fut_trade_cal(exchange='SHFE', start_date='20250101', end_date='20250601')

# ── 主力映射 ──
df = pro.fut_mapping(ts_code='FU.SHF', start_date='20250101', end_date='20250601')

# ── 仓单日报 ──
df = pro.fut_wsr(symbol='FU', start_date='20250101', end_date='20250601')

# ── 成交持仓排名 ──
df = pro.fut_holding(symbol='FU', trade_date='20250601')

# ── 结算参数 ──
df = pro.fut_settle(ts_code='FU2505.SHF', start_date='20250101', end_date='20250601')

# ── 南华指数 ──
df = pro.fut_index_daily(ts_code='FU.NH', start_date='20250101', end_date='20250601')

# ── 涨跌停 ──
df = pro.ft_limit(cont='FU', start_date='20250101', end_date='20250601')
```

---

## 使用记录

| 日期 | 接口 | 用途 | 结果 |
|------|------|------|:--:|
| 2026-06-01 | 全部 8 个接口 | 连通性测试，全部通过 | ✅ |
| 2026-05-28 | `fut_trade_cal` | 交易日验证 | ✅ |
| 2026-05-27 | `fut_basic` + `fut_daily` | 12品种合约 + 日线 | ✅ |

---

## 注意事项

- **限频**：免费用户有调用频次限制，大批量拉取用循环 + sleep
- **积分**：部分接口需要 ≥2000 积分（当前 2120，刚好过线）
- **ft_limit** 需要 5000 积分，目前不够（2026-06-01 测试: ❌ 积分不足）
- **ft_mins / rt_fut_min** 需单独申请权限，分钟线目前用天勤
- **主力合约**：天勤的 `KQ.m@SHFE.fu` 可以直接拿，tuShare 的 `fut_mapping` 作为备选
- **过期信息**：`mins1a.xiximiao.com` 代理已过期，已从 config.ini 移除
- **Token 安全**：此文档仅在本地，不要提交到公开仓库
