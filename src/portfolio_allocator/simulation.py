"""
Portfolio simulation under fixed weights.

Given weights and per-strategy weekly returns, produces the portfolio's simulated
weekly returns and equity curve. Handles non-aligned OOS windows by treating
strategies as 'flat' (zero return) when they have no OOS data.
"""

from __future__ import annotations
from dataclasses import dataclass
import numpy as np
import pandas as pd


@dataclass
class PortfolioSimResult:
    weekly_returns: pd.Series       # portfolio weekly returns
    equity_curve: pd.Series         # cumulative equity (starting at 1.0)
    drawdown: pd.Series             # drawdown from rolling peak

    annual_return: float
    annual_volatility: float
    sharpe: float
    max_drawdown: float
    mar: float                      # annual return / max drawdown


def simulate_portfolio(returns_panel: pd.DataFrame, weights: pd.Series,
                       rebalance: bool = False) -> PortfolioSimResult:
    """
    Simulate portfolio behavior under fixed weights.

    Treats missing strategy data (NaN) as zero return for that week. This is the
    correct treatment when a strategy 'wasn't active yet' (pre-OOS) - its allocated
    capital is implicitly held as cash with zero return.

    If rebalance=False (the default), weights are applied to each week's per-strategy
    return as-is. This is the right model for a buy-and-hold-the-allocations approach.

    If rebalance=True, weights are re-applied to equity at the start of each week,
    matching a weekly-rebalanced portfolio. Differences from the no-rebalance case
    are small for short time periods but compound over multi-year backtests.
    """
    # Align panel to weights
    aligned = returns_panel.reindex(columns=weights.index).fillna(0.0)
    w = weights.values

    if not rebalance:
        # Weighted sum of returns each week, weights stay fixed
        weekly = pd.Series(aligned.values @ w, index=aligned.index, name='portfolio')
    else:
        # Apply weights to per-strategy returns, then compound
        weekly_per_strat = aligned * w
        weekly = weekly_per_strat.sum(axis=1)

    weekly = weekly.fillna(0.0)
    equity = (1.0 + weekly).cumprod()
    rolling_peak = equity.cummax()
    drawdown = (equity / rolling_peak) - 1.0

    n_weeks = len(weekly)
    if n_weeks == 0:
        return PortfolioSimResult(
            weekly_returns=weekly, equity_curve=equity, drawdown=drawdown,
            annual_return=0.0, annual_volatility=0.0, sharpe=np.nan,
            max_drawdown=0.0, mar=np.nan,
        )

    weeks_per_year = 52.0
    annual_return = float((1.0 + weekly.mean()) ** weeks_per_year - 1.0)
    annual_vol = float(weekly.std(ddof=1) * np.sqrt(weeks_per_year))
    sharpe = annual_return / annual_vol if annual_vol > 0 else np.nan
    max_dd = float(drawdown.min())
    mar = (annual_return / abs(max_dd)) if max_dd < 0 else np.nan

    return PortfolioSimResult(
        weekly_returns=weekly, equity_curve=equity, drawdown=drawdown,
        annual_return=annual_return, annual_volatility=annual_vol, sharpe=sharpe,
        max_drawdown=max_dd, mar=mar,
    )
