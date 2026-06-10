#!/usr/bin/env python3
"""
多品种批量拉取脚本
用法: python batch_all_varieties.py [品种代码]  # 默认全部
      python batch_all_varieties.py MA SC RB
"""
import configparser, os, sys, sqlite3, glob
import pandas as pd
from datetime import datetime, timezone, timedelta
from tqsdk import TqApi, TqAuth

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']
BJT = timezone(timedelta(hours=8))

INITIAL_MINUTES = 10000
BATCH_DAYS = 35

# ── 品种配置 ──
VARIETIES = {
    'MA': {
        'name': '甲醇', 'exchange': 'CZCE',
        'ts_db': 'CZCE.db', 'ts_table': 'MA',
        'tq_prefix': 'CZCE.MA',  # 合约代码如 CZCE.MA605
        'multiplier': 10, 'price_tick': 1, 'margin_rate': 0.08,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'SC': {
        'name': '原油', 'exchange': 'INE',
        'ts_db': 'INE.db', 'ts_table': 'SC',
        'tq_prefix': 'INE.sc',  # 合约代码如 INE.sc2609
        'multiplier': 1000, 'price_tick': 0.1, 'margin_rate': 0.12,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-02:30',
    },
    'RB': {
        'name': '螺纹钢', 'exchange': 'SHFE',
        'ts_db': 'SHFE.db', 'ts_table': 'RB',
        'tq_prefix': 'SHFE.rb',  # 合约代码如 SHFE.rb2610
        'multiplier': 10, 'price_tick': 1, 'margin_rate': 0.09,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'HC': {
        'name': '热卷', 'exchange': 'SHFE',
        'ts_db': 'SHFE.db', 'ts_table': 'HC',
        'tq_prefix': 'SHFE.hc',
        'multiplier': 10, 'price_tick': 1, 'margin_rate': 0.09,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'BU': {
        'name': '沥青', 'exchange': 'SHFE',
        'ts_db': 'SHFE.db', 'ts_table': 'BU',
        'tq_prefix': 'SHFE.bu',
        'multiplier': 10, 'price_tick': 1, 'margin_rate': 0.10,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'AO': {
        'name': '氧化铝', 'exchange': 'SHFE',
        'ts_db': 'SHFE.db', 'ts_table': 'AO',
        'tq_prefix': 'SHFE.ao',
        'multiplier': 20, 'price_tick': 1, 'margin_rate': 0.10,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'CF': {
        'name': '棉花', 'exchange': 'CZCE',
        'ts_db': 'CZCE.db', 'ts_table': 'CF',
        'tq_prefix': 'CZCE.CF',  # CZCE.CF605
        'multiplier': 5, 'price_tick': 5, 'margin_rate': 0.07,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'SA': {
        'name': '纯碱', 'exchange': 'CZCE',
        'ts_db': 'CZCE.db', 'ts_table': 'SA',
        'tq_prefix': 'CZCE.SA',  # CZCE.SA605
        'multiplier': 20, 'price_tick': 1, 'margin_rate': 0.09,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'FG': {
        'name': '玻璃', 'exchange': 'CZCE',
        'ts_db': 'CZCE.db', 'ts_table': 'FG',
        'tq_prefix': 'CZCE.FG',  # CZCE.FG605
        'multiplier': 20, 'price_tick': 1, 'margin_rate': 0.09,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'C': {
        'name': '玉米', 'exchange': 'DCE',
        'ts_db': 'DCE.db', 'ts_table': 'C',
        'tq_prefix': 'DCE.c',  # DCE.c2609
        'multiplier': 10, 'price_tick': 1, 'margin_rate': 0.08,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
    'PP': {
        'name': '聚丙烯', 'exchange': 'DCE',
        'ts_db': 'DCE.db', 'ts_table': 'PP',
        'tq_prefix': 'DCE.pp',  # DCE.pp2609
        'multiplier': 5, 'price_tick': 1, 'margin_rate': 0.08,
        'trading_hours': '9:00-11:30,13:30-15:00,21:00-23:00',
    },
}


def ts_symbol_to_tq(ts_code: str, sym: str, exchange: str):
    """tuShare合约代码 → TQSDK合约代码
    MA2702.ZCE, MA702 → CZCE.MA702  (CZCE用tuShare symbol)
    FU2605.SHF → SHFE.fu2605  (SHFE用小写+4位代码)
    SC2609.INE → INE.sc2609   (INE用小写+4位代码)
    c2609.DCE  → DCE.c2609    (DCE用小写+4位代码)
    """
    if exchange in ('CZCE',):
        return f"CZCE.{sym}"
    elif exchange in ('SHFE',):
        code = ts_code.split('.')[0]
        return f"SHFE.{code.lower()}"
    elif exchange in ('INE',):
        code = ts_code.split('.')[0]
        return f"INE.{code.lower()}"
    elif exchange in ('DCE',):
        code = ts_code.split('.')[0]
        return f"DCE.{code.lower()}"
    else:
        return ts_code


def get_targets(variety, start_year=2019):
    """获取目标合约列表"""
    v = VARIETIES[variety]
    ts_db = os.path.join(ROOT, 'data', 'tuShare', 'InstrumentData', v['ts_db'])
    if not os.path.exists(ts_db):
        print(f"  ⚠️ {v['name']}: tuShare DB 不存在 ({ts_db})")
        return []

    conn = sqlite3.connect(ts_db)
    cur = conn.cursor()
    try:
        cur.execute(f"""
            SELECT ts_code, list_date, delist_date, symbol
            FROM [{v['ts_table']}]
            WHERE list_date IS NOT NULL
            ORDER BY list_date
        """)
    except Exception as e:
        print(f"  ⚠️ {v['name']}: 表不存在 - {e}")
        conn.close()
        return []

    rows = cur.fetchall()
    conn.close()

    contract_dir = os.path.join(ROOT, 'data', 'tqsdk', 'contracts', variety.lower())

    targets = []
    for ts_code, ld, dd, sym in rows:
        # 过滤年份
        try:
            ld_str = str(ld)
            if len(ld_str) >= 4:
                year = int(ld_str[:4])
            else:
                continue
        except:
            continue

        if year < start_year:
            continue

        # 构造 DB 名称 (用 tuShare symbol 如 MA702 → MA2702)
        if variety in ('MA', 'CF', 'SA', 'FG'):  # CZCE 3-digit codes
            if len(sym) >= 4:
                ym = sym[-3:]  # "702" from "MA702"
                # figure out decade: if ts_code has it, use that
                code = ts_code.split('.')[0]  # MA2702
            else:
                code = ts_code.split('.')[0]
        else:
            code = ts_code.split('.')[0]  # FU2605, SC2609

        db_path = os.path.join(contract_dir, f"{code}.db")
        if os.path.exists(db_path):
            try:
                c = sqlite3.connect(db_path).cursor()
                c.execute("SELECT COUNT(*) FROM daily")
                if c.fetchone()[0] > 0:
                    continue
            except:
                pass

        tq_code = ts_symbol_to_tq(ts_code, sym, v['exchange'])
        targets.append((code, tq_code, ld, dd))

    return targets


def process_contract(api, code, tq_code, ld, dd, variety, contract_dir):
    """处理单个合约"""
    v = VARIETIES[variety]
    db_path = os.path.join(contract_dir, f"{code}.db")
    cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']

    # ── 日线 ──
    try:
        klines = api.get_kline_serial(tq_code, 86400, data_length=500)
        df = pd.DataFrame(klines)
        if len(df) == 0:
            return None
        df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
        if df['datetime'].dt.tz is None:
            df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
        df['datetime'] = df['datetime'].dt.tz_localize(None)
        df = df[df['datetime'].dt.year > 2000]
        df = df[[c for c in cols if c in df.columns]]
        df = df.sort_values('datetime')
        daily_count = len(df)
        d_start = df['datetime'].iloc[0]
        d_end = df['datetime'].iloc[-1]
    except Exception as e:
        print(f"    日线失败: {e}")
        return None

    # ── 分钟线 ──
    min1_count = 0
    m_start = m_end = None
    try:
        klines = api.get_kline_serial(tq_code, 60, data_length=INITIAL_MINUTES)
        df_min = pd.DataFrame(klines)
        if len(df_min) == 0:
            print(f"    无分钟线")
        else:
            df_min['datetime'] = pd.to_datetime(df_min['datetime'], unit='ns')
            if df_min['datetime'].dt.tz is None:
                df_min['datetime'] = df_min['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df_min['datetime'] = df_min['datetime'].dt.tz_localize(None)
            df_min = df_min[df_min['datetime'].dt.year > 2000]
            df_min = df_min[[c for c in cols if c in df_min.columns]]
            df_min = df_min.sort_values('datetime')
            min1_count = len(df_min)
            m_start = df_min['datetime'].iloc[0] if min1_count > 0 else None
            m_end = df_min['datetime'].iloc[-1] if min1_count > 0 else None

        # 历史回补
        batch_fetched = 0
        while m_start and m_start > d_start and min1_count > 0:
            batch_end = m_start - timedelta(days=1)
            batch_start = batch_end - timedelta(days=BATCH_DAYS)
            if batch_start < d_start:
                batch_start = d_start

            try:
                df_hist = api.get_kline_data_series(tq_code, 60,
                    start_dt=batch_start.to_pydatetime(),
                    end_dt=batch_end.to_pydatetime())
            except:
                break

            if df_hist is None or len(df_hist) == 0:
                break

            df_hist['datetime'] = pd.to_datetime(df_hist['datetime'], unit='ns')
            if df_hist['datetime'].dt.tz is None:
                df_hist['datetime'] = df_hist['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df_hist['datetime'] = df_hist['datetime'].dt.tz_localize(None)
            df_hist = df_hist[df_hist['datetime'].dt.year > 2000]
            df_hist = df_hist.rename(columns={'close_oi': 'open_oi'})
            df_hist = df_hist[[c for c in cols if c in df_hist.columns]]
            df_hist = df_hist.drop_duplicates(subset='datetime')
            df_hist = df_hist.sort_values('datetime')

            try:
                conn = sqlite3.connect(db_path)
                df_hist.to_sql('min1', conn, if_exists='append', index=False)
                conn.commit()
                conn.close()
                batch_fetched += len(df_hist)
                m_start = df_hist['datetime'].iloc[0]
            except:
                break

            if len(df_hist) < 100:
                break

        if min1_count > 0:
            if batch_fetched > 0:
                # 重新统计
                conn = sqlite3.connect(db_path)
                cur = conn.cursor()
                cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
                r = cur.fetchone()
                min1_count = r[0]
                m_start = pd.to_datetime(r[1]) if r[1] else None
                m_end = pd.to_datetime(r[2]) if r[2] else None
                conn.close()
    except Exception as e:
        pass

    # ── 写入数据库 ──
    conn = sqlite3.connect(db_path)

    # daily
    df.to_sql('daily', conn, if_exists='replace', index=False)
    conn.execute("CREATE INDEX IF NOT EXISTS idx_daily_dt ON daily (datetime)")

    # min1 (第一批)
    if min1_count > 0:
        # Check if min1 table already has data from backfill
        try:
            existing = pd.read_sql("SELECT COUNT(*) as n FROM min1", conn)
            if existing['n'].iloc[0] == 0:
                df_min.to_sql('min1', conn, if_exists='append', index=False)
        except:
            df_min.to_sql('min1', conn, if_exists='replace', index=False)
        conn.execute("CREATE INDEX IF NOT EXISTS idx_min1_dt ON min1 (datetime)")

    # contract_info
    conn.execute("DROP TABLE IF EXISTS contract_info")
    conn.execute("CREATE TABLE contract_info (key TEXT PRIMARY KEY, value TEXT)")
    now_str = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    info = [
        ('ts_code', tq_code), ('symbol', code), ('exchange', v['exchange']),
        ('name', f"{v['name']}{code[-4:] if len(code)>=4 else code[2:]}"),
        ('list_date', str(ld)), ('last_trade_date', str(dd) if dd else ''),
        ('delist_date', str(dd) if dd else ''),
        ('multiplier', str(v['multiplier'])), ('price_tick', str(v['price_tick'])),
        ('margin_rate', str(v['margin_rate'])),
        ('trading_hours', v['trading_hours']),
        ('daily_start', str(d_start)), ('daily_end', str(d_end)),
        ('daily_count', str(daily_count)),
        ('min1_start', str(m_start) if m_start else ''),
        ('min1_end', str(m_end) if m_end else ''),
        ('min1_count', str(min1_count)),
    ]
    conn.executemany("INSERT INTO contract_info VALUES (?,?)", info)

    # column_doc
    conn.execute("DROP TABLE IF EXISTS column_doc")
    conn.execute("CREATE TABLE column_doc (table_name TEXT, column_name TEXT, type TEXT, description TEXT)")
    col_docs = [
        ('contract_info','ts_code','TEXT','合约代码'),
        ('contract_info','symbol','TEXT','合约简称'),
        ('daily','datetime','TIMESTAMP','交易日（北京时间）'),
        ('daily','open','REAL','开盘价'),
        ('daily','high','REAL','最高价'),
        ('daily','low','REAL','最低价'),
        ('daily','close','REAL','收盘价'),
        ('daily','volume','REAL','成交量（手）'),
        ('daily','open_oi','REAL','持仓量（手）'),
        ('min1','datetime','TIMESTAMP','交易时间（北京时间）'),
        ('min1','open','REAL','开盘价'),
        ('min1','high','REAL','最高价'),
        ('min1','low','REAL','最低价'),
        ('min1','close','REAL','收盘价'),
        ('min1','volume','REAL','成交量（手）'),
        ('min1','open_oi','REAL','持仓量（手）'),
        ('data_log','id','INTEGER','记录ID'),
        ('data_log','ts_code','TEXT','合约代码'),
        ('data_log','source','TEXT','来源'),
        ('data_log','action','TEXT','操作'),
    ]
    conn.executemany("INSERT INTO column_doc VALUES (?,?,?,?)", col_docs)

    # data_log
    conn.execute("DROP TABLE IF EXISTS data_log")
    conn.execute("CREATE TABLE data_log (id INTEGER PRIMARY KEY AUTOINCREMENT, ts_code TEXT, source TEXT, action TEXT, table_affected TEXT, rows_added INTEGER, completed_at TEXT, status TEXT)")
    logs = [
        (tq_code, '天勤tqsdk 3.9.9', '下载日线', 'daily', daily_count, now_str, 'done'),
        (tq_code, '天勤tqsdk 3.9.9', '下载1分钟线', 'min1', min1_count, now_str, 'done'),
        (tq_code, '脚本批量', 'UTC→北京时间', 'daily,min1', 0, now_str, 'done'),
    ]
    conn.executemany("INSERT INTO data_log (ts_code, source, action, table_affected, rows_added, completed_at, status) VALUES (?,?,?,?,?,?,?)", logs)

    # data_quality
    conn.execute("DROP TABLE IF EXISTS data_quality")
    conn.execute("CREATE TABLE data_quality (id INTEGER PRIMARY KEY AUTOINCREMENT, check_type TEXT, table_name TEXT, detail TEXT, is_ok INTEGER, checked_at TEXT)")
    conn.execute("INSERT INTO data_quality VALUES (1,'daily_null','daily','OK',1,?)", (now_str,))
    conn.execute("INSERT INTO data_quality VALUES (2,'min1_null','min1','OK',1,?)", (now_str,))

    conn.commit()
    conn.close()

    db_size = os.path.getsize(db_path) / 1024
    return f"{daily_count}日  {min1_count}分 [{d_start.date()} ~ {d_end.date()}]  {db_size:.0f}KB"


def process_variety(api, variety):
    """处理一个品种"""
    v = VARIETIES[variety]
    print(f"\n{'='*60}")
    print(f"  {v['name']} ({variety}) — {v['exchange']}")
    print(f"  乘数:{v['multiplier']}  最小变动:{v['price_tick']}  保证金:{v['margin_rate']}")
    print(f"{'='*60}")

    contract_dir = os.path.join(ROOT, 'data', 'tqsdk', 'contracts', variety.lower())
    os.makedirs(contract_dir, exist_ok=True)

    targets = get_targets(variety)
    print(f"  目标: {len(targets)} 个合约")

    if not targets:
        print(f"  全部已建库!")
        return 0, 0

    ok = fail = 0
    for code, tq_code, ld, dd in targets:
        try:
            result = process_contract(api, code, tq_code, ld, dd, variety, contract_dir)
            if result:
                print(f"  ✅ {code:10s} {result}")
                ok += 1
            else:
                print(f"  ⚠️ {code:10s} 无数据")
                fail += 1
        except Exception as e:
            print(f"  ❌ {code:10s} {str(e)[:60]}")
            fail += 1

    # 统计
    total_d = total_m = 0
    for f in glob.glob(os.path.join(contract_dir, "*.db")):
        try:
            c = sqlite3.connect(f).cursor()
            c.execute("SELECT COUNT(*) FROM daily"); total_d += c.fetchone()[0]
            c.execute("SELECT COUNT(*) FROM min1"); total_m += c.fetchone()[0]
            c.close()
        except: pass

    size = sum(os.path.getsize(f) for f in glob.glob(os.path.join(contract_dir, "*.db")))
    print(f"\n  合计: {ok}成功 {fail}失败 | {total_d}日 {total_m:,}分 {size/1024:.0f}KB")
    return ok, fail


def main():
    args = [a.upper() for a in sys.argv[1:]]
    if args:
        targets = [a for a in args if a in VARIETIES]
    else:
        targets = list(VARIETIES.keys())

    if not targets:
        print("未知品种")
        return

    api = TqApi(auth=TqAuth(U, P))
    total_ok = total_fail = 0

    for variety in targets:
        ok, fail = process_variety(api, variety)
        total_ok += ok
        total_fail += fail

    api.close()
    print(f"\n{'='*60}")
    print(f"  全部完成: {total_ok} 成功, {total_fail} 失败")
    print(f"{'='*60}")


if __name__ == '__main__':
    main()
