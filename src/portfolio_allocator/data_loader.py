"""
Data loading for paltradehistory CSV files.

Reads one CSV per instrument from a directory, normalizes the data, and converts
per-trade records into weekly return series ready for portfolio analysis.
"""

from __future__ import annotations
from dataclasses import dataclass
from pathlib import Path
from typing import Dict, List, Optional
import re
import pandas as pd
import numpy as np


@dataclass
class StrategyTrades:
    """All trades for a single metastrategy (one instrument)."""
    ticker: str
    trades: pd.DataFrame  # columns: entry_date, exit_date, direction, pct_return, bars
    oos_start: pd.Timestamp
    oos_end: pd.Timestamp

    @property
    def num_trades(self) -> int:
        return len(self.trades)


def parse_trade_log_csv(path: Path) -> StrategyTrades:
    """
    Read one paltradehistory CSV. Tolerates the existing schema:
    Ticker, Direction, EntryDateTime, EntryPrice, ExitDate, ExitPrice,
    PercentReturn, BarsInPosition, PatternIndex, IndexDate
    """
    df = pd.read_csv(path)

    # Normalize column names (paltradehistory uses CamelCase).
    # ExitDateTime is preferred; ExitDate is accepted for backward compatibility
    # with older CSVs.
    required = {'Ticker', 'Direction', 'EntryDateTime', 'PercentReturn', 'BarsInPosition'}
    if 'ExitDateTime' in df.columns:
        exit_col = 'ExitDateTime'
    elif 'ExitDate' in df.columns:
        exit_col = 'ExitDate'
    else:
        raise ValueError(f"{path.name} is missing both ExitDateTime and ExitDate columns")

    missing = required - set(df.columns)
    if missing:
        raise ValueError(f"{path.name} is missing required columns: {missing}")

    # Parse dates (EntryDateTime has time; ExitDateTime/ExitDate both parse fine)
    df['entry_date'] = pd.to_datetime(df['EntryDateTime']).dt.normalize()
    df['exit_date'] = pd.to_datetime(df[exit_col]).dt.normalize()

    df['direction'] = df['Direction'].str.lower().map({'long': 1, 'short': -1})
    if df['direction'].isna().any():
        bad = df.loc[df['direction'].isna(), 'Direction'].unique()
        raise ValueError(f"{path.name} has unknown Direction values: {bad}")

    # PercentReturn in the CSV is the per-trade % return on deployed capital.
    # We store it as a decimal fraction (0.012 for 1.2%).
    df['pct_return'] = df['PercentReturn'].astype(float) / 100.0

    df['bars'] = df['BarsInPosition'].astype(int)

    ticker = df['Ticker'].iloc[0]
    if (df['Ticker'] != ticker).any():
        # Defensive: paltradehistory writes one ticker per file, but be tolerant
        raise ValueError(f"{path.name} contains multiple tickers")

    trades = df[['entry_date', 'exit_date', 'direction', 'pct_return', 'bars']].copy()
    trades = trades.sort_values('exit_date').reset_index(drop=True)

    return StrategyTrades(
        ticker=ticker,
        trades=trades,
        oos_start=trades['entry_date'].min(),
        oos_end=trades['exit_date'].max(),
    )


def discover_trade_logs(logs_dir: Path) -> List[Path]:
    """
    Find all paltradehistory CSV files in the directory. The existing naming
    convention is '<TICKER>_<pyramid_info>_<DATE>_<TIME>.csv'. We accept any
    .csv file but warn if filenames don't follow the convention.
    """
    if not logs_dir.exists():
        raise FileNotFoundError(f"Trade logs directory not found: {logs_dir}")

    csvs = sorted(logs_dir.glob('*.csv'))
    if not csvs:
        raise FileNotFoundError(f"No CSV files in {logs_dir}")

    return csvs


def load_all_strategies(logs_dir: Path) -> Dict[str, StrategyTrades]:
    """
    Load all trade-log CSVs from a directory.

    If multiple CSVs exist for the same ticker (e.g. multiple timestamped runs),
    use the most recent one based on file mtime.
    """
    csvs = discover_trade_logs(logs_dir)

    # Group by ticker, picking most recent file per ticker
    by_ticker: Dict[str, Path] = {}
    for path in csvs:
        try:
            df_head = pd.read_csv(path, nrows=1)
            if 'Ticker' not in df_head.columns:
                continue
            ticker = df_head['Ticker'].iloc[0]
        except Exception:
            continue

        if ticker not in by_ticker or path.stat().st_mtime > by_ticker[ticker].stat().st_mtime:
            by_ticker[ticker] = path

    strategies: Dict[str, StrategyTrades] = {}
    for ticker, path in by_ticker.items():
        strategies[ticker] = parse_trade_log_csv(path)

    return strategies


def trades_to_weekly_returns(strategy: StrategyTrades) -> pd.Series:
    """
    Convert per-trade returns into a weekly return series indexed by ISO-week end.

    Each trade's return is assigned to the week of its exit_date. Multiple trades
    in the same week are combined as (1+r1)*(1+r2)*... - 1 (compound assumption,
    which approximates the actual portfolio behavior of one-share-per-trade backtests).

    Weeks with no trade exits are included with zero return. The series spans from
    the first trade's entry week to the last trade's exit week.
    """
    trades = strategy.trades
    if len(trades) == 0:
        return pd.Series(dtype=float)

    # Assign each trade to its exit week (Friday-ending)
    trades = trades.copy()
    trades['week_end'] = trades['exit_date'] + pd.offsets.Week(weekday=4) - pd.offsets.Week(weekday=4)
    # Simpler: use ISO week
    trades['week_end'] = trades['exit_date'].dt.to_period('W-FRI').dt.end_time.dt.normalize()

    # Compound per-trade returns within each week
    def compound(returns: pd.Series) -> float:
        return float(np.prod(1.0 + returns.values) - 1.0)

    weekly_pnl = trades.groupby('week_end')['pct_return'].apply(compound)

    # Build full weekly index from first entry week to last exit week
    start_week = (strategy.oos_start.to_period('W-FRI').end_time).normalize()
    end_week = (strategy.oos_end.to_period('W-FRI').end_time).normalize()
    full_index = pd.date_range(start=start_week, end=end_week, freq='W-FRI')

    return weekly_pnl.reindex(full_index, fill_value=0.0).rename(strategy.ticker)


def build_returns_panel(strategies: Dict[str, StrategyTrades]) -> pd.DataFrame:
    """
    Build a panel of weekly returns: rows = weeks, columns = tickers.

    Missing values (weeks before a strategy's OOS start, or after its OOS end)
    are NaN rather than zero - this lets downstream code distinguish "no trade
    that week" (0) from "strategy not active" (NaN).
    """
    series_list = []
    for ticker, strat in strategies.items():
        weekly = trades_to_weekly_returns(strat)
        series_list.append(weekly)

    panel = pd.concat(series_list, axis=1)
    panel.index.name = 'week_end'
    return panel


def summarize_strategies(strategies: Dict[str, StrategyTrades]) -> pd.DataFrame:
    """One-row-per-strategy summary table for diagnostic output."""
    rows = []
    for ticker, s in strategies.items():
        rows.append({
            'ticker': ticker,
            'oos_start': s.oos_start.strftime('%Y-%m-%d'),
            'oos_end': s.oos_end.strftime('%Y-%m-%d'),
            'years': round((s.oos_end - s.oos_start).days / 365.25, 1),
            'num_trades': s.num_trades,
            'trades_per_year': round(s.num_trades / ((s.oos_end - s.oos_start).days / 365.25), 1) if s.num_trades > 0 else 0,
            'pct_long': round(100 * (s.trades['direction'] == 1).mean(), 1) if s.num_trades > 0 else 0,
            'mean_return_pct': round(100 * s.trades['pct_return'].mean(), 3) if s.num_trades > 0 else 0,
            'median_bars': int(s.trades['bars'].median()) if s.num_trades > 0 else 0,
        })
    return pd.DataFrame(rows).sort_values('ticker').reset_index(drop=True)
