"""
Statistics computation for the portfolio allocator.

Handles heterogeneous OOS windows by computing correlations and covariances on
pairwise overlap. Applies Ledoit-Wolf shrinkage to the resulting matrix to ensure
it's well-conditioned for optimization.
"""

from __future__ import annotations
from dataclasses import dataclass
from typing import Optional
import numpy as np
import pandas as pd


WEEKS_PER_YEAR = 52


@dataclass
class StrategyStatistics:
    """Per-strategy summary statistics (annualized)."""
    ticker: str
    n_weeks: int
    mean_return: float       # annualized expected return
    volatility: float        # annualized standard deviation
    sharpe: float            # mean / vol, no risk-free adjustment


@dataclass
class CorrelationEstimate:
    """A pairwise correlation with metadata about its statistical basis."""
    ticker_a: str
    ticker_b: str
    correlation: float
    n_obs: int               # number of overlapping weeks
    overlap_start: pd.Timestamp
    overlap_end: pd.Timestamp


def compute_strategy_stats(returns_panel: pd.DataFrame) -> pd.DataFrame:
    """
    Compute annualized return statistics per strategy on its own (non-NaN) history.

    Each strategy uses its own OOS window for vol and mean estimation; no overlap
    requirement here since these are single-strategy statistics.
    """
    rows = []
    for col in returns_panel.columns:
        series = returns_panel[col].dropna()
        n = len(series)
        if n == 0:
            continue

        mean_weekly = series.mean()
        std_weekly = series.std(ddof=1)

        annual_mean = mean_weekly * WEEKS_PER_YEAR
        annual_vol = std_weekly * np.sqrt(WEEKS_PER_YEAR)
        sharpe = annual_mean / annual_vol if annual_vol > 0 else np.nan

        rows.append(StrategyStatistics(
            ticker=col,
            n_weeks=n,
            mean_return=annual_mean,
            volatility=annual_vol,
            sharpe=sharpe,
        ))

    return pd.DataFrame([s.__dict__ for s in rows]).set_index('ticker')


def pairwise_overlap_correlations(returns_panel: pd.DataFrame) -> tuple[pd.DataFrame, pd.DataFrame]:
    """
    Compute correlation matrix using pairwise overlap.

    Returns:
        corr: NxN correlation matrix (with 1.0 on diagonal)
        n_obs: NxN matrix of overlapping observation counts

    For each pair (i,j), uses only weeks where both i and j have non-NaN returns.
    This means different cells in the matrix are estimated on different subsets
    of data. Diagonal is exactly 1.0.

    The resulting matrix may not be positive semi-definite if OOS windows are
    very different. Callers that need a PSD matrix (e.g. for optimization) should
    apply shrinkage afterwards.
    """
    cols = returns_panel.columns
    n = len(cols)
    corr = pd.DataFrame(np.eye(n), index=cols, columns=cols)
    n_obs = pd.DataFrame(np.zeros((n, n), dtype=int), index=cols, columns=cols)

    for i, a in enumerate(cols):
        n_obs.loc[a, a] = returns_panel[a].notna().sum()
        for j, b in enumerate(cols):
            if j <= i:
                continue
            both = returns_panel[[a, b]].dropna()
            if len(both) < 2:
                # Insufficient overlap - leave correlation undefined (0 is conservative)
                corr.loc[a, b] = 0.0
                corr.loc[b, a] = 0.0
                n_obs.loc[a, b] = n_obs.loc[b, a] = len(both)
                continue
            r = both[a].corr(both[b])
            if np.isnan(r):
                r = 0.0
            corr.loc[a, b] = r
            corr.loc[b, a] = r
            n_obs.loc[a, b] = n_obs.loc[b, a] = len(both)

    return corr, n_obs


def ledoit_wolf_shrinkage(corr: pd.DataFrame, intensity: Optional[float] = None) -> pd.DataFrame:
    """
    Apply Ledoit-Wolf-style shrinkage toward a constant-correlation target.

    The constant-correlation target sets all off-diagonal entries to the average
    pairwise correlation. Shrinking toward this target produces a well-conditioned
    matrix that's PSD and stable for optimization.

    If intensity is None, uses 0.2 (a moderate default - LW optimal intensity
    requires assumptions about the underlying data distribution we don't have here).
    """
    if intensity is None:
        intensity = 0.2

    intensity = max(0.0, min(1.0, intensity))

    # Average off-diagonal correlation (the shrinkage target)
    off_diag = corr.values[~np.eye(len(corr), dtype=bool)]
    avg_corr = float(np.mean(off_diag)) if len(off_diag) > 0 else 0.0

    n = len(corr)
    target = np.full((n, n), avg_corr)
    np.fill_diagonal(target, 1.0)

    shrunk = (1 - intensity) * corr.values + intensity * target

    # Re-enforce diagonal = 1 exactly (rounding-safe)
    np.fill_diagonal(shrunk, 1.0)

    return pd.DataFrame(shrunk, index=corr.index, columns=corr.columns)


def make_covariance_matrix(corr: pd.DataFrame, stats: pd.DataFrame) -> pd.DataFrame:
    """
    Convert a correlation matrix + per-strategy volatilities into a covariance matrix.

    Sigma_ij = corr_ij * vol_i * vol_j
    """
    vols = stats.loc[corr.index, 'volatility'].values
    vol_outer = np.outer(vols, vols)
    cov = corr.values * vol_outer
    return pd.DataFrame(cov, index=corr.index, columns=corr.columns)


def common_overlap_window(returns_panel: pd.DataFrame) -> tuple[pd.Timestamp, pd.Timestamp, int]:
    """
    Find the time window where ALL strategies have non-NaN data.

    Used to compute a 'high-confidence' version of the correlation matrix that
    uses only the common-overlap period. Returns (start, end, n_weeks).
    """
    no_nan = returns_panel.dropna(how='any')
    if len(no_nan) == 0:
        # No common period - return a degenerate window
        return returns_panel.index.min(), returns_panel.index.min(), 0
    return no_nan.index.min(), no_nan.index.max(), len(no_nan)


def common_overlap_correlations(returns_panel: pd.DataFrame) -> tuple[pd.DataFrame, int]:
    """
    Correlation matrix computed on ONLY the common-overlap window across all strategies.

    More conservative than pairwise_overlap_correlations: all cells use the same
    (typically shorter) subset of data, producing a fully consistent matrix at
    the cost of throwing away non-overlapping data.
    """
    common = returns_panel.dropna(how='any')
    if len(common) < 2:
        # Fall back to identity if no overlap
        return pd.DataFrame(np.eye(len(returns_panel.columns)),
                            index=returns_panel.columns,
                            columns=returns_panel.columns), 0
    return common.corr(), len(common)
