#!/usr/bin/env python3
"""
增量更新 — 补齐缺失的最新分钟线和日线
用法: python incremental_update.py [--dry-run]
"""
import configparser, os, sys, sqlite3, glob, gc, time
import pandas as pd
from datetime import datetime, timezone, timedelta

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
CLIENT_DIR = os.path.join(ROOT, 'client')
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']
BJT = timezone(timedelta(hours=8))

DATA_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts')

VARIETY_PREFIX = {
    'FU': 'SHFE.fu', 'MA': 'CZCE.MA', 'SC': 'INE.sc', 'RB': 'SHFE.rb',
    'HC': 'SHFE.hc', 'BU': 'SHFE.bu', 'AO': 'SHFE.ao', 'CF': 'CZCE.CF',
    'SA': 'CZCE.SA', 'FG': 'CZCE.FG', 'C': 'DCE.c', 'PP': 'DCE.pp',
}

MISSING_DATE = datetime.now(BJT).strftime('%Y-%m-%d')  # 今天日期，动态计算
PP_SKIP = True  # 跳过 PP 品种
DRY_RUN = '--dry-run' in sys.argv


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


def find_stale(api, variety):
    """找出需要增量的活跃合约 (min1 最新 < 日线最新，且最近有交易)"""
    v_upper = variety.upper()
    vdir = os.path.join(DATA_DIR, v_upper.lower())
    dbs = sorted(glob.glob(os.path.join(vdir, "*.db")))

    targets = []
    target_date = pd.to_datetime(MISSING_DATE)

    for db_path in dbs:
        conn = sqlite3.connect(db_path)
        c = conn.cursor()

        c.execute("SELECT value FROM contract_info WHERE key='ts_code'")
        r = c.fetchone()
        tq_code = r[0] if r else None
        if not tq_code: conn.close(); continue

        # 读 min1 和 daily 最新日期
        try:
            c.execute("SELECT MAX(datetime) FROM min1")
            ml = c.fetchone()[0]
            c.execute("SELECT MAX(datetime) FROM daily")
            dl = c.fetchone()[0]
        except:
            conn.close(); continue

        conn.close()

        if not ml or not dl:
            continue

        # 只更新活跃合约：日线最新日期 >= MISSING_DATE - 7天（容错）
        dl_cutoff = (pd.to_datetime(MISSING_DATE) - timedelta(days=7)).strftime('%Y-%m-%d')
        if str(dl)[:10] < dl_cutoff:
            continue  # 早已退市，跳过

        name = os.path.basename(db_path).replace('.db', '')
        needs = []

        # 检查日线是否落后（daily latest < MISSING_DATE）
        if str(dl)[:10] < MISSING_DATE:
            needs.append('daily')

        # 检查分钟线是否落后于日线最新
        if str(ml)[:10] < str(dl)[:10]:
            if 'min1' not in needs:
                needs.append('min1')

        # 日线需要更新时，分钟线也需要更新（补齐到日线最后一天）
        if 'daily' in needs and 'min1' not in needs:
            needs.append('min1')

        if needs:
            targets.append((name, db_path, tq_code, needs, str(ml)[:10], str(dl)[:10]))

    return targets


def update_contract(api, name, db_path, tq_code, needs):
    """增量更新单个合约"""
    conn = sqlite3.connect(db_path)
    c = conn.cursor()

    # 获取现有数据最新日期
    c.execute("SELECT MAX(datetime) FROM daily")
    d_latest = c.fetchone()[0]
    try:
        c.execute("SELECT MAX(datetime) FROM min1")
        m_latest = c.fetchone()[0]
    except:
        m_latest = None
    conn.close()

    cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
    added = {'min1': 0, 'daily': 0}

    # ── 分钟线增量 ──
    if 'min1' in needs and m_latest:
        start = pd.to_datetime(m_latest) + timedelta(minutes=1)
        end = pd.to_datetime(d_latest) + timedelta(days=1)  # 拉到日线最后一天之后

        try:
            df_min = api.get_kline_data_series(tq_code, 60,
                start_dt=start.to_pydatetime(),
                end_dt=end.to_pydatetime())
        except:
            df_min = None

        if df_min is not None and len(df_min) > 0:
            df_min = to_bjt(df_min)
            df_min = df_min[df_min['datetime'] > pd.to_datetime(m_latest)]

            if len(df_min) > 0 and not DRY_RUN:
                try:
                    conn = sqlite3.connect(db_path)
                    df_min.to_sql('min1', conn, if_exists='append', index=False)
                    conn.commit()
                    conn.close()
                except Exception as e:
                    if 'UNIQUE' not in str(e).upper():
                        print(f"      DB错误: {str(e)[:50]}")
            added['min1'] = len(df_min)
            del df_min; gc.collect()

    # ── 日线增量 ──
    if 'daily' in needs and d_latest:
        start = pd.to_datetime(d_latest) + timedelta(days=1)
        end = datetime.now(BJT)

        try:
            df_daily = api.get_kline_data_series(tq_code, 86400,
                start_dt=start.to_pydatetime(),
                end_dt=end)
        except:
            df_daily = None

        if df_daily is not None and len(df_daily) > 0:
            df_daily = to_bjt(df_daily)
            df_daily = df_daily[df_daily['datetime'] > pd.to_datetime(d_latest)]

            if len(df_daily) > 0 and not DRY_RUN:
                try:
                    conn = sqlite3.connect(db_path)
                    df_daily.to_sql('daily', conn, if_exists='append', index=False)
                    conn.commit()
                    conn.close()
                except Exception as e:
                    if 'UNIQUE' not in str(e).upper():
                        print(f"      DB错误: {str(e)[:50]}")
            added['daily'] = len(df_daily)
            del df_daily; gc.collect()

    return added


def main():
    from tqsdk import TqApi, TqAuth

    if DRY_RUN:
        print("🔍 干跑模式 — 只检查不写入\n")

    print(f"增量更新目标日期: {MISSING_DATE}")
    print(f"开始时间: {datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')}\n")

    api = TqApi(auth=TqAuth(U, P))

    varieties = ['FU','MA','SC','RB','HC','BU','AO','CF','SA','FG','C']  # PP skipped
    grand_min1 = grand_daily = 0

    for v in varieties:
        targets = find_stale(api, v)
        if not targets:
            continue

        print(f"{v}: {len(targets)} 个合约需要更新")
        v_min1 = v_daily = 0
        for name, db_path, tq_code, needs, ml, dl in targets:
            print(f"  {name}: min1={ml} daily={dl} → {'+'.join(needs)}", end="", flush=True)
            added = update_contract(api, name, db_path, tq_code, needs)
            if DRY_RUN:
                print(f" [DRY RUN]")
            else:
                parts = []
                if added['min1'] > 0: parts.append(f"+{added['min1']}分")
                if added['daily'] > 0: parts.append(f"+{added['daily']}日")
                print(f" → {', '.join(parts) if parts else '无新数据'}")
            v_min1 += added['min1']
            v_daily += added['daily']

        if v_min1 + v_daily > 0:
            print(f"  合计: +{v_min1}分 +{v_daily}日\n")
        grand_min1 += v_min1
        grand_daily += v_daily

    api.close()
    print(f"\n总计: +{grand_min1} 分钟线 +{grand_daily} 日线")
    if DRY_RUN:
        print("(干跑模式，未实际写入)")
    print(f"结束时间: {datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')}")


if __name__ == '__main__':
    main()
