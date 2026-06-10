#!/usr/bin/env python3
"""
通用分钟线历史回补 —— 修复 batch_all_varieties.py 的截断问题
用法: python backfill_min1_all.py MA  # 单个品种
      python backfill_min1_all.py --all   # 全部品种

策略: 对每个合约，检测 min1 最早时间 vs daily 最早时间，按 35 天/批拉取缺失数据。
每批最多 ~12,000 根分钟线，8G/8核 安全。
"""
import configparser, os, sys, sqlite3, glob, gc
import pandas as pd
from datetime import datetime, timezone, timedelta
from tqsdk import TqApi, TqAuth

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
cfg = configparser.ConfigParser()
cfg.read(os.path.join(ROOT, 'server', 'config', 'config.ini'))
U, P = cfg['tqsdk']['username'], cfg['tqsdk']['password']
BJT = timezone(timedelta(hours=8))
BATCH_DAYS = 35

# 数据目录 (合约数据库在外层，不属于 data-panel 打包范围)
DATA_DIR = os.path.join(ROOT, 'data', 'tqsdk', 'contracts')

# 品种 TQSDK 代码前缀映射
VARIETY_PREFIX = {
    'MA': 'CZCE.MA', 'SC': 'INE.sc', 'RB': 'SHFE.rb', 'HC': 'SHFE.hc',
    'BU': 'SHFE.bu', 'AO': 'SHFE.ao', 'CF': 'CZCE.CF', 'SA': 'CZCE.SA',
    'FG': 'CZCE.FG', 'C': 'DCE.c', 'PP': 'DCE.pp', 'FU': 'SHFE.fu',
}


def backfill_variety(api, variety):
    """回补一个品种的全部合约"""
    contract_dir = os.path.join(DATA_DIR, variety.lower())
    if not os.path.isdir(contract_dir):
        print(f"  {variety}: 目录不存在")
        return 0, 0

    dbs = sorted(glob.glob(os.path.join(contract_dir, "*.db")))
    if not dbs:
        return 0, 0

    ok = skip = fail = 0
    prefix = VARIETY_PREFIX.get(variety.upper(), '')

    for db_path in dbs:
        db_name = os.path.basename(db_path).replace('.db', '')
        
        # 构造 TQSDK 合约代码
        if variety.upper() in ('MA', 'CF', 'SA', 'FG'):  # CZCE: symbol已经在db里
            tq_code = None  # 从 contract_info 读取
        elif variety.upper() in ('FU',):
            tq_code = f"SHFE.{db_name.lower()}"
        elif variety.upper() in ('SC',):
            tq_code = f"INE.{db_name.lower()}"
        elif variety.upper() in ('RB', 'HC', 'BU', 'AO'):
            tq_code = f"SHFE.{db_name.lower()}"
        elif variety.upper() in ('C', 'PP'):
            tq_code = f"DCE.{db_name.lower()}"
        else:
            continue

        conn = sqlite3.connect(db_path)
        cur = conn.cursor()

        # 获取日线最早时间和上市日，用上市日作为回补目标（日线可能被天勤污染）
        try:
            cur.execute("SELECT MIN(datetime) FROM daily")
            daily_start = pd.to_datetime(cur.fetchone()[0])
        except:
            conn.close(); fail += 1; continue

        # 优先用上市日（contract_info 比 daily 更可靠，天勤日线可能拉到上市前）
        d_start = daily_start
        try:
            cur.execute("SELECT value FROM contract_info WHERE key='list_date'")
            r = cur.fetchone()
            if r and r[0] and len(r[0]) == 8:
                ld = r[0]
                list_date = pd.to_datetime(f"{ld[:4]}-{ld[4:6]}-{ld[6:8]}")
                # 如果日线起始比上市日早超过2年，说明天勤数据被污染，用上市日
                if (list_date - daily_start).days > 730:
                    d_start = list_date
        except:
            pass  # 保持 daily_start

        # 获取分钟线状态
        try:
            cur.execute("SELECT MIN(datetime), MAX(datetime), COUNT(*) FROM min1")
            m_start_str, m_end_str, min1_count = cur.fetchone()
            m_start = pd.to_datetime(m_start_str) if m_start_str else None
        except:
            conn.close(); fail += 1; continue

        # 如果 TQSDK 代码未确定，从 contract_info 读取
        if tq_code is None:
            try:
                cur.execute("SELECT value FROM contract_info WHERE key='ts_code'")
                r = cur.fetchone()
                tq_code = r[0] if r else None
            except:
                pass

        conn.close()

        if tq_code is None:
            fail += 1; continue

        # 判断是否需要回补
        if m_start is None:
            fail += 1; continue

        if m_start <= d_start + timedelta(hours=2):
            skip += 1
            continue

        # 需要回补
        print(f"  {db_name}: {min1_count:>6}分 [{m_start.date()}] → 目标 [{d_start.date()}]", end="", flush=True)

        batch_fetched = 0
        current_end = m_start - timedelta(days=1)
        cols = ['datetime', 'open', 'high', 'low', 'close', 'volume', 'open_oi']

        max_batches = 30  # 安全上限：每个合约最多30批
        for _ in range(max_batches):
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
                print(f" API错误:{str(e)[:30]}")
                break

            if df_hist is None or len(df_hist) == 0:
                break

            # 标准化
            df_hist['datetime'] = pd.to_datetime(df_hist['datetime'], unit='ns')
            if df_hist['datetime'].dt.tz is None:
                df_hist['datetime'] = df_hist['datetime'].dt.tz_localize('UTC').dt.tz_convert(BJT)
            df_hist['datetime'] = df_hist['datetime'].dt.tz_localize(None)
            df_hist = df_hist[df_hist['datetime'].dt.year > 2000]
            df_hist = df_hist.rename(columns={'close_oi': 'open_oi'})
            df_hist = df_hist[[c for c in cols if c in df_hist.columns]]
            df_hist = df_hist.drop_duplicates(subset='datetime')
            df_hist = df_hist.sort_values('datetime')

            n = len(df_hist)
            if n == 0:
                break

            # 追加到数据库
            try:
                conn = sqlite3.connect(db_path)
                df_hist.to_sql('min1', conn, if_exists='append', index=False)
                conn.commit()
                conn.close()
                batch_fetched += n
                new_end = df_hist['datetime'].iloc[0]  # 先取值
                del df_hist; gc.collect()  # 写入后立刻释放
                current_end = new_end - timedelta(days=1)
            except Exception as e:
                if 'UNIQUE' in str(e).upper():
                    break  # 重复，说明已经回补过这部分
                conn.close()
                print(f" DB错误")
                break

            if n < 100:
                break

        # 更新 contract_info
        if batch_fetched > 0:
            conn = sqlite3.connect(db_path)
            cur = conn.cursor()
            cur.execute("SELECT COUNT(*), MIN(datetime), MAX(datetime) FROM min1")
            r = cur.fetchone()
            conn.execute("UPDATE contract_info SET value=? WHERE key='min1_start'", (str(r[1]),))
            conn.execute("UPDATE contract_info SET value=? WHERE key='min1_end'", (str(r[2]),))
            conn.execute("UPDATE contract_info SET value=? WHERE key='min1_count'", (str(r[0]),))
            conn.commit()
            conn.close()
            print(f" +{batch_fetched} → {r[0]}分 [{pd.to_datetime(r[1]).date()}] ✅")
            ok += 1
        else:
            print(f" 无新数据")
            skip += 1

        # 内存安全：每个合约完释放所有 DataFrame
        gc.collect()

    return ok, skip, fail


def main():
    args = sys.argv[1:]
    if not args:
        print("用法: python backfill_min1_all.py <品种> 或 --all")
        sys.exit(1)

    if '--all' in args:
        # 排除 FU（已完成）和 C（已完成）
        targets = [v for v in VARIETY_PREFIX if v not in ('FU', 'C')]
    else:
        targets = [a.upper() for a in args if a.upper() in VARIETY_PREFIX]

    print(f"目标品种: {', '.join(targets)}")
    api = TqApi(auth=TqAuth(U, P))

    for v in targets:
        print(f"\n{'='*50}")
        print(f"  {v}")
        print(f"{'='*50}")
        ok, skip, fail = backfill_variety(api, v)
        print(f"  完成: {ok} 回补, {skip} 跳过, {fail} 失败")

    api.close()
    print("\n✅ 全部回补完成")


if __name__ == '__main__':
    main()
