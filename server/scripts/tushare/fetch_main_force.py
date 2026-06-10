#!/usr/bin/env python3
"""
拉取 tuShare fut_mapping 主力合约映射，存入 SQLite。

用法:
  python fetch_main_force.py              # 正常拉取
  python fetch_main_force.py --dry-run    # 仅打印，不写入

品种: FU, MA, SC, RB, HC, BU, AO, CF, SA, FG, C, PP
时间: 2019-01-01 ~ 2026-06-01
输出: data/tqsdk/main_force_mapping.db
"""
import argparse
import os
import sqlite3
import sys
import time

import tushare as ts

# ── 配置 ──────────────────────────────────────────────
import configparser, os as _os
_cfg = configparser.ConfigParser()
_cfg.read(_os.path.join(_os.path.dirname(_os.path.abspath(__file__)), "..", "..", "config", "config.ini"))
TOKEN = _cfg.get("tushare", "token", fallback="")
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '../../..'))
DB_PATH = os.path.join(ROOT, "data", "tqsdk", "main_force_mapping.db")

VARIETIES = {
    "FU": "FU.SHF",
    "MA": "MA.ZCE",
    "SC": "SC.INE",
    "RB": "RB.SHF",
    "HC": "HC.SHF",
    "BU": "BU.SHF",
    "AO": "AO.SHF",
    "CF": "CF.ZCE",
    "SA": "SA.ZCE",
    "FG": "FG.ZCE",
    "C":  "C.DCE",
    "PP": "PP.DCE",
}

START_DATE = "20190101"
END_DATE = "20260601"
API_SLEEP = 1.0  # 每次 API 调用间隔 / 秒


# ── 数据库 ────────────────────────────────────────────
def init_db(db_path: str):
    conn = sqlite3.connect(db_path)
    conn.execute("""
        CREATE TABLE IF NOT EXISTS mapping (
            variety        TEXT NOT NULL,
            trade_date     TEXT NOT NULL,   -- YYYYMMDD
            main_ts_code   TEXT NOT NULL,
            mapping_ts_code TEXT NOT NULL
        )
    """)
    conn.execute("""
        CREATE UNIQUE INDEX IF NOT EXISTS idx_variety_date
            ON mapping(variety, trade_date)
    """)
    conn.commit()
    return conn


def insert_mappings(conn, variety: str, rows: list):
    """插入或替换（按 variety+trade_date 唯一）"""
    conn.executemany("""
        INSERT OR REPLACE INTO mapping
            (variety, trade_date, main_ts_code, mapping_ts_code)
        VALUES (?, ?, ?, ?)
    """, rows)
    conn.commit()


# ── 拉取 ──────────────────────────────────────────────
def fetch_variety(pro, variety: str, ts_code: str) -> list:
    """返回 [(variety, trade_date, main_ts_code, mapping_ts_code), ...]"""
    df = pro.fut_mapping(
        ts_code=ts_code,
        start_date=START_DATE,
        end_date=END_DATE,
    )
    if df is None or df.empty:
        print(f"  ⚠ {variety} ({ts_code}): 无数据返回")
        return []

    # 标准化列名
    cols = [c.lower() for c in df.columns]
    df.columns = cols

    required = {"trade_date", "mapping_ts_code"}
    if not required.issubset(set(cols)):
        print(f"  ⚠ {variety} ({ts_code}): 返回列不匹配: {cols}")
        return []

    rows = []
    for _, r in df.iterrows():
        td = str(r.get("trade_date", "")).strip()
        mt = str(r.get("mapping_ts_code", "")).strip()

        # trade_date 可能是 20190102 或 2019-01-02，统一成 YYYYMMDD
        td = td.replace("-", "")
        if not td.isdigit() or len(td) != 8:
            continue

        # main_ts_code 通常是 ts_code 本身
        main_ts = ts_code
        # 如果 API 返回了 main_ts_code 列，则使用它
        if "main_ts_code" in cols:
            m = str(r.get("main_ts_code", "")).strip()
            if m:
                main_ts = m

        rows.append((variety, td, main_ts, mt))

    print(f"  ✓ {variety} ({ts_code}): {len(rows)} 条")
    return rows


def main():
    parser = argparse.ArgumentParser(description="拉取主力合约映射")
    parser.add_argument("--dry-run", action="store_true",
                        help="仅拉取打印，不写入数据库")
    args = parser.parse_args()

    pro = ts.pro_api(TOKEN)
    os.makedirs(os.path.dirname(DB_PATH), exist_ok=True)

    if not args.dry_run:
        conn = init_db(DB_PATH)

    total = 0
    all_rows = []

    for variety, ts_code in VARIETIES.items():
        print(f"\n[{variety}] 拉取 {ts_code} ...")
        try:
            rows = fetch_variety(pro, variety, ts_code)
        except Exception as e:
            print(f"  ✗ {variety} 出错: {e}")
            rows = []

        if rows and not args.dry_run:
            insert_mappings(conn, variety, rows)

        total += len(rows)
        all_rows.append((variety, rows))

        # API 限频
        time.sleep(API_SLEEP)

    # ── 验证 ────────────────────────────────────────
    print("\n" + "=" * 56)
    print("  验证结果")
    print("=" * 56)

    for variety, rows in all_rows:
        print(f"\n  {variety}: {len(rows)} 条")
        if rows:
            sorted_rows = sorted(rows, key=lambda x: x[1], reverse=True)
            for r in sorted_rows[:5]:
                print(f"    {r[1]}  {r[2]:12s} → {r[3]}")

    print(f"\n  总计: {total} 条")

    if not args.dry_run:
        conn.close()
        print(f"  已写入: {DB_PATH}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
