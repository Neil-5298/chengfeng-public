"""
Data loader: reads bar data from SQLite database into Bar objects.

Database schema (from tqsdk):
  min1 table:
    datetime TIMESTAMP  → e.g. '2025-07-21 21:05:00' (Beijing time)
    open, high, low, close, volume → REAL
"""

import sqlite3
from datetime import datetime, timezone, timedelta
from typing import List, Optional

# Beijing timezone (UTC+8)
BJT = timezone(timedelta(hours=8))


def _parse_datetime(dt_str: str) -> int:
    """
    Convert a datetime string like '2025-07-21 21:05:00' to milliseconds timestamp.
    The database stores Beijing time (UTC+8).
    """
    dt = datetime.strptime(dt_str, "%Y-%m-%d %H:%M:%S")
    # Treat as Beijing time: attach UTC+8 tzinfo
    dt_bj = dt.replace(tzinfo=BJT)
    # Convert to UTC epoch milliseconds
    return int(dt_bj.timestamp() * 1000)


def _parse_bar(row) -> dict:
    """Convert a database row tuple to a Bar-compatible dict."""
    dt_str, opn, high, low, close, volume = row[0], row[1], row[2], row[3], row[4], row[5]
    return {
        "datetime": _parse_datetime(dt_str),
        "open": float(opn),
        "high": float(high),
        "low": float(low),
        "close": float(close),
        "volume": float(volume),
    }


def load_bars_from_db(
    db_path: str,
    table: str = "min1",
    start_date: Optional[str] = None,
    end_date: Optional[str] = None,
) -> List[dict]:
    """
    Load bar data from SQLite database.

    Args:
        db_path: Path to the SQLite database file.
        table: Table name (default 'min1').
        start_date: Optional start date filter, format 'YYYY-MM-DD'.
        end_date: Optional end date filter, format 'YYYY-MM-DD'.

    Returns:
        List of dicts with keys: datetime, open, high, low, close, volume.
    """
    conn = sqlite3.connect(db_path)
    conn.row_factory = sqlite3.Row

    query = f"SELECT datetime, open, high, low, close, volume FROM {table}"
    params = []

    conditions = []
    if start_date:
        conditions.append("datetime >= ?")
        params.append(start_date + " 00:00:00")
    if end_date:
        conditions.append("datetime <= ?")
        params.append(end_date + " 23:59:59")

    if conditions:
        query += " WHERE " + " AND ".join(conditions)

    query += " ORDER BY datetime ASC"

    cursor = conn.execute(query, params)
    rows = cursor.fetchall()
    conn.close()

    bars = []
    for row in rows:
        bars.append(_parse_bar(row))

    return bars


def get_date_range(db_path: str, table: str = "min1") -> tuple:
    """Get the date range of data in the database."""
    conn = sqlite3.connect(db_path)
    cursor = conn.execute(f"SELECT MIN(datetime), MAX(datetime), COUNT(*) FROM {table}")
    min_dt, max_dt, count = cursor.fetchone()
    conn.close()
    return min_dt, max_dt, count
