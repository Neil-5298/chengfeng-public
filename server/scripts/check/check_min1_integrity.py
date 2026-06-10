#!/usr/bin/env python3
"""分钟线完整性检查 V2 — 逐日逐段扫描，只检测交易时段内真缺口
用法: python check_min1_integrity.py [FU] [MA] ...  (不传参数=全部12品种)
"""
import sqlite3, os, sys, json, time
from datetime import datetime, timedelta

# ── 配置 ──────────────────────────────────────────────
DATA_DIR = "/opt/chengfeng/data/tqsdk/contracts"
OUT_DIR  = "/opt/chengfeng/data/tqsdk"
import configparser
_cfg = configparser.ConfigParser()
_cfg.read(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'config', 'config.ini'))
TUSHARE_TOKEN = _cfg.get('tushare', 'token', fallback='')

# 品种 → tushare 交易所
VARIETY_EXCHANGE = {
    'FU': 'SHFE', 'SC': 'INE',  'RB': 'SHFE', 'HC': 'SHFE',
    'BU': 'SHFE', 'AO': 'SHFE',
    'MA': 'CZCE', 'CF': 'CZCE', 'SA': 'CZCE', 'FG': 'CZCE',
    'C':  'DCE',  'PP': 'DCE',
}

# 各品种夜盘结束时间 (实际数据验证)
# 格式: 品种 → 夜盘结束时间
NIGHT_END_TIMES = {
    'FU': '23:00:00',   # 燃料油
    'SC': '02:30:00',   # 原油
    'RB': '23:00:00',   # 螺纹钢
    'HC': '23:00:00',   # 热卷
    'BU': '23:00:00',   # 沥青
    'AO': '01:00:00',   # 氧化铝
    'MA': '23:00:00',   # 甲醇
    'CF': '23:00:00',   # 棉花
    'SA': '23:00:00',   # 纯碱
    'FG': '23:00:00',   # 玻璃
    'C':  '23:00:00',   # 玉米
    'PP': '23:00:00',   # 聚丙烯
}

# 日盘时段 (所有品种共用)
DAY_SESSIONS = [
    ('morning1', '09:00:00', '10:15:00'),
    ('morning2', '10:30:00', '11:30:00'),
    ('afternoon','13:30:00', '15:00:00'),
]

GAP_MINUTES = 5        # > 5 分钟算缺口

# ── tushare 交易日历 (可选) ────────────────────────────
_tushare_pro = None

def _get_pro():
    global _tushare_pro
    if _tushare_pro is None:
        try:
            import tushare as ts
            ts.set_token(TUSHARE_TOKEN)
            _tushare_pro = ts.pro_api()
        except Exception as e:
            print(f"  [WARN] tushare 初始化失败: {e}", flush=True)
            _tushare_pro = False
    return _tushare_pro if _tushare_pro is not False else None

def fetch_trading_calendar(exchange, start, end):
    """拉取交易日历，返回 is_open=1 的 cal_date 集合 (YYYYMMDD)"""
    pro = _get_pro()
    if pro is None:
        return None
    try:
        df = pro.fut_trade_cal(exchange=exchange, start_date=start, end_date=end)
        if df is not None and len(df) > 0:
            return set(df[df['is_open'] == 1]['cal_date'].tolist())
    except Exception as e:
        print(f"  [WARN] tushare {exchange}: {e}", flush=True)
    return None

def get_trading_calendar(varieties):
    """按品种拉取交易日历，按交易所去重缓存"""
    calendars = {}
    exchanges_needed = set(VARIETY_EXCHANGE[v] for v in varieties)
    for ex in sorted(exchanges_needed):
        c = fetch_trading_calendar(ex, '20100101', '20301231')
        if c:
            calendars[ex] = c
            print(f"  {ex}: {len(c)} 交易日", flush=True)
    return calendars

# ── 工具 ──────────────────────────────────────────────
def next_date(date_str):
    dt = datetime.strptime(date_str, '%Y-%m-%d')
    return (dt + timedelta(days=1)).strftime('%Y-%m-%d')

def parse_dt(s):
    return datetime.strptime(s, '%Y-%m-%d %H:%M:%S')

def dt_fmt(dt):
    return dt.strftime('%Y-%m-%d %H:%M:%S')

# ── 单时段检查 ────────────────────────────────────────
def check_one_session(cur, date_str, name, t_start, t_end, cross=False):
    """返回该时段内的 issue 列表"""
    issues = []

    if cross:
        s = f"{date_str} {t_start}"
        e = f"{next_date(date_str)} {t_end}"
    else:
        s = f"{date_str} {t_start}"
        e = f"{date_str} {t_end}"

    ses_start = parse_dt(s)
    ses_end   = parse_dt(e)

    cur.execute(
        "SELECT datetime FROM min1 WHERE datetime >= ? AND datetime <= ? ORDER BY datetime",
        (s, e)
    )
    rows = [r[0] for r in cur.fetchall()]
    if not rows:
        return issues  # 无数据不报

    # 开头缺失
    first = parse_dt(rows[0])
    head_gap = (first - ses_start).total_seconds() / 60
    if head_gap > GAP_MINUTES:
        issues.append({
            'type': 'start_missing', 'session': name,
            'first_bar': rows[0], 'gap_min': round(head_gap,1),
        })

    # 结尾缺失
    last = parse_dt(rows[-1])
    tail_gap = (ses_end - last).total_seconds() / 60
    if tail_gap > GAP_MINUTES:
        issues.append({
            'type': 'end_missing', 'session': name,
            'last_bar': rows[-1], 'gap_min': round(tail_gap,1),
        })

    # 段内缺口
    for i in range(len(rows) - 1):
        a = parse_dt(rows[i])
        b = parse_dt(rows[i + 1])
        g = (b - a).total_seconds() / 60
        if g > GAP_MINUTES:
            issues.append({
                'type': 'intra_gap', 'session': name,
                'from': rows[i], 'to': rows[i+1], 'gap_min': round(g,1),
            })

    return issues

# ── 跨日缺口 ──────────────────────────────────────────
def check_cross_day(dates, trading_days_set):
    """dates: 排序后的日期列表 (YYYY-MM-DD), trading_days_set: YYYYMMDD"""
    issues = []
    for i in range(len(dates) - 1):
        d1 = dates[i]
        d2 = dates[i + 1]
        cur_dt = datetime.strptime(d1, '%Y-%m-%d') + timedelta(days=1)
        end_dt = datetime.strptime(d2, '%Y-%m-%d')
        missed = []
        while cur_dt < end_dt:
            f = cur_dt.strftime('%Y%m%d')
            if trading_days_set is None or f in trading_days_set:
                missed.append(cur_dt.strftime('%Y-%m-%d'))
            cur_dt += timedelta(days=1)
        if missed:
            issues.append({
                'type': 'cross_day',
                'from': d1, 'to': d2,
                'missing_days': missed,
            })
    return issues

# ── 单合约检查 (优化: 逐日一次 SQL + 字符串比较) ──
def check_contract(db_path, name, variety, td_set):
    """variety: 品种大写，用于查夜盘结束时间"""
    night_end = NIGHT_END_TIMES.get(variety, '23:00:00')
    night_cross = night_end < '21:00:00'  # 结束时间<开始=跨日
    sessions_def = [
        ('morning1', '09:00:00', '10:15:00', False),
        ('morning2', '10:30:00', '11:30:00', False),
        ('afternoon','13:30:00', '15:00:00', False),
        ('night',    '21:00:00', night_end, night_cross),
    ]
    issues = []

    conn = sqlite3.connect(f'file:{db_path}?mode=ro', uri=True)
    cur = conn.cursor()

    cur.execute("SELECT name FROM sqlite_master WHERE type='table' AND name='min1'")
    if not cur.fetchone():
        conn.close()
        return [{'type': 'no_table', 'detail': '缺 min1 表'}]

    cur.execute("SELECT COUNT(*) FROM min1")
    if cur.fetchone()[0] == 0:
        conn.close()
        return [{'type': 'empty', 'detail': 'min1 空表'}]

    cur.execute("SELECT DISTINCT substr(datetime,1,10) AS d FROM min1 ORDER BY d")
    dates = [r[0] for r in cur.fetchall()]

    for d in dates:
        nd = next_date(d)
        # 一次 SQL 取当天全部时段数据
        q_start = f"{d} 09:00:00"
        q_end = f"{nd} {night_end}" if night_cross else f"{d} {night_end}"
        cur.execute(
            "SELECT datetime FROM min1 WHERE datetime >= ? AND datetime <= ? ORDER BY datetime",
            (q_start, q_end))
        all_rows = [r[0] for r in cur.fetchall()]
        if not all_rows:
            continue

        for sn, st, et, xd in sessions_def:
            ses_start = f"{d} {st}"
            ses_end   = f"{nd} {et}" if xd else f"{d} {et}"
            # 字符串比较筛选 (ISO 格式天然可比较)
            rows = [r for r in all_rows if ses_start <= r <= ses_end]
            if not rows:
                continue

            ses_start_dt = parse_dt(ses_start)
            ses_end_dt   = parse_dt(ses_end)

            first_dt = parse_dt(rows[0])
            head_gap = (first_dt - ses_start_dt).total_seconds() / 60
            if head_gap > GAP_MINUTES:
                issues.append({'type': 'start_missing', 'session': sn,
                    'first_bar': rows[0], 'gap_min': round(head_gap,1), 'date': d})

            last_dt = parse_dt(rows[-1])
            tail_gap = (ses_end_dt - last_dt).total_seconds() / 60
            if tail_gap > GAP_MINUTES:
                issues.append({'type': 'end_missing', 'session': sn,
                    'last_bar': rows[-1], 'gap_min': round(tail_gap,1), 'date': d})

            for i in range(len(rows) - 1):
                a = parse_dt(rows[i])
                b = parse_dt(rows[i + 1])
                g = (b - a).total_seconds() / 60
                if g > GAP_MINUTES:
                    issues.append({'type': 'intra_gap', 'session': sn,
                        'from': rows[i], 'to': rows[i+1], 'gap_min': round(g,1), 'date': d})

    if td_set is not None:
        for iss in check_cross_day(dates, td_set):
            issues.append(iss)

    conn.close()
    return issues

# ── 主流程 ────────────────────────────────────────────
def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    varieties = [v.upper() for v in args] if args else sorted([
        'FU','SC','RB','HC','BU','AO','MA','CF','SA','FG','C','PP'
    ])

    print(f"品种: {varieties}")
    cal_map = {}
    try:
        print(f"加载交易日历...", flush=True)
        cal_map = get_trading_calendar(varieties)
    except Exception as e:
        print(f"  交易日历加载失败(跳过跨日检查): {e}", flush=True)

    all_results = {}
    grand_total = grand_ok = grand_issues = 0
    grand_gaps = grand_start = grand_end = grand_cross = 0

    for v_up in varieties:
        v_low = v_up.lower()
        v_dir = os.path.join(DATA_DIR, v_low)
        if not os.path.isdir(v_dir):
            print(f"[{v_up}] 目录不存在，跳过")
            continue

        db_files = sorted([f for f in os.listdir(v_dir) if f.endswith('.db')])
        print(f"\n[{v_up}] {len(db_files)} 合约", flush=True)

        ex = VARIETY_EXCHANGE.get(v_up)
        td_set = cal_map.get(ex)

        v_ok = v_issues = v_gaps = v_start = v_end = v_cross = 0
        v_contract_issues = []

        t0 = time.time()
        for idx, db_file in enumerate(db_files):
            db_path = os.path.join(v_dir, db_file)
            cname = db_file.replace('.db', '')
            iss = check_contract(db_path, cname, v_up, td_set)

            if iss:
                v_issues += 1
                # 分类统计
                g = sum(1 for i in iss if i.get('type') == 'intra_gap')
                s = sum(1 for i in iss if i.get('type') == 'start_missing')
                e = sum(1 for i in iss if i.get('type') == 'end_missing')
                c = sum(1 for i in iss if i.get('type') == 'cross_day')
                v_gaps += g; v_start += s; v_end += e; v_cross += c
                v_contract_issues.append({'contract': cname, 'issues': iss})
            else:
                v_ok += 1

            if (idx + 1) % 20 == 0:
                elapsed = time.time() - t0
                print(f"  ... {idx+1}/{len(db_files)} ({elapsed:.0f}s)", flush=True)

        elapsed = time.time() - t0
        print(f"  [{v_up}] ✅{v_ok} ⚠️{v_issues} "
              f"缺口{v_gaps} 头缺{v_start} 尾缺{v_end} 跨日{v_cross} "
              f"({elapsed:.0f}s)", flush=True)

        # 品种 JSON
        v_json = {
            'variety': v_up,
            'checked_at': datetime.now().isoformat(),
            'total': len(db_files), 'ok': v_ok, 'issues_count': v_issues,
            'gaps': v_gaps, 'start_missing': v_start, 'end_missing': v_end,
            'cross_day': v_cross,
            'contract_issues': v_contract_issues,
        }
        out_json = os.path.join(OUT_DIR, f'min1_check_v2_{v_low}.json')
        with open(out_json, 'w') as f:
            json.dump(v_json, f, ensure_ascii=False, indent=2)

        all_results[v_up] = v_json
        grand_total += len(db_files)
        grand_ok += v_ok
        grand_issues += v_issues
        grand_gaps += v_gaps
        grand_start += v_start
        grand_end += v_end
        grand_cross += v_cross

    # ── 汇总 md ────────────────────────────────────────
    lines = [
        '# 分钟线完整性检查报告 V2',
        f'\n检查时间: {datetime.now().strftime("%Y-%m-%d %H:%M:%S")}',
        f'\n## 汇总',
        f'\n- 扫描合约: {grand_total}',
        f'- ✅ 通过: {grand_ok}',
        f'- ⚠️ 有问题: {grand_issues}',
        f'- 段内缺口: {grand_gaps}',
        f'- 开头缺失: {grand_start}',
        f'- 结尾缺失: {grand_end}',
        f'- 跨日缺失: {grand_cross}',
        f'\n## 按品种',
        f'\n| 品种 | 合约数 | 通过 | 问题 | 段内缺口 | 开头缺失 | 结尾缺失 | 跨日缺失 |',
        f'|------|--------|------|------|----------|----------|----------|----------|',
    ]
    for v_up in sorted(all_results):
        r = all_results[v_up]
        lines.append(
            f"| {v_up} | {r['total']} | {r['ok']} | {r['issues_count']} | "
            f"{r['gaps']} | {r['start_missing']} | {r['end_missing']} | {r['cross_day']} |"
        )

    summary_md = os.path.join(OUT_DIR, 'min1_check_v2_summary.md')
    with open(summary_md, 'w') as f:
        f.write('\n'.join(lines) + '\n')

    print(f"\n{'='*60}")
    print(f"合计: {grand_total} 合约  ✅{grand_ok}  ⚠️{grand_issues}")
    print(f"  缺口{grand_gaps}  头缺{grand_start}  尾缺{grand_end}  跨日{grand_cross}")
    print(f"汇总: {summary_md}")

# ── 入口: 单品种测试模式 ──────────────────────────────
if __name__ == '__main__':
    main()
