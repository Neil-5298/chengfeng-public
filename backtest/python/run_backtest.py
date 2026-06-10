#!/usr/bin/env python3
"""
Backtest runner: loads data, creates engine, runs strategy, outputs JSON report.

Usage:
    python run_backtest.py --db ../data/tqsdk/contracts/fu/FU2509.db --strategy ma_cross
"""

import argparse
import json
import os
import sys
from datetime import datetime, timezone, timedelta

# Add build directory to Python path for backtest module
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
BUILD_DIR = os.path.join(os.path.dirname(SCRIPT_DIR), "build")
sys.path.insert(0, BUILD_DIR)

import backtest
from data_loader import load_bars_from_db, get_date_range
from strategies import ma_cross

BJT = timezone(timedelta(hours=8))


def ms_to_dt(ts_ms: int) -> str:
    """Convert millisecond timestamp to readable Beijing time string."""
    dt = datetime.fromtimestamp(ts_ms / 1000.0, tz=BJT)
    return dt.strftime("%Y-%m-%d %H:%M:%S")


def run_backtest(args):
    # 1. Load data
    print(f"[1/5] Loading data from {args.db}...")
    date_range = get_date_range(args.db, args.table)
    print(f"      Date range: {date_range[0]} → {date_range[1]} ({date_range[2]} bars)")

    bar_dicts = load_bars_from_db(args.db, args.table, args.start, args.end)
    print(f"      Loaded {len(bar_dicts)} bars")

    if len(bar_dicts) < 50:
        print("ERROR: Not enough data (need at least 50 bars)")
        sys.exit(1)

    # 2. Convert to C++ Bar objects
    bars = []
    for bd in bar_dicts:
        bar = backtest.Bar()
        bar.datetime = bd["datetime"]
        bar.open = bd["open"]
        bar.high = bd["high"]
        bar.low = bd["low"]
        bar.close = bd["close"]
        bar.volume = bd["volume"]
        bars.append(bar)

    # 3. Create strategy
    print(f"[2/5] Creating strategy: {args.strategy}...")
    if args.strategy == "ma_cross":
        strategy = ma_cross.make_ma_cross_strategy(
            fast_period=args.fast_period,
            slow_period=args.slow_period,
            position_size=args.position_size,
        )
    else:
        print(f"ERROR: Unknown strategy: {args.strategy}")
        sys.exit(1)

    print(f"      Strategy: {strategy.name()}")

    # 4. Create engine
    print(f"[3/5] Setting up engine with initial balance: {args.balance:,.0f}...")
    engine = backtest.Engine()
    engine.set_initial_balance(float(args.balance))
    engine.set_symbol(args.symbol)
    engine.set_data(bars)
    engine.set_strategy(strategy)

    # 5. Run
    print(f"[4/5] Running backtest on {len(bars)} bars...")
    engine.run()

    # 6. Collect results
    print(f"[5/5] Collecting results...")
    account = engine.get_account()
    stats = engine.get_stats()

    # Build trades list
    trades_list = []
    for trade, pnl in stats.trades_with_pnl():
        trades_list.append({
            "datetime": ms_to_dt(trade.bar_time),
            "direction": "BUY" if trade.direction == backtest.Direction.BUY else "SELL",
            "price": trade.price,
            "volume": trade.volume,
            "pnl": pnl,
        })

    # Build equity curve
    equity_curve = []
    for ts, eq in stats.equity_curve():
        equity_curve.append([ts, eq])

    # Build summary
    report = {
        "config": {
            "db": args.db,
            "strategy": strategy.name(),
            "initial_balance": float(args.balance),
            "symbol": args.symbol,
            "start_date": args.start or date_range[0],
            "end_date": args.end or date_range[1],
            "total_bars": len(bars),
        },
        "summary": {
            "total_pnl": stats.total_pnl(),
            "win_rate": stats.win_rate(),
            "total_trades": stats.trade_count(),
            "winning_trades": sum(1 for t in trades_list if t["pnl"] > 0),
            "losing_trades": sum(1 for t in trades_list if t["pnl"] < 0),
            "max_drawdown": stats.max_drawdown(),
            "sharpe_ratio": stats.sharpe_ratio(),
            "avg_profit": stats.avg_profit(),
            "avg_loss": stats.avg_loss(),
            "final_balance": account.balance(),
            "final_equity": account.total_equity({args.symbol: bars[-1].close}),
            "return_pct": (account.balance() - float(args.balance)) / float(args.balance) * 100,
        },
        "trades": trades_list,
        "equity_curve": equity_curve,
    }

    # Output
    output_path = args.output or f"backtest_report_{args.strategy}.json"
    with open(output_path, "w") as f:
        json.dump(report, f, indent=2, ensure_ascii=False)

    print(f"\n{'='*60}")
    print(f"  Backtest Report: {output_path}")
    print(f"{'='*60}")
    print(f"  Initial Balance:  ¥{float(args.balance):,.0f}")
    print(f"  Final Balance:    ¥{report['summary']['final_balance']:,.2f}")
    print(f"  Total PnL:        ¥{report['summary']['total_pnl']:,.2f}")
    print(f"  Return:           {report['summary']['return_pct']:.2f}%")
    print(f"  Total Trades:     {report['summary']['total_trades']}")
    print(f"  Win Rate:         {report['summary']['win_rate']:.2%}")
    print(f"  Max Drawdown:     {report['summary']['max_drawdown']:.2%}")
    print(f"  Sharpe Ratio:     {report['summary']['sharpe_ratio']:.2f}")
    print(f"  Avg Profit:       ¥{report['summary']['avg_profit']:,.2f}")
    print(f"  Avg Loss:         ¥{report['summary']['avg_loss']:,.2f}")
    print(f"{'='*60}")

    return report


def main():
    parser = argparse.ArgumentParser(description="Chengfeng Backtest Engine")
    parser.add_argument("--db", required=True, help="Path to SQLite database")
    parser.add_argument("--table", default="min1", help="Table name (default: min1)")
    parser.add_argument("--strategy", default="ma_cross", help="Strategy name")
    parser.add_argument("--balance", type=float, default=1_000_000, help="Initial balance")
    parser.add_argument("--symbol", default="FU", help="Trading symbol")
    parser.add_argument("--start", help="Start date (YYYY-MM-DD)")
    parser.add_argument("--end", help="End date (YYYY-MM-DD)")
    parser.add_argument("--fast-period", type=int, default=5, help="Fast MA period")
    parser.add_argument("--slow-period", type=int, default=20, help="Slow MA period")
    parser.add_argument("--position-size", type=int, default=1, help="Position size (lots)")
    parser.add_argument("--output", help="Output JSON file path")
    parser.add_argument("--quiet", action="store_true", help="Suppress output")

    args = parser.parse_args()
    run_backtest(args)


if __name__ == "__main__":
    main()
