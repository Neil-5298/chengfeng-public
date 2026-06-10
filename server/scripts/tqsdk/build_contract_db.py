#!/usr/bin/env python3
"""
单合约建库脚本 —— 参照 FU2605.db 格式
用法: python build_contract_db.py FU2609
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

# ── 燃料油固定参数 ──
FU_MULTIPLIER = 10      # 10吨/手
FU_PRICE_TICK = 1       # 1元/吨
FU_MARGIN_RATE = 0.10   # 10%

INITIAL_MINUTES = 10000  # 初始化分钟线 (get_kline_serial 上限)
BATCH_DAYS = 35          # 历史回补每批天数


def get_contract_meta(symbol_code: str) -> dict:
    """从 tuShare 获取合约元数据"""
    # symbol_code 如 "FU2609"
    ts_code = f"{symbol_code}.SHF"
    conn = sqlite3.connect(TS_DB)
    cur = conn.cursor()
    cur.execute("SELECT * FROM FU WHERE ts_code=?", (ts_code,))
    row = cur.fetchone()
    conn.close()
    if not row:
        # tuShare 数据太旧，构造默认元数据 (后续用实际数据更新)
        ym = symbol_code[2:]  # 如 "2705"
        year = 2000 + int(ym[:2])
        month = int(ym[2:])
        return {
            'ts_code': ts_code,
            'symbol': symbol_code,
            'exchange': 'SHFE',
            'name': f'燃料油{ym}',
            'list_date': f'{year-1}{month:02d}01',  # 预估：上市约在交割前一年
            'delist_date': None,
            'multiplier': None,
            'trade_unit': '吨',
            'trade_time_desc': '9:00-11:30,13:30-15:00,21:00-23:00',
        }
    cols = [d[0] for d in cur.description]
    return dict(zip(cols, row))


def build_contract_db(symbol_code: str):
    """为单个合约建库"""
    tq_code = f"SHFE.{symbol_code.lower()}"  # SHFE.fu2609
    csv_name = tq_code.replace('.', '_')      # SHFE_fu2609
    csv_path = os.path.join(CONTRACT_DIR, f"{csv_name}.csv")
    db_path = os.path.join(CONTRACT_DIR, f"{symbol_code}.db")
    meta = get_contract_meta(symbol_code)

    print(f"\n{'='*60}")
    print(f"  合约: {symbol_code} | {meta['name']} | {tq_code}")
    print(f"  上市: {meta['list_date']}  退市: {meta['delist_date']}")
    print(f"{'='*60}")

    # ── Step 0: 检查已有状态 ──
    has_daily = has_min1 = False
    if os.path.exists(db_path):
        try:
            conn = sqlite3.connect(db_path)
            for t, flag in [('daily', 'has_daily'), ('min1', 'has_min1')]:
                try:
                    n = conn.execute(f"SELECT COUNT(*) FROM {t}").fetchone()[0]
                    if n > 0:
                        locals()[flag] = True
                except:
                    pass
            conn.close()
        except:
            pass

    print(f"  已有: daily={'✅' if has_daily else '❌'}  min1={'✅' if has_min1 else '❌'}")

    # ═════════════════════════════════════
    # Step 1: 日线 CSV → SQLite daily 表
    # ═════════════════════════════════════
    if not has_daily and os.path.exists(csv_path):
        print(f"\n  [1/3] 导入日线...")
        df = pd.read_csv(csv_path)  # 不含 index_col，datetime 是列
        df['datetime'] = pd.to_datetime(df['datetime'])

        # UTC → 北京时间
        if df['datetime'].dt.tz is None:
            df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
        else:
            df['datetime'] = df['datetime'].dt.tz_convert(BJT)

        # 去时区信息，存为 naive datetime (北京时间)
        df['datetime'] = df['datetime'].dt.tz_localize(None)
        df = df.sort_values('datetime')

        cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
        df = df[[c for c in cols if c in df.columns]]
        daily_count = len(df)

        conn = sqlite3.connect(db_path)
        df.to_sql('daily', conn, if_exists='replace', index=False)
        conn.execute("CREATE INDEX IF NOT EXISTS idx_daily_dt ON daily (datetime)")
        conn.commit()

        d_start, d_end = df['datetime'].iloc[0], df['datetime'].iloc[-1]
        print(f"    daily: {daily_count} 根  [{d_start} ~ {d_end}]")
    elif has_daily:
        conn = sqlite3.connect(db_path)
        cur = conn.cursor()
        cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM daily")
        r = cur.fetchone()
        daily_count, d_start, d_end = r
        print(f"    daily: 跳过 (已有 {daily_count} 根)")
    else:
        print(f"    ⚠️ CSV 不存在: {csv_path}")
        print(f"    尝试从天勤下载日线...")
        api = TqApi(auth=TqAuth(U, P))
        try:
            klines = api.get_kline_serial(tq_code, 86400, data_length=500)
            df = pd.DataFrame(klines)
            df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
            if df['datetime'].dt.tz is None:
                df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df['datetime'] = df['datetime'].dt.tz_localize(None)
            df = df[df['datetime'].dt.year > 2000]
            cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
            df = df[[c for c in cols if c in df.columns]]
            df = df.sort_values('datetime')
            daily_count = len(df)
            d_start, d_end = df['datetime'].iloc[0], df['datetime'].iloc[-1]

            conn = sqlite3.connect(db_path)
            df.to_sql('daily', conn, if_exists='replace', index=False)
            conn.execute("CREATE INDEX IF NOT EXISTS idx_daily_dt ON daily (datetime)")
            conn.commit()
            print(f"    daily: {daily_count} 根  [{d_start} ~ {d_end}] (天勤直接下载)")
        except Exception as e:
            print(f"    ❌ 日线下载失败: {e}")
            api.close()
            return
        api.close()

    conn.close()

    # ═════════════════════════════════════
    # Step 2: 分钟线下载 (分批拉取全部历史)
    # ═════════════════════════════════════
    min1_count = 0
    m_start = m_end = None

    # 获取日线最早时间作为回补目标
    conn = sqlite3.connect(db_path)
    cur = conn.cursor()
    cur.execute("SELECT MIN(datetime) FROM daily")
    daily_start = pd.to_datetime(cur.fetchone()[0])
    conn.close()

    if not has_min1:
        print(f"\n  [2/3] 下载 1 分钟线...")
        api = TqApi(auth=TqAuth(U, P))

        # 阶段 A: 拉取最近 INITIAL_MINUTES 根
        print(f"    [A] 拉取最近 {INITIAL_MINUTES} 根...")
        try:
            klines = api.get_kline_serial(tq_code, 60, data_length=INITIAL_MINUTES)
            df = pd.DataFrame(klines)
            if len(df) == 0:
                print("    ⚠️ 天勤返回空，该合约可能无分钟线数据")
            else:
                df['datetime'] = pd.to_datetime(df['datetime'], unit='ns')
                if df['datetime'].dt.tz is None:
                    df['datetime'] = df['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
                df['datetime'] = df['datetime'].dt.tz_localize(None)
                df = df[df['datetime'].dt.year > 2000]
                cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
                df = df[[c for c in cols if c in df.columns]]
                df = df.sort_values('datetime')
                min1_count = len(df)
                m_start, m_end = df['datetime'].iloc[0], df['datetime'].iloc[-1]

                conn = sqlite3.connect(db_path)
                df.to_sql('min1', conn, if_exists='replace', index=False)
                conn.execute("CREATE INDEX IF NOT EXISTS idx_min1_dt ON min1 (datetime)")
                conn.commit()
                conn.close()
                print(f"    min1 (初始): {min1_count} 根  [{m_start} ~ {m_end}]")
        except Exception as e:
            print(f"    ⚠️ 分钟线下载失败: {e}")
            api.close()
            return

        # 阶段 B: 历史回补 (逐月往前拉)
        print(f"    [B] 历史回补 (目标: 追溯到 {daily_start.date()})...")
        batch_fetched = 0
        while m_start and m_start > daily_start:
            batch_end = m_start - timedelta(days=1)
            batch_start = batch_end - timedelta(days=BATCH_DAYS)
            if batch_start < daily_start:
                batch_start = daily_start

            try:
                df_hist = api.get_kline_data_series(tq_code, 60,
                    start_dt=batch_start.to_pydatetime(),
                    end_dt=batch_end.to_pydatetime())
            except Exception as e:
                print(f"      ⚠️ {batch_start.date()}~{batch_end.date()}: {e}")
                break

            if df_hist is None or len(df_hist) == 0:
                print(f"      ⚠️ {batch_start.date()}~{batch_end.date()}: 无数据，回补终止")
                break

            # 标准化列 (get_kline_data_series 返回 close_oi)
            df_hist['datetime'] = pd.to_datetime(df_hist['datetime'], unit='ns')
            if df_hist['datetime'].dt.tz is None:
                df_hist['datetime'] = df_hist['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df_hist['datetime'] = df_hist['datetime'].dt.tz_localize(None)
            df_hist = df_hist[df_hist['datetime'].dt.year > 2000]

            # 统一列名
            col_map = {'close_oi': 'open_oi'}
            df_hist = df_hist.rename(columns=col_map)
            cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']
            df_hist = df_hist[[c for c in cols if c in df_hist.columns]]
            df_hist = df_hist.sort_values('datetime')

            # 去重追加
            conn = sqlite3.connect(db_path)
            existing = pd.read_sql("SELECT datetime FROM min1", conn, index_col='datetime')
            conn.close()
            df_hist = df_hist.set_index('datetime')
            df_new = df_hist[~df_hist.index.isin(existing.index)].reset_index()

            if len(df_new) == 0:
                print(f"      {batch_start.date()}~{batch_end.date()}: 全部重复，回补终止")
                break

            conn = sqlite3.connect(db_path)
            df_new.to_sql('min1', conn, if_exists='append', index=False)
            conn.commit()
            conn.close()

            b = len(df_new)
            batch_fetched += b
            new_start = df_new['datetime'].iloc[0]
            print(f"      {batch_start.date()}~{batch_end.date()}: +{b:>5} 根  [最早: {new_start}]")
            m_start = df_new['datetime'].iloc[0]

            if b < 100:
                print(f"      数据稀疏，回补终止")
                break

        # 更新 min1_count
        conn = sqlite3.connect(db_path)
        cur = conn.cursor()
        cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
        r = cur.fetchone()
        min1_count, m_start, m_end = r
        conn.close()
        print(f"    总计 min1: {min1_count} 根  [{m_start} ~ {m_end}] (回补 +{batch_fetched})")
        api.close()
    else:
        conn = sqlite3.connect(db_path)
        cur = conn.cursor()
        cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
        r = cur.fetchone()
        min1_count, m_start, m_end = r
        conn.close()
        print(f"    min1: 跳过 (已有 {min1_count} 根)")

    # ═════════════════════════════════════
    # Step 3: 元数据表
    # ═════════════════════════════════════
    print(f"\n  [3/3] 写入元数据...")

    # 日线范围（重新查）
    conn = sqlite3.connect(db_path)
    cur = conn.cursor()
    cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM daily")
    r = cur.fetchone()
    daily_count, d_start, d_end = r
    if not m_start:
        try:
            cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
            r = cur.fetchone()
            if r and r[0]:
                min1_count, m_start, m_end = r
        except:
            pass

    # ── contract_info ──
    cur.execute("DROP TABLE IF EXISTS contract_info")
    cur.execute("CREATE TABLE contract_info (key TEXT PRIMARY KEY, value TEXT)")
    info = [
        ('ts_code', tq_code),
        ('symbol', symbol_code),
        ('exchange', 'SHFE'),
        ('name', meta.get('name', '燃料油'+symbol_code[2:])),
        ('list_date', str(meta.get('list_date', ''))),
        ('last_trade_date', str(meta.get('delist_date', ''))),
        ('delist_date', str(meta.get('delist_date', ''))),
        ('multiplier', str(FU_MULTIPLIER)),
        ('price_tick', str(FU_PRICE_TICK)),
        ('margin_rate', str(FU_MARGIN_RATE)),
        ('trading_hours', '9:00-11:30,13:30-15:00,21:00-23:00'),
        ('daily_start', str(d_start) if d_start else ''),
        ('daily_end', str(d_end) if d_end else ''),
        ('daily_count', str(daily_count)),
        ('min1_start', str(m_start) if m_start else ''),
        ('min1_end', str(m_end) if m_end else ''),
        ('min1_count', str(min1_count)),
    ]
    cur.executemany("INSERT INTO contract_info VALUES (?,?)", info)

    # ── column_doc ──
    cur.execute("DROP TABLE IF EXISTS column_doc")
    cur.execute("CREATE TABLE column_doc (table_name TEXT, column_name TEXT, type TEXT, description TEXT)")
    col_docs = [
        ('contract_info', 'ts_code', 'TEXT', '合约代码，如 SHFE.fu2609'),
        ('contract_info', 'symbol', 'TEXT', '合约简称，如 FU2609'),
        ('contract_info', 'exchange', 'TEXT', '交易所，如 SHFE'),
        ('contract_info', 'name', 'TEXT', '中文名称，如 燃料油2609'),
        ('contract_info', 'list_date', 'DATE', '上市日期'),
        ('contract_info', 'last_trade_date', 'DATE', '最后交易日'),
        ('contract_info', 'delist_date', 'DATE', '退市日期'),
        ('contract_info', 'multiplier', 'INT', '合约乘数（吨/手）'),
        ('contract_info', 'price_tick', 'FLOAT', '最小变动价位（元/吨）'),
        ('contract_info', 'margin_rate', 'FLOAT', '保证金比例'),
        ('contract_info', 'trading_hours', 'TEXT', '交易时间（北京时间）'),
        ('contract_info', 'daily_start', 'TEXT', '日线数据起始时间'),
        ('contract_info', 'daily_end', 'TEXT', '日线数据结束时间'),
        ('contract_info', 'daily_count', 'INT', '日线数据条数'),
        ('contract_info', 'min1_start', 'TEXT', '1分钟线数据起始时间'),
        ('contract_info', 'min1_end', 'TEXT', '1分钟线数据结束时间'),
        ('contract_info', 'min1_count', 'INT', '1分钟线数据条数'),
        ('daily', 'datetime', 'TIMESTAMP', '交易日（北京时间）'),
        ('daily', 'open', 'REAL', '开盘价（元/吨）'),
        ('daily', 'high', 'REAL', '最高价（元/吨）'),
        ('daily', 'low', 'REAL', '最低价（元/吨）'),
        ('daily', 'close', 'REAL', '收盘价（元/吨）'),
        ('daily', 'volume', 'REAL', '成交量（手）'),
        ('daily', 'open_oi', 'REAL', '持仓量（手）'),
        ('min1', 'datetime', 'TIMESTAMP', '交易时间（北京时间，精确到分钟）'),
        ('min1', 'open', 'REAL', '开盘价（元/吨）'),
        ('min1', 'high', 'REAL', '最高价（元/吨）'),
        ('min1', 'low', 'REAL', '最低价（元/吨）'),
        ('min1', 'close', 'REAL', '收盘价（元/吨）'),
        ('min1', 'volume', 'REAL', '成交量（手）'),
        ('min1', 'open_oi', 'REAL', '持仓量（手）'),
        ('column_doc', 'table_name', 'TEXT', '表名'),
        ('column_doc', 'column_name', 'TEXT', '字段名'),
        ('column_doc', 'type', 'TEXT', '数据类型'),
        ('column_doc', 'description', 'TEXT', '中文说明'),
        ('data_log', 'id', 'INTEGER', '记录ID'),
        ('data_log', 'ts_code', 'TEXT', '合约代码'),
        ('data_log', 'source', 'TEXT', '来源（天勤/tuShare/脚本）'),
        ('data_log', 'action', 'TEXT', '操作（下载/修正/更新）'),
        ('data_log', 'table_affected', 'TEXT', '影响表名'),
        ('data_log', 'rows_added', 'INTEGER', '新增行数'),
        ('data_log', 'completed_at', 'TEXT', '完成时间'),
        ('data_log', 'status', 'TEXT', '状态'),
    ]
    cur.executemany("INSERT INTO column_doc VALUES (?,?,?,?)", col_docs)

    # ── data_log ──
    cur.execute("DROP TABLE IF EXISTS data_log")
    cur.execute("CREATE TABLE data_log (id INTEGER PRIMARY KEY AUTOINCREMENT, ts_code TEXT, source TEXT, action TEXT, table_affected TEXT, rows_added INTEGER, completed_at TEXT, status TEXT)")
    now_str = datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')
    log_entries = [
        (tq_code, '天勤tqsdk 3.9.9', '日线入库', 'daily', daily_count, now_str, 'done'),
    ]
    if min1_count > 0:
        log_entries.append((tq_code, '天勤tqsdk 3.9.9', '下载1分钟线', 'min1', min1_count, now_str, 'done'))
    log_entries.append((tq_code, '脚本批量', 'UTC→北京时间', 'daily', 0, now_str, 'done'))
    if min1_count > 0:
        log_entries.append((tq_code, '脚本批量', 'UTC→北京时间', 'min1', 0, now_str, 'done'))
    log_entries.append((tq_code, '脚本批量', '添加元数据表', 'column_doc', len(col_docs), now_str, 'done'))
    log_entries.append((tq_code, '脚本批量', '添加元数据表', 'data_quality', 0, now_str, 'done'))
    cur.executemany("INSERT INTO data_log (ts_code, source, action, table_affected, rows_added, completed_at, status) VALUES (?,?,?,?,?,?,?)", log_entries)

    # ── data_quality ──
    cur.execute("DROP TABLE IF EXISTS data_quality")
    cur.execute("CREATE TABLE data_quality (id INTEGER PRIMARY KEY AUTOINCREMENT, check_type TEXT, table_name TEXT, detail TEXT, is_ok INTEGER, checked_at TEXT)")
    # 执行基础质量检查
    quality_checks = []

    # 检查 daily 空值
    cur.execute("SELECT COUNT(*) FROM daily WHERE open IS NULL OR close IS NULL")
    nulls = cur.fetchone()[0]
    quality_checks.append(('daily_null', 'daily', f'开盘/收盘空值: {nulls}行', int(nulls == 0), now_str))

    # 检查 daily 日期连续性（跳过周末）
    cur.execute("SELECT datetime FROM daily ORDER BY datetime")
    dates = [pd.to_datetime(r[0]) for r in cur.fetchall()]
    gaps = 0
    for i in range(1, len(dates)):
        diff = (dates[i] - dates[i-1]).days
        if diff > 4:  # 超过4天算异常跳空
            gaps += 1
    quality_checks.append(('daily_gap', 'daily', f'超过4天的日期跳空: {gaps}处', int(gaps == 0), now_str))

    # 检查 min1
    if min1_count > 0:
        cur.execute("SELECT COUNT(*) FROM min1 WHERE open IS NULL OR close IS NULL")
        m_nulls = cur.fetchone()[0]
        quality_checks.append(('min1_null', 'min1', f'开盘/收盘空值: {m_nulls}行', int(m_nulls == 0), now_str))

    for check in quality_checks:
        cur.execute("INSERT INTO data_quality (check_type, table_name, detail, is_ok, checked_at) VALUES (?,?,?,?,?)", check)

    conn.commit()
    conn.close()

    # ── 最终报告 ──
    db_size = os.path.getsize(db_path) / 1024
    print(f"\n{'='*60}")
    print(f"  ✅ {symbol_code}.db 建库完成 ({db_size:.0f} KB)")
    print(f"  daily:  {daily_count:>6} 根  [{d_start} ~ {d_end}]")
    print(f"  min1:   {min1_count:>6} 根  " + (f"[{m_start} ~ {m_end}]" if m_start else "(无数据)"))
    print(f"  元数据: contract_info + column_doc + data_log + data_quality")

    # 预合成多周期表
    synth_bin = os.path.join(os.path.dirname(__file__), '../../../data-tools/build/synth-tables')
    if os.path.exists(synth_bin):
        import subprocess
        result = subprocess.run([synth_bin, db_file], capture_output=True, text=True, timeout=60)
        if result.returncode == 0:
            print(f"  预合成: min3/min5/min15/min30/min60 ✅")
        else:
            print(f"  预合成: ⚠️ 失败 ({result.stderr.strip()})")
    else:
        print(f"  预合成: ⚠️ synth-tables 未编译，跳过")

    print(f"{'='*60}")


if __name__ == '__main__':
    if len(sys.argv) < 2:
        print("用法: python build_contract_db.py FU2609 [FU2608 ...]")
        sys.exit(1)

    for code in sys.argv[1:]:
        code = code.upper().strip()
        if not code.startswith('FU'):
            code = 'FU' + code
        try:
            build_contract_db(code)
        except Exception as e:
            print(f"\n  ❌ {code} 建库失败: {e}")
            import traceback
            traceback.print_exc()
