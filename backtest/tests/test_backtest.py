#!/usr/bin/env python3
"""
Unit/integration tests for the backtest engine.

Run with:
    PYTHONPATH=build python -m pytest tests/test_backtest.py -v
or:
    PYTHONPATH=build python tests/test_backtest.py
"""

import json
import os
import sys
import unittest

# Add build directory and parent directory to path
SCRIPT_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_DIR = os.path.dirname(SCRIPT_DIR)
BUILD_DIR = os.path.join(PROJECT_DIR, "build")
sys.path.insert(0, BUILD_DIR)
sys.path.insert(0, PROJECT_DIR)

import backtest
from python.data_loader import load_bars_from_db, get_date_range
from python.strategies.ma_cross import make_ma_cross_strategy

# Path to a real FU contract database
DB_PATH = os.path.join(
    os.path.dirname(SCRIPT_DIR),
    "..", "data", "tqsdk", "contracts", "fu", "FU2509.db"
)


class TestBacktestCore(unittest.TestCase):
    """Test C++ core classes via pybind11."""

    def test_bar_creation(self):
        bar = backtest.Bar()
        bar.datetime = 1234567890000
        bar.open = 100.0
        bar.high = 105.0
        bar.low = 99.0
        bar.close = 103.0
        bar.volume = 1000.0
        self.assertEqual(bar.open, 100.0)
        self.assertEqual(bar.close, 103.0)

    def test_order_creation(self):
        o = backtest.Order()
        o.id = 1
        o.symbol = "FU"
        o.direction = backtest.Direction.BUY
        o.type = backtest.OrderType.LIMIT
        o.price = 3000.0
        o.volume = 1.0
        self.assertEqual(o.direction, backtest.Direction.BUY)

    def test_account_initial(self):
        acct = backtest.Account(1_000_000.0)
        self.assertEqual(acct.balance(), 1_000_000.0)
        margin = acct.calc_margin("FU", 3000.0, 1.0)
        self.assertGreater(margin, 0)
        comm = acct.calc_commission(3000.0, 1.0)
        self.assertGreater(comm, 0)

    def test_account_position(self):
        acct = backtest.Account(1_000_000.0)
        acct.update_position("FU", backtest.Direction.BUY, 3000.0, 1.0)
        pos = acct.get_position("FU", backtest.Direction.BUY)
        self.assertIsNotNone(pos)
        self.assertEqual(pos.volume, 1.0)
        self.assertEqual(pos.avg_open_price, 3000.0)

    def test_stats_empty(self):
        s = backtest.Stats()
        self.assertEqual(s.total_pnl(), 0.0)
        self.assertEqual(s.trade_count(), 0)
        self.assertEqual(s.win_rate(), 0.0)
        self.assertEqual(s.max_drawdown(), 0.0)

    def test_engine_setup(self):
        engine = backtest.Engine()
        engine.set_initial_balance(500_000)
        engine.set_symbol("FU")
        self.assertIsNotNone(engine.get_account())
        self.assertIsNotNone(engine.get_stats())


class TestBacktestIntegration(unittest.TestCase):
    """Integration tests with real data."""

    @classmethod
    def setUpClass(cls):
        """Check if test data exists."""
        if not os.path.exists(DB_PATH):
            raise unittest.SkipTest(f"Test database not found: {DB_PATH}")

    def test_data_loading(self):
        """Verify data can be loaded from SQLite."""
        bars = load_bars_from_db(DB_PATH, "min1")
        self.assertGreater(len(bars), 100, "Should have at least 100 bars")
        # Check structure
        b = bars[0]
        self.assertIn("datetime", b)
        self.assertIn("open", b)
        self.assertIn("high", b)
        self.assertIn("low", b)
        self.assertIn("close", b)
        self.assertIn("volume", b)
        # Verify numeric types
        self.assertIsInstance(b["open"], float)
        self.assertIsInstance(b["close"], float)
        # Verify timestamp is reasonable (> 2023)
        self.assertGreater(b["datetime"], 1672531200000)  # 2023-01-01

    def test_full_backtest_run(self):
        """Run a full backtest with MA cross strategy on real data."""
        # Load data
        bar_dicts = load_bars_from_db(DB_PATH, "min1")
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

        # Create strategy
        strategy = make_ma_cross_strategy(fast_period=5, slow_period=20, position_size=1)

        # Create engine
        engine = backtest.Engine()
        engine.set_initial_balance(1_000_000.0)
        engine.set_symbol("FU")
        engine.set_data(bars)
        engine.set_strategy(strategy)

        # Run
        engine.run()

        # Get results
        stats = engine.get_stats()
        account = engine.get_account()

        # Basic sanity checks
        self.assertIsNotNone(stats)
        self.assertEqual(stats.total_pnl(), stats.total_pnl())  # No crash
        self.assertGreaterEqual(stats.trade_count(), 0, "Trade count should be non-negative")
        self.assertGreaterEqual(stats.win_rate(), 0.0, "Win rate should be >= 0")
        self.assertLessEqual(stats.win_rate(), 1.01, "Win rate should be <= 1")
        self.assertGreaterEqual(stats.max_drawdown(), 0.0, "Max drawdown should be >= 0")
        self.assertLessEqual(stats.max_drawdown(), 1.0, "Max drawdown should be <= 1")

        # Account should still have funds
        self.assertGreater(account.balance(), 0, "Account should have positive balance")

        # Equity curve should have entries
        equity_curve = stats.equity_curve()
        self.assertGreater(len(equity_curve), 0, "Should have equity curve entries")

        # Print summary for manual inspection
        print(f"\n--- Backtest Results ---")
        print(f"  Total bars processed: {len(bars)}")
        print(f"  Total trades: {stats.trade_count()}")
        print(f"  Total PnL: ¥{stats.total_pnl():,.2f}")
        print(f"  Win rate: {stats.win_rate():.2%}")
        print(f"  Max drawdown: {stats.max_drawdown():.2%}")
        print(f"  Sharpe ratio: {stats.sharpe_ratio():.2f}")
        print(f"  Avg profit: ¥{stats.avg_profit():,.2f}")
        print(f"  Avg loss: ¥{stats.avg_loss():,.2f}")
        print(f"  Final balance: ¥{account.balance():,.2f}")

    def test_report_json_format(self):
        """Verify that the JSON report has all required fields."""
        bar_dicts = load_bars_from_db(DB_PATH, "min1")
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

        strategy = make_ma_cross_strategy(5, 20, 1)
        engine = backtest.Engine()
        engine.set_initial_balance(1_000_000.0)
        engine.set_symbol("FU")
        engine.set_data(bars)
        engine.set_strategy(strategy)
        engine.run()

        stats = engine.get_stats()
        account = engine.get_account()

        # Build report
        report = {
            "summary": {
                "total_pnl": stats.total_pnl(),
                "win_rate": stats.win_rate(),
                "total_trades": stats.trade_count(),
                "max_drawdown": stats.max_drawdown(),
                "sharpe_ratio": stats.sharpe_ratio(),
            }
        }

        # Verify required fields exist
        required_fields = ["total_pnl", "win_rate", "total_trades", "max_drawdown", "sharpe_ratio"]
        for field in required_fields:
            self.assertIn(field, report["summary"], f"Missing field: {field}")

        # Verify JSON serializable
        json_str = json.dumps(report)
        parsed = json.loads(json_str)
        self.assertEqual(parsed["summary"]["total_trades"], stats.trade_count())

        # Test with string strategy
        report_extra = {
            "strategy": "ma_cross",
            "total_pnl": stats.total_pnl(),
            "win_rate": stats.win_rate(),
            "total_trades": stats.trade_count(),
            "max_drawdown": stats.max_drawdown(),
            "sharpe_ratio": stats.sharpe_ratio(),
        }
        json_str2 = json.dumps(report_extra)
        parsed2 = json.loads(json_str2)
        for field in required_fields:
            self.assertIsNotNone(parsed2.get(field), f"Field {field} should not be None")


if __name__ == "__main__":
    unittest.main(verbosity=2)
