"""
Dual Moving Average Crossover Strategy.

金叉做多，死叉平多（仅做多方向，简化版）。

Inherits from backtest.StrategyBase (C++ base via pybind11 trampoline).
"""

from typing import List


def make_ma_cross_strategy(fast_period=5, slow_period=20, position_size=1):
    """
    Factory function: creates a MACrossStrategy subclass of backtest.StrategyBase.
    Must be called AFTER the backtest module is imported.

    Returns:
        An instance of a dynamically-created StrategyBase subclass.
    """
    import backtest

    class _MACrossStrategy(backtest.StrategyBase):
        def __init__(self, fast_period, slow_period, position_size):
            super().__init__()
            self.fast_period = fast_period
            self.slow_period = slow_period
            self.position_size = position_size
            self._prices: List[float] = []
            self._in_position = False
            self._last_fast_ma = 0.0
            self._last_slow_ma = 0.0
            self._trade_count = 0

        def name(self) -> str:
            return f"MACross(fast={self.fast_period},slow={self.slow_period})"

        def on_bar(self, index: int, bar, account) -> list:
            """
            Called on each bar. Returns list of Order objects.
            """
            self._prices.append(bar.close)

            # Not enough data for MA calculation
            max_period = max(self.fast_period, self.slow_period)
            if len(self._prices) < max_period:
                return []

            # Calculate MAs
            fast_ma = sum(self._prices[-self.fast_period:]) / self.fast_period
            slow_ma = sum(self._prices[-self.slow_period:]) / self.slow_period

            orders = []

            if not self._in_position and fast_ma > slow_ma and self._last_fast_ma <= self._last_slow_ma:
                # Golden cross: go long
                o = backtest.Order()
                o.direction = backtest.Direction.BUY
                o.type = backtest.OrderType.LIMIT
                o.price = bar.close
                o.volume = self.position_size
                orders.append(o)
                self._in_position = True
                self._trade_count += 1

            elif self._in_position and fast_ma < slow_ma and self._last_fast_ma >= self._last_slow_ma:
                # Dead cross: close long
                o = backtest.Order()
                o.direction = backtest.Direction.SELL
                o.type = backtest.OrderType.LIMIT
                o.price = bar.close
                o.volume = self.position_size
                orders.append(o)
                self._in_position = False
                self._trade_count += 1

            self._last_fast_ma = fast_ma
            self._last_slow_ma = slow_ma

            return orders

        def on_trade(self, trade):
            """Called when a trade is filled."""
            pass

    return _MACrossStrategy(fast_period, slow_period, position_size)
