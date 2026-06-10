#!/usr/bin/env python3
"""
每日同步守护脚本
- 检查 12 品种是否有新合约上市
- 增量更新活跃合约的最新交易日数据
- 记录所有操作到 sync_log 表
- 用法: python daily_sync.py [--check-only]
"""
import configparser, os, sys, sqlite3, glob, gc, time
import pandas as pd
from datetime import datetime, timezone, timedelta

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']
BJT = timezone(timedelta(hours=8))

DATA_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts')
DB_PATH = os.path.join(ROOT, 'window_registry.db')
CHECK_ONLY = '--check-only' in sys.argv

# 关注的品种
VARIETIES = {
    'FU': ('SHFE.fu', 'fu'), 'RB': ('SHFE.rb', 'rb'), 'HC': ('SHFE.hc', 'hc'),
    'BU': ('SHFE.bu', 'bu'), 'AO': ('SHFE.ao', 'ao'),
    'MA': ('CZCE.MA', 'ma'), 'CF': ('CZCE.CF', 'cf'), 'SA': ('CZCE.SA', 'sa'),
    'FG': ('CZCE.FG', 'fg'), 'C': ('DCE.c', 'c'), 'PP': ('DCE.pp', 'pp'),
    'SC': ('INE.sc', 'sc'),
}

# ── sync_log 表 ──────────────────────────────

def init_sync_log():
    conn = sqlite3.connect(DB_PATH)
    conn.execute("""
        CREATE TABLE IF NOT EXISTS sync_log (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            sync_time TEXT NOT NULL,
            action TEXT NOT NULL,
            variety TEXT,
            contract TEXT,
            detail TEXT,
            rows_added INTEGER DEFAULT 0,
            status TEXT DEFAULT 'ok'
        )
    """)
    conn.commit()
    conn.close()

def log_sync(action, variety='', contract='', detail='', rows=0, status='ok'):
    conn = sqlite3.connect(DB_PATH)
    now = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    conn.execute(
        "INSERT INTO sync_log (sync_time, action, variety, contract, detail, rows_added, status) VALUES (?,?,?,?,?,?,?)",
        (now, action, variety, contract, detail, rows, status)
    )
    conn.commit()
    conn.close()


# ── 辅助 ──────────────────────────────────────

def to_bjt(df):
    df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
    if df['datetime'].dt.tz is None:
        df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
    df['datetime'] = df['datetime'].dt.tz_localize(None)
    df = df[df['datetime'].dt.year > 2000]
    df = df.rename(columns={'close_oi': 'open_oi'})
    cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
    df = df[[c for c in cols if c in df.columns]]
    df = df.drop_duplicates(subset='datetime')
    df = df.sort_values('datetime')
    return df


# ── 1. 快速检查新合约 (仅本地对比，不调API) ──────

def check_new_contracts_fast():
    """
    对比本地文件和合约规律，找出可能缺失的近期合约
    不调天勤API，秒级完成
    """
    possible_missing = []
    
    # 当前月份和未来几个月应该存在的合约
    now = datetime.now(BJT)
    curr_yy = now.year % 100
    curr_mm = now.month
    
    for sym, (prefix, sd) in VARIETIES.items():
        local_dir = os.path.join(DATA_DIR, sd)
        local = set()
        for f in glob.glob(f'{local_dir}/{sym}*.db'):
            local.add(os.path.basename(f).replace('.db', ''))
        
        # 检查当前月前后6个月的合约
        for offset in range(-3, 9):  # -3到+8个月
            m = curr_mm + offset
            y = curr_yy + (m - 1) // 12
            m = ((m - 1) % 12) + 1
            
            if prefix.startswith('CZCE'):
                # CZCE: 年尾数+月(两位) → MA2602本地, CZCE.MA602天勤
                code = f"{sym}{y:02d}{m:02d}"
                tq = f"{prefix}{y%10}{m:02d}"
            else:
                code = f"{sym}{y:02d}{m:02d}"
                tq = f"{prefix}{y:02d}{m:02d}"

            # 跳过已知的奇数月品种的偶数月 (CF, C)
            if sym in ('CF', 'C') and m % 2 == 0:
                continue
            
            if code not in local:
                possible_missing.append((code, tq))
    
    return possible_missing


# ── 2. 下载新合约 ─────────────────────────────

def download_new_contract(api, sym, code, tq_code, sd):
    cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
    db_path = os.path.join(DATA_DIR, sd, f'{code}.db')

    if CHECK_ONLY:
        return True

    try:
        # 日线
        klines = api.get_kline_serial(tq_code, 86400, data_length=500)
        df = pd.DataFrame(klines)
        if len(df) == 0:
            return False
        df = to_bjt(df)
        daily_cnt = len(df)
    except:
        return False

    try:
        klines_m = api.get_kline_serial(tq_code, 60, data_length=10000)
        df_m = pd.DataFrame(klines_m)
        df_m = to_bjt(df_m) if len(df_m) > 0 else pd.DataFrame()
        min1_cnt = len(df_m)
    except:
        df_m = pd.DataFrame()
        min1_cnt = 0

    conn = sqlite3.connect(db_path)
    df.to_sql('daily', conn, if_exists='replace', index=False)
    conn.execute("CREATE INDEX IF NOT EXISTS idx_daily_dt ON daily (datetime)")
    if min1_cnt > 0:
        df_m.to_sql('min1', conn, if_exists='replace', index=False)
        conn.execute("CREATE INDEX IF NOT EXISTS idx_min1_dt ON min1 (datetime)")

    # contract_info
    conn.execute("DROP TABLE IF EXISTS contract_info")
    conn.execute("CREATE TABLE contract_info (key TEXT PRIMARY KEY, value TEXT)")
    now = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    info = [
        ('ts_code', tq_code), ('symbol', code), ('exchange', tq_code.split('.')[0]),
        ('name', code), ('daily_count', str(daily_cnt)), ('min1_count', str(min1_cnt)),
        ('daily_start', str(df['datetime'].iloc[0])), ('daily_end', str(df['datetime'].iloc[-1])),
    ]
    if min1_cnt > 0:
        info += [('min1_start', str(df_m['datetime'].iloc[0])), ('min1_end', str(df_m['datetime'].iloc[-1]))]
    conn.executemany("INSERT INTO contract_info VALUES (?,?)", info)
    conn.commit()
    conn.close()

    del df; del df_m; gc.collect()
    return True


# ── 3. 增量更新活跃合约 ───────────────────────

def incremental_update(api):
    """拉取活跃合约的最新分钟线/日线"""
    updated = 0
    min1_added = 0

    for sym, (prefix, sd) in VARIETIES.items():
        dbs = sorted(glob.glob(f'{DATA_DIR}/{sd}/{sym}*.db'))

        for db_path in dbs:
            try:
                conn = sqlite3.connect(db_path)
                c = conn.cursor()
                c.execute("SELECT value FROM contract_info WHERE key='ts_code'")
                r = c.fetchone()
                tq_code = r[0] if r else None
                c.execute("SELECT MAX(datetime) FROM daily")
                dl = c.fetchone()[0]
                c.execute("SELECT MAX(datetime) FROM min1")
                ml = c.fetchone()[0]
                conn.close()
            except:
                continue

            if not tq_code or not dl or not ml:
                continue

            dl_date = str(dl)[:10]
            ml_date = str(ml)[:10]

            # 只更新日线 >= 目标日期（活跃合约）
            target_date = (datetime.now(BJT) - timedelta(days=3)).strftime('%Y-%m-%d')
            if dl_date < target_date:
                continue  # 已退市或长期不活跃

            # 分钟线落后于日线
            if ml_date >= dl_date:
                continue  # 已最新

            name = os.path.basename(db_path).replace('.db', '')
            if CHECK_ONLY:
                print(f"  📥 {name}: min1 {ml_date} → daily {dl_date}")
                updated += 1
                continue

            try:
                start = pd.to_datetime(ml) + timedelta(minutes=1)
                end = pd.to_datetime(dl) + timedelta(days=1)
                df_m = api.get_kline_data_series(tq_code, 60,
                    start_dt=start.to_pydatetime(),
                    end_dt=end.to_pydatetime())
            except:
                continue

            if df_m is None or len(df_m) == 0:
                continue

            df_m = to_bjt(df_m)
            df_m = df_m[df_m['datetime'] > pd.to_datetime(ml)]

            if len(df_m) > 0:
                try:
                    conn = sqlite3.connect(db_path)
                    df_m.to_sql('min1', conn, if_exists='append', index=False)
                    conn.commit()
                    conn.close()
                    min1_added += len(df_m)
                    print(f"  ✅ {name}: +{len(df_m)}分 [{ml_date}→{dl_date}]")
                    updated += 1
                except Exception as e:
                    if 'UNIQUE' not in str(e).upper():
                        print(f"  ❌ {name}: {str(e)[:50]}")
                del df_m; gc.collect()

    return updated, min1_added


# ── main ──────────────────────────────────────

def main():
    from tqsdk import TqApi, TqAuth

    init_sync_log()
    start_time = datetime.now(BJT)
    print(f"=== 每日同步 {start_time.strftime('%Y-%m-%d %H:%M:%S')} ===")
    mode = "检查模式(不写入)" if CHECK_ONLY else "执行模式"
    print(f"模式: {mode}\n")

    log_sync('sync_start', detail=f'每日同步开始 ({mode})')

    api = TqApi(auth=TqAuth(U, P))

    # 1. 快速检查近期合约（仅本地对比，无API调用）
    print("── 1. 检查新合约 ──")
    possible = check_new_contracts_fast()
    # 过滤已知假阳性：品种的某些月份不存在
    real_missing = []
    for code, tq in possible:
        # CZCE品种的FM（偶数月）大多不存在
        sym = code[:2]
        if sym in ('MA','CF','SA','FG'):
            m = int(code[-1] if code[-2].isdigit() else code[-2:])
            # 跳过不常见的月份
            if m not in (1,3,5,7,9,11) and len(code) == 5:
                continue
        real_missing.append((code, tq))

    if real_missing:
        real_missing = real_missing[:10]  # 最多显示10个
        print(f"  ⚠️ 可能缺失 {len(real_missing)} 个近期合约（运行 --scan-new 确认）")
        for code, tq in real_missing[:5]:
            print(f"    {code} ({tq})")
    else:
        print("  近期合约已完整")

    # 2. 增量更新
    print("\n── 2. 增量更新 ──")
    updated, min1_added = incremental_update(api)
    log_sync('incremental_update', detail=f'更新 {updated} 个合约',
             rows=min1_added, status='ok')

    # 3. 总结
    elapsed = (datetime.now(BJT) - start_time).total_seconds()
    summary = f'新合约:{len(real_missing)} 增量:{updated}个(+{min1_added}分) 耗时:{elapsed:.0f}s'
    print(f"\n── 完成: {summary} ──")
    log_sync('sync_complete', detail=summary)

    api.close()

    # 清理 30 天前的旧日志
    try:
        conn = sqlite3.connect(DB_PATH)
        cutoff = (datetime.now(BJT) - timedelta(days=30)).strftime('%Y-%m-%d')
        conn.execute("DELETE FROM sync_log WHERE sync_time < ? AND action != 'sync_start'", (cutoff,))
        conn.commit()
        conn.close()
    except:
        pass


if __name__ == '__main__':
    main()
