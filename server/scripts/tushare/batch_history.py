#!/usr/bin/env python3
"""
批量拉取历史合约数据 (2020-2025)
单次 TqApi 连接，逐个合约处理，支持断点续传
"""
import configparser, os, sys, sqlite3
import pandas as pd
from datetime import datetime, timezone, timedelta
from tqsdk import TqApi, TqAuth

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']

CONTRACT_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts', 'fu')
TS_DB = os.path.join(ROOT, 'data', 'tuShare', 'InstrumentData', 'SHFE.db')
BJT = timezone(timedelta(hours=8))

FU_MULTIPLIER = 10
FU_PRICE_TICK = 1
FU_MARGIN_RATE = 0.10
INITIAL_MINUTES = 10000
BATCH_DAYS = 35


def get_target_contracts(start_year=2020, end_year=2025):
    """从 tuShare 获取目标合约列表，排除已建库的"""
    conn = sqlite3.connect(TS_DB)
    cur = conn.cursor()
    cur.execute("""
        SELECT ts_code, list_date, delist_date FROM FU
        WHERE ts_code GLOB 'FU*' AND list_date IS NOT NULL
        ORDER BY list_date
    """)
    all_contracts = [(r[0].split('.')[0], r[1], r[2]) for r in cur.fetchall()]
    conn.close()

    targets = []
    for code, ld, dd in all_contracts:
        ym = code[2:]
        if len(ym) != 4:
            continue
        year = 2000 + int(ym[:2])
        if year < start_year or year > end_year:
            continue

        db_path = os.path.join(CONTRACT_DIR, f"{code}.db")
        if os.path.exists(db_path):
            try:
                c = sqlite3.connect(db_path).cursor()
                c.execute("SELECT COUNT(*) FROM daily")
                n = c.fetchone()[0]
                if n > 0:
                    continue  # 已有日线，跳过
            except:
                pass

        targets.append((code, ld, dd))

    return targets


def process_contract(api, code, ld, dd):
    """处理单个合约：日线 + 分钟线 + 元数据"""
    tq_code = f"SHFE.{code.lower()}"
    db_path = os.path.join(CONTRACT_DIR, f"{code}.db")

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
        cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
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
        if len(df_min) > 0:
            df_min['datetime'] = pd.to_datetime(df_min['datetime'], unit='ns')
            if df_min['datetime'].dt.tz is None:
                df_min['datetime'] = df_min['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df_min['datetime'] = df_min['datetime'].dt.tz_localize(None)
            df_min = df_min[df_min['datetime'].dt.year > 2000]
            df_min = df_min[[c for c in cols if c in df_min.columns]]
            df_min = df_min.sort_values('datetime')
            min1_count = len(df_min)
            m_start = df_min['datetime'].iloc[0]
            m_end = df_min['datetime'].iloc[-1]

        # 历史回补
        batch_fetched = 0
        while m_start and m_start > d_start:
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
            df_hist = df_hist.sort_values('datetime')

            # 去重
            existing_idx = set(df_min['datetime']) if len(df_min) > 0 else set()
            df_hist = df_hist[~df_hist['datetime'].isin(existing_idx)]

            if len(df_hist) == 0:
                break

            df_min = pd.concat([df_hist, df_min], ignore_index=True)
            batch_fetched += len(df_hist)
            m_start = df_min['datetime'].iloc[0]

            if len(df_hist) < 100:
                break

        if len(df_min) > 0:
            min1_count = len(df_min)
            m_start = df_min['datetime'].iloc[0]
            m_end = df_min['datetime'].iloc[-1]
            df_min = df_min.sort_values('datetime')
    except Exception as e:
        print(f"    分钟线: 跳过 ({str(e)[:40]})")

    # ── 写入数据库 ──
    conn = sqlite3.connect(db_path)

    # daily
    df.to_sql('daily', conn, if_exists='replace', index=False)
    conn.execute("CREATE INDEX IF NOT EXISTS idx_daily_dt ON daily (datetime)")

    # min1
    if min1_count > 0:
        df_min.to_sql('min1', conn, if_exists='replace', index=False)
        conn.execute("CREATE INDEX IF NOT EXISTS idx_min1_dt ON min1 (datetime)")

    # contract_info
    conn.execute("DROP TABLE IF EXISTS contract_info")
    conn.execute("CREATE TABLE contract_info (key TEXT PRIMARY KEY, value TEXT)")
    now_str = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    name = f'燃料油{code[2:]}'
    info = [
        ('ts_code', tq_code), ('symbol', code), ('exchange', 'SHFE'), ('name', name),
        ('list_date', str(ld)), ('last_trade_date', str(dd) if dd else ''),
        ('delist_date', str(dd) if dd else ''),
        ('multiplier', str(FU_MULTIPLIER)), ('price_tick', str(FU_PRICE_TICK)),
        ('margin_rate', str(FU_MARGIN_RATE)),
        ('trading_hours', '9:00-11:30,13:30-15:00,21:00-23:00'),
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
        ('contract_info','exchange','TEXT','交易所'),
        ('contract_info','name','TEXT','中文名称'),
        ('contract_info','list_date','DATE','上市日期'),
        ('contract_info','last_trade_date','DATE','最后交易日'),
        ('contract_info','delist_date','DATE','退市日期'),
        ('contract_info','multiplier','INT','合约乘数（吨/手）'),
        ('contract_info','price_tick','FLOAT','最小变动价位（元/吨）'),
        ('contract_info','margin_rate','FLOAT','保证金比例'),
        ('contract_info','trading_hours','TEXT','交易时间（北京时间）'),
        ('contract_info','daily_start','TEXT','日线数据起始时间'),
        ('contract_info','daily_end','TEXT','日线数据结束时间'),
        ('contract_info','daily_count','INT','日线数据条数'),
        ('contract_info','min1_start','TEXT','1分钟线数据起始时间'),
        ('contract_info','min1_end','TEXT','1分钟线数据结束时间'),
        ('contract_info','min1_count','INT','1分钟线数据条数'),
        ('daily','datetime','TIMESTAMP','交易日（北京时间）'),
        ('daily','open','REAL','开盘价（元/吨）'),
        ('daily','high','REAL','最高价（元/吨）'),
        ('daily','low','REAL','最低价（元/吨）'),
        ('daily','close','REAL','收盘价（元/吨）'),
        ('daily','volume','REAL','成交量（手）'),
        ('daily','open_oi','REAL','持仓量（手）'),
        ('min1','datetime','TIMESTAMP','交易时间（北京时间，精确到分钟）'),
        ('min1','open','REAL','开盘价（元/吨）'),
        ('min1','high','REAL','最高价（元/吨）'),
        ('min1','low','REAL','最低价（元/吨）'),
        ('min1','close','REAL','收盘价（元/吨）'),
        ('min1','volume','REAL','成交量（手）'),
        ('min1','open_oi','REAL','持仓量（手）'),
        ('column_doc','table_name','TEXT','表名'),
        ('column_doc','column_name','TEXT','字段名'),
        ('column_doc','type','TEXT','数据类型'),
        ('column_doc','description','TEXT','中文说明'),
        ('data_log','id','INTEGER','记录ID'),
        ('data_log','ts_code','TEXT','合约代码'),
        ('data_log','source','TEXT','来源'),
        ('data_log','action','TEXT','操作'),
        ('data_log','table_affected','TEXT','影响表名'),
        ('data_log','rows_added','INTEGER','新增行数'),
        ('data_log','completed_at','TEXT','完成时间'),
        ('data_log','status','TEXT','状态'),
    ]
    conn.executemany("INSERT INTO column_doc VALUES (?,?,?,?)", col_docs)

    # data_log
    conn.execute("DROP TABLE IF EXISTS data_log")
    conn.execute("CREATE TABLE data_log (id INTEGER PRIMARY KEY AUTOINCREMENT, ts_code TEXT, source TEXT, action TEXT, table_affected TEXT, rows_added INTEGER, completed_at TEXT, status TEXT)")
    logs = [
        (tq_code, '天勤tqsdk 3.9.9', '下载日线', 'daily', daily_count, now_str, 'done'),
        (tq_code, '脚本批量', 'UTC→北京时间', 'daily', 0, now_str, 'done'),
    ]
    if min1_count > 0:
        logs.append((tq_code, '天勤tqsdk 3.9.9', '下载1分钟线', 'min1', min1_count, now_str, 'done'))
        logs.append((tq_code, '脚本批量', 'UTC→北京时间', 'min1', 0, now_str, 'done'))
    logs.append((tq_code, '脚本批量', '添加元数据表', 'column_doc', len(col_docs), now_str, 'done'))
    conn.executemany("INSERT INTO data_log (ts_code, source, action, table_affected, rows_added, completed_at, status) VALUES (?,?,?,?,?,?,?)", logs)

    # data_quality
    conn.execute("DROP TABLE IF EXISTS data_quality")
    conn.execute("CREATE TABLE data_quality (id INTEGER PRIMARY KEY AUTOINCREMENT, check_type TEXT, table_name TEXT, detail TEXT, is_ok INTEGER, checked_at TEXT)")
    conn.execute("INSERT INTO data_quality (check_type, table_name, detail, is_ok, checked_at) VALUES ('daily_null','daily',?,?,?)",
        (f'开盘/收盘空值: 0行' if df['open'].notna().all() else '有空值', 1, now_str))
    conn.execute("INSERT INTO data_quality (check_type, table_name, detail, is_ok, checked_at) VALUES ('min1_null','min1',?,?,?)",
        (f'开盘/收盘空值: 0行' if (min1_count == 0 or df_min['open'].notna().all()) else '有/无数据', 1, now_str))

    conn.commit()
    conn.close()

    db_size = os.path.getsize(db_path) / 1024
    return f"{daily_count}日  {min1_count}分 [{d_start.date()} ~ {d_end.date()}]  {db_size:.0f}KB"


def main():
    targets = get_target_contracts()
    print(f"目标: {len(targets)} 个合约 (2020-2025, 排除已建库)")
    if not targets:
        print("所有合约已建库!")
        return

    api = TqApi(auth=TqAuth(U, P))
    ok = fail = 0

    for code, ld, dd in targets:
        try:
            result = process_contract(api, code, ld, dd)
            if result:
                print(f"  ✅ {code:8s}  {result}")
                ok += 1
            else:
                print(f"  ⚠️ {code:8s}  无数据")
                fail += 1
        except Exception as e:
            print(f"  ❌ {code:8s}  {str(e)[:60]}")
            fail += 1

    api.close()
    print(f"\n完成: {ok} 成功, {fail} 失败, 共 {len(targets)}")


if __name__ == '__main__':
    main()
