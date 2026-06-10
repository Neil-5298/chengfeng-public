#!/usr/bin/env python3
"""
修复 min1 数据缺口
- BU2505: 缺 min1 表，从零回补
- FG: 86 合约，全部只有 10000 根初始分钟线
- PP: 85 合约，同上
- C: 26 合约 (C2001~C2403)，同上

策略: 每个品种单独处理，分批拉取不爆内存
"""
import configparser, os, sys, sqlite3, glob, gc, time
import pandas as pd
from datetime import datetime, timezone, timedelta

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']
BJT = timezone(timedelta(hours=8))
BATCH_DAYS = 35
INITIAL_MINUTES = 10000

DATA_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts')



# ── 辅助函数 ───────────────────────────────────

def to_bjt(df):
    """标准化时间：UTC → 北京时间"""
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


def backfill_history(api, db_path, tq_code, d_start, current_m_start):
    """
    从 current_m_start 往前回补到 d_start
    current_m_start: 当前 min1 的最早时间 (pandas Timestamp)
    d_start: 日线最早时间 (pandas Timestamp)
    返回: 新增分钟线数量
    """
    batch_fetched = 0
    current_end = current_m_start - timedelta(days=1)

    for batch_num in range(100):  # 安全上限
        if current_end < d_start:
            break

        batch_start = current_end - timedelta(days=BATCH_DAYS)
        if batch_start < d_start:
            batch_start = d_start

        try:
            df_hist = api.get_kline_data_series(tq_code, 60,
                start_dt=batch_start.to_pydatetime(),
                end_dt=current_end.to_pydatetime())
        except Exception as e:
            print(f"    API错误 [{batch_start.date()}]: {str(e)[:40]}")
            time.sleep(2)
            continue

        if df_hist is None or len(df_hist) == 0:
            print(f"    无数据 [{batch_start.date()}]，跳过")
            break

        df_hist = to_bjt(df_hist)
        n = len(df_hist)

        if n == 0:
            break

        try:
            conn = sqlite3.connect(db_path)
            df_hist.to_sql('min1', conn, if_exists='append', index=False)
            conn.commit()
            conn.close()
            batch_fetched += n
            new_end = df_hist['datetime'].iloc[0]
            del df_hist; gc.collect()
            current_end = new_end - timedelta(days=1)

            if batch_num % 10 == 0:
                print(f"    [{batch_start.date()}]: +{n}根, 累计+{batch_fetched}")

        except Exception as e:
            s = str(e)
            if 'UNIQUE' in s.upper():
                print(f"    重复，终止回补 [{batch_start.date()}]")
                break
            conn.close()
            print(f"    DB错误: {s[:50]}")
            break

        if n < 100:
            break

    return batch_fetched


def process_contract_no_min1(api, db_path, tq_code, d_start):
    """处理完全没有 min1 表的合约 (BU2505)"""
    # 1. 创建 min1 表
    conn = sqlite3.connect(db_path)
    conn.execute("""
        CREATE TABLE IF NOT EXISTS min1 (
            datetime TIMESTAMP PRIMARY KEY,
            open REAL, high REAL, low REAL, close REAL,
            volume REAL, open_oi REAL
        )
    """)
    conn.execute("CREATE INDEX IF NOT EXISTS idx_min1_dt ON min1 (datetime)")
    conn.commit()
    conn.close()

    # 2. 先拉取最近的 10000 根分钟线
    print(f"  拉取最近 {INITIAL_MINUTES} 根分钟线...", flush=True)
    try:
        klines = api.get_kline_serial(tq_code, 60, data_length=INITIAL_MINUTES)
        df_min = pd.DataFrame(klines)

        if len(df_min) == 0:
            print(f"  无分钟线数据!")
            return 0

        df_min = to_bjt(df_min)
        conn = sqlite3.connect(db_path)
        df_min.to_sql('min1', conn, if_exists='append', index=False)
        conn.commit()
        conn.close()

        min1_count = len(df_min)
        m_start = df_min['datetime'].iloc[0]
        m_end = df_min['datetime'].iloc[-1]
        del df_min; gc.collect()

        print(f"  ✅ 初始: {min1_count}根 [{m_start.date()} ~ {m_end.date()}]")

    except Exception as e:
        print(f"  ❌ 初始拉取失败: {e}")
        return 0

    # 3. 回补历史
    if m_start > d_start + timedelta(hours=24):
        print(f"  回补历史: [{d_start.date()}] → [{m_start.date()}]", flush=True)
        fetched = backfill_history(api, db_path, tq_code, d_start, m_start)
        min1_count += fetched

    # 4. 更新 contract_info
    conn = sqlite3.connect(db_path)
    cur = conn.cursor()
    cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
    r = cur.fetchone()
    conn.execute("UPDATE contract_info SET value=? WHERE key='min1_start'", (str(r[1]),))
    conn.execute("UPDATE contract_info SET value=? WHERE key='min1_end'", (str(r[2]),))
    conn.execute("UPDATE contract_info SET value=? WHERE key='min1_count'", (str(r[0]),))
    conn.commit()
    conn.close()

    return min1_count


def process_contract_gap(api, db_path, tq_code, d_start, m_start, current_min1):
    """处理有 min1 表但需要历史回补的合约"""
    if m_start <= d_start + timedelta(hours=24):
        return 0, "OK"

    delta_days = (m_start - d_start).days
    print(f"  回补 {delta_days}天 [{d_start.date()}] → [{m_start.date()}]", flush=True)
    fetched = backfill_history(api, db_path, tq_code, d_start, m_start)

    if fetched > 0:
        # 更新 contract_info
        conn = sqlite3.connect(db_path)
        cur = conn.cursor()
        cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
        r = cur.fetchone()
        conn.execute("UPDATE contract_info SET value=? WHERE key='min1_start'", (str(r[1]),))
        conn.execute("UPDATE contract_info SET value=? WHERE key='min1_end'", (str(r[2]),))
        conn.execute("UPDATE contract_info SET value=? WHERE key='min1_count'", (str(r[0]),))
        conn.commit()
        conn.close()
        return fetched, f"+{fetched}根"

    return 0, "无新数据"


def find_targets(variety):
    """找出需要回补的合约"""
    v_upper = variety.upper()
    v_lower = variety.lower()
    contract_dir = os.path.join(DATA_DIR, v_lower)
    dbs = sorted(glob.glob(os.path.join(contract_dir, f"{v_upper}*.db")))

    targets = []
    for db_path in dbs:
        name = os.path.basename(db_path).replace('.db', '')
        conn = sqlite3.connect(db_path)
        c = conn.cursor()

        # 获取 daily 信息
        c.execute("SELECT MIN(datetime), COUNT(*) FROM daily")
        d_start_str, d_cnt = c.fetchone()
        if d_start_str is None:
            conn.close(); continue
        d_start = pd.to_datetime(d_start_str)

        # 获取 TQSDK 代码 (从 contract_info 读取，最可靠)
        c.execute("SELECT value FROM contract_info WHERE key='ts_code'")
        r = c.fetchone()
        tq_code = r[0] if r else None
        if tq_code is None:
            conn.close()
            print(f"  ⚠️ {name}: 无 ts_code，跳过")
            continue

        # 检查 min1
        try:
            c.execute("SELECT MIN(datetime), MAX(datetime), COUNT(*) FROM min1")
            m_start_str, m_end_str, min1_cnt = c.fetchone()
        except Exception:
            # 无 min1 表
            conn.close()
            targets.append((name, db_path, tq_code, d_start, None, 0, 'NO_TABLE'))
            continue

        conn.close()

        if m_start_str is None:
            targets.append((name, db_path, tq_code, d_start, None, 0, 'EMPTY'))
            continue

        m_start = pd.to_datetime(m_start_str)
        if m_start > d_start + timedelta(hours=24):
            gap = (m_start - d_start).days
            targets.append((name, db_path, tq_code, d_start, m_start, min1_cnt, f'GAP_{gap}d'))

    return targets


def process_variety(api, variety):
    """处理一个品种的全部缺口"""
    print(f"\n{'='*50}")
    print(f"  {variety}")
    print(f"{'='*50}")

    targets = find_targets(variety)
    total = len(targets)
    print(f"  需回补: {total} 个合约")

    ok = skip = fail = 0
    total_fetched = 0

    for i, (name, db_path, tq_code, d_start, m_start, min1_cnt, reason) in enumerate(targets):
        print(f"\n  [{i+1}/{total}] {name} ({reason})", flush=True)

        try:
            if reason in ('NO_TABLE', 'EMPTY'):
                # 缺 min1 表
                final_cnt = process_contract_no_min1(api, db_path, tq_code, d_start)
                if final_cnt > 0:
                    print(f"  ✅ {name}: {final_cnt}根")
                    ok += 1
                    total_fetched += final_cnt
                else:
                    print(f"  ❌ {name}: 失败")
                    fail += 1
            else:
                # 有表但需要回补
                fetched, msg = process_contract_gap(api, db_path, tq_code, d_start, m_start, min1_cnt)
                if fetched > 0:
                    print(f"  ✅ {name}: {msg} (总计 {min1_cnt + fetched}根)")
                    ok += 1
                    total_fetched += fetched
                elif msg == "OK":
                    print(f"  ⏭️ {name}: 无需回补")
                    skip += 1
                else:
                    print(f"  ⚠️ {name}: {msg}")
                    skip += 1
        except Exception as e:
            print(f"  ❌ {name}: {str(e)[:80]}")
            fail += 1

        gc.collect()

    print(f"\n  {variety}: {ok}回补, {skip}跳过, {fail}失败, +{total_fetched}根")
    return ok, skip, fail, total_fetched


def main():
    from tqsdk import TqApi, TqAuth

    varieties = ['BU', 'FG', 'PP', 'C']
    print(f"目标: {', '.join(varieties)}")
    print(f"开始时间: {datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')}")

    api = TqApi(auth=TqAuth(U, P))

    grand_ok = grand_skip = grand_fail = grand_fetched = 0
    for v in varieties:
        ok, skip, fail, fetched = process_variety(api, v)
        grand_ok += ok
        grand_skip += skip
        grand_fail += fail
        grand_fetched += fetched

    api.close()

    print(f"\n{'='*60}")
    print(f"  全部完成: {grand_ok}回补, {grand_skip}跳过, {grand_fail}失败")
    print(f"  新增分钟线: {grand_fetched:,} 根")
    print(f"  结束时间: {datetime.now(BJT).strftime('%Y-%m-%d %H:%M:%S')}")
    print(f"{'='*60}")


if __name__ == '__main__':
    main()
