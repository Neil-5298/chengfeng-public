#!/usr/bin/env python3
# scripts/data/build_synth_tables.py
# ====================================
# 从 min1 表预合成 3min/5min/15min/30min/60min 表
# 写入同数据库，供客户端直接 SELECT 加载
#
# 用法: python build_synth_tables.py [--dry-run] [品种...]
#       python build_synth_tables.py fu ma sc        # 指定品种
#       python build_synth_tables.py                  # 全部品种

import sqlite3
import os
import sys
import time
from datetime import datetime

DATA_DIR = "/opt/chengfeng/data/tqsdk/contracts"

VARIETIES = ["fu", "ma", "sc", "rb", "hc", "bu", "ao", "cf", "sa", "fg", "c", "pp"]

# 周期性映射: (表名, 分钟数)
PERIODS = [
    ("min3",  3),
    ("min5",  5),
    ("min15", 15),
    ("min30", 30),
    ("min60", 60),
]


def synthesize_bars(min1_rows, period_minutes):
    """
    从 min1 行合成指定周期的 OHLC 数据。
    min1_rows: [(datetime_str, open, high, low, close, volume, open_oi), ...]
    时间为北京时间格式 "yyyy-MM-dd HH:mm:ss"
    返回: 同格式的列表
    """
    if not min1_rows:
        return []

    result = []
    bucket_start = None
    bucket_open = 0.0
    bucket_high = float("-inf")
    bucket_low = float("inf")
    bucket_close = 0.0
    bucket_volume = 0.0
    bucket_oi = 0.0

    for row in min1_rows:
        dt = datetime.strptime(row[0], "%Y-%m-%d %H:%M:%S")
        # 计算桶键：按分钟数对齐
        minute_of_day = dt.hour * 60 + dt.minute
        bucket_key = (minute_of_day // period_minutes) * period_minutes
        bucket_hour = bucket_key // 60
        bucket_min = bucket_key % 60
        bucket_dt = dt.replace(hour=bucket_hour, minute=bucket_min, second=0, microsecond=0)

        if bucket_start is None:
            bucket_start = bucket_dt
            bucket_open = float(row[1])
            bucket_high = float(row[2])
            bucket_low = float(row[3])
            bucket_close = float(row[4])
            bucket_volume = float(row[5])
            bucket_oi = float(row[6])
        elif bucket_dt == bucket_start:
            # 同一桶内
            bucket_high = max(bucket_high, float(row[2]))
            bucket_low = min(bucket_low, float(row[3]))
            bucket_close = float(row[4])
            bucket_volume += float(row[5])
            bucket_oi = float(row[6])
        else:
            # 新桶开始，先保存上一个
            result.append((
                bucket_start.strftime("%Y-%m-%d %H:%M:%S"),
                bucket_open, bucket_high, bucket_low,
                bucket_close, bucket_volume, bucket_oi
            ))
            bucket_start = bucket_dt
            bucket_open = float(row[1])
            bucket_high = float(row[2])
            bucket_low = float(row[3])
            bucket_close = float(row[4])
            bucket_volume = float(row[5])
            bucket_oi = float(row[6])

    # 最后一个桶
    if bucket_start is not None:
        result.append((
            bucket_start.strftime("%Y-%m-%d %H:%M:%S"),
            bucket_open, bucket_high, bucket_low,
            bucket_close, bucket_volume, bucket_oi
        ))

    return result


def table_exists(c, table_name):
    return c.execute(
        "SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND name=?", (table_name,)
    ).fetchone()[0] > 0


def build_tables(db_path, dry_run=False, full=False):
    """为单个数据库构建所有合成周期表
    
    Args:
        db_path: 数据库路径
        dry_run: 只检查不写入
        full: True=删除已有表并全量重建, False=增量更新（默认）
    """
    db_name = os.path.basename(db_path)
    uri = f"file:{db_path}"

    conn = sqlite3.connect(uri, uri=True)
    conn.execute("PRAGMA journal_mode=WAL")
    conn.execute("PRAGMA synchronous=OFF")
    c = conn.cursor()

    # 检查 min1 是否有数据
    min1_count = c.execute("SELECT COUNT(*) FROM min1").fetchone()[0]
    if min1_count == 0:
        conn.close()
        return 0, 0

    built = 0
    for table_name, period_min in PERIODS:
        exists = table_exists(c, table_name)

        if dry_run:
            if exists:
                last_synth = c.execute(f'SELECT MAX(datetime) FROM "{table_name}"').fetchone()[0]
                last_min1 = c.execute('SELECT MAX(datetime) FROM min1').fetchone()[0]
                if last_synth is None or last_synth < last_min1:
                    built += 1  # needs update
            else:
                built += 1
            continue

        if full and exists:
            # 全量模式：先删除已有表
            c.execute(f'DROP TABLE "{table_name}"')
            exists = False

        if not exists:
            # ---- 全量构建（新表）----
            rows = c.execute(
                "SELECT datetime, open, high, low, close, volume, open_oi FROM min1 ORDER BY datetime"
            ).fetchall()

            bars = synthesize_bars(rows, period_min)
            if not bars:
                continue

            c.execute(f"""
                CREATE TABLE "{table_name}" (
                    "datetime" TIMESTAMP,
                    "open" REAL,
                    "high" REAL,
                    "low" REAL,
                    "close" REAL,
                    "volume" REAL,
                    "open_oi" REAL
                )
            """)
            c.execute(f'CREATE INDEX IF NOT EXISTS "idx_{table_name}_dt" ON "{table_name}"("datetime")')
            c.executemany(
                f'INSERT INTO "{table_name}" VALUES (?,?,?,?,?,?,?)', bars
            )
            new_bars = len(bars)
            del rows

        else:
            # ---- 增量更新（已有表）----
            last_synth = c.execute(f'SELECT MAX(datetime) FROM "{table_name}"').fetchone()[0]
            last_min1 = c.execute('SELECT MAX(datetime) FROM min1').fetchone()[0]

            if last_synth is None or last_synth >= last_min1:
                continue  # 空表或已是最新，跳过

            # 向前多取 period_minutes 分钟，确保桶边界对齐
            from datetime import timedelta
            lookback_dt = datetime.strptime(last_synth, "%Y-%m-%d %H:%M:%S") - timedelta(minutes=period_min)
            lookback_str = lookback_dt.strftime("%Y-%m-%d %H:%M:%S")

            rows = c.execute(
                "SELECT datetime, open, high, low, close, volume, open_oi "
                "FROM min1 WHERE datetime >= ? ORDER BY datetime",
                (lookback_str,)
            ).fetchall()

            if not rows:
                continue

            bars = synthesize_bars(rows, period_min)
            if not bars:
                continue

            # 删除旧表中 >= 第一个新 bar 的行（处理边界重叠）
            first_new_dt = bars[0][0]
            c.execute(f'DELETE FROM "{table_name}" WHERE datetime >= ?', (first_new_dt,))

            # 插入新 bars
            c.executemany(
                f'INSERT INTO "{table_name}" VALUES (?,?,?,?,?,?,?)', bars
            )
            new_bars = len(bars)
            del rows

        # 更新 contract_info
        c.execute(
            "INSERT OR REPLACE INTO contract_info (key, value) VALUES (?, ?)",
            (f"{table_name}_count", str(c.execute(f'SELECT COUNT(*) FROM "{table_name}"').fetchone()[0]))
        )
        first_row = c.execute(f'SELECT MIN(datetime) FROM "{table_name}"').fetchone()[0]
        last_row = c.execute(f'SELECT MAX(datetime) FROM "{table_name}"').fetchone()[0]
        c.execute(
            "INSERT OR REPLACE INTO contract_info (key, value) VALUES (?, ?)",
            (f"{table_name}_start", first_row)
        )
        c.execute(
            "INSERT OR REPLACE INTO contract_info (key, value) VALUES (?, ?)",
            (f"{table_name}_end", last_row)
        )

        built += 1

    conn.commit()
    conn.close()
    return built, min1_count


def main():
    dry_run = "--dry-run" in sys.argv
    full    = "--full" in sys.argv
    varieties = [v for v in sys.argv[1:] if not v.startswith("--")]
    if not varieties:
        varieties = VARIETIES

    total_built = 0
    total_contracts = 0
    total_new_rows = 0
    t0 = time.time()

    for variety in varieties:
        vdir = os.path.join(DATA_DIR, variety)
        if not os.path.isdir(vdir):
            print(f"  跳过: {variety} (目录不存在)")
            continue

        dbs = sorted(f for f in os.listdir(vdir) if f.endswith(".db"))
        for db_file in dbs:
            db_path = os.path.join(vdir, db_file)
            built, min1_rows = build_tables(db_path, dry_run=dry_run, full=full)

            if built > 0:
                total_built += built
                total_contracts += 1
                action = "[DRY-RUN]" if dry_run else "[OK]"
                print(f"  {action} {db_file}: built {built} tables from {min1_rows} min1 rows", flush=True)

    elapsed = time.time() - t0
    print(f"\n总计: {total_contracts} 合约, {total_built} 新表, 耗时 {elapsed:.1f}s")
    if dry_run:
        print("(dry-run 模式，未实际写入)")


if __name__ == "__main__":
    main()
