"""
Portfolio allocation algorithms.

All methods take a covariance matrix and per-strategy statistics and produce a
vector of weights summing to 1.0. Optional min/max weight constraints are applied
via simple projection (clip and renormalize).
"""

from __future__ import annotations
from typing import Optional
import numpy as np
import pandas as pd
from scipy.optimize import minimize


def equal_weight(tickers: list[str]) -> pd.Series:
    """Trivial 1/N baseline."""
    n = len(tickers)
    return pd.Series(1.0 / n, index=tickers)


def inverse_volatility(stats: pd.DataFrame) -> pd.Series:
    """
    Weights proportional to 1/volatility.

    w_i = (1/sigma_i) / sum(1/sigma_j)

    Does not account for correlations. Each strategy contributes equal risk
    *as if uncorrelated*. Tends to over-allocate to highly-correlated low-vol
    strategies (their combined exposure is concentrated even when individual
    weights look balanced).
    """
    vols = stats['volatility']
    inv_vol = 1.0 / vols
    return inv_vol / inv_vol.sum()


def risk_parity(cov: pd.DataFrame, max_iter: int = 200, tol: float = 1e-8) -> pd.Series:
    """
    Equal risk contribution allocation.

    Each strategy's contribution to total portfolio variance is equal:
        w_i * (Sigma w)_i = w_j * (Sigma w)_j  for all i, j

    Solved via the standard cyclical coordinate descent algorithm from
    Maillard, Roncalli, Teiletche (2010).
    """
    cols = cov.columns
    n = len(cols)
    Sigma = cov.values

    # Start from inverse-volatility weights
    vols = np.sqrt(np.diag(Sigma))
    w = 1.0 / vols
    w = w / w.sum()

    for iteration in range(max_iter):
        w_prev = w.copy()

        # Cyclical coordinate update toward equal risk contribution
        portfolio_var = float(w @ Sigma @ w)
        if portfolio_var <= 0:
            break
        target_rc = portfolio_var / n  # equal risk contribution

        for i in range(n):
            # Risk contribution of asset i is w_i * (Sigma w)_i.
            # Solve for w_i such that w_i * (Sigma w)_i = target_rc.
            # (Sigma w)_i = a_i * w_i + b_i  where a_i = Sigma_ii, b_i = sum_{j!=i} Sigma_ij w_j
            a_i = Sigma[i, i]
            b_i = float(Sigma[i, :] @ w) - a_i * w[i]
            # w_i * (a_i * w_i + b_i) = target_rc
            # a_i * w_i^2 + b_i * w_i - target_rc = 0
            disc = b_i * b_i + 4 * a_i * target_rc
            if disc < 0 or a_i <= 0:
                continue
            w[i] = (-b_i + np.sqrt(disc)) / (2 * a_i)

        # Renormalize to sum to 1
        if w.sum() <= 0:
            break
        w = w / w.sum()

        if np.max(np.abs(w - w_prev)) < tol:
            break

    return pd.Series(w, index=cols)


def min_variance(cov: pd.DataFrame, allow_short: bool = False) -> pd.Series:
    """
    Minimum-variance portfolio: minimize w' Sigma w subject to sum(w) = 1.

    Often produces extreme weights (highly concentrated in the lowest-vol
    strategy). Mainly useful as a sanity-check baseline.
    """
    cols = cov.columns
    n = len(cols)
    Sigma = cov.values

    def objective(w):
        return float(w @ Sigma @ w)

    def grad(w):
        return 2 * Sigma @ w

    constraints = [{'type': 'eq', 'fun': lambda w: w.sum() - 1.0}]
    bounds = None if allow_short else [(0.0, 1.0)] * n
    w0 = np.full(n, 1.0 / n)

    result = minimize(objective, w0, jac=grad, method='SLSQP',
                      bounds=bounds, constraints=constraints,
                      options={'maxiter': 500, 'ftol': 1e-10})

    if not result.success:
        # Fall back to equal weight if optimizer fails
        return pd.Series(1.0 / n, index=cols)

    w = np.clip(result.x, 0, None)
    if w.sum() <= 0:
        return pd.Series(1.0 / n, index=cols)
    w = w / w.sum()
    return pd.Series(w, index=cols)


def apply_weight_constraints(weights: pd.Series,
                              min_weight: Optional[float] = None,
                              max_weight: Optional[float] = None,
                              max_iter: int = 50) -> pd.Series:
    """
    Apply min/max weight constraints by iterative clipping + renormalization.

    This is an approximate projection - the result satisfies the constraints
    but isn't the optimal constrained portfolio. Good enough for practical
    deployment when the unconstrained weights are already reasonable.
    """
    if min_weight is None and max_weight is None:
        return weights

    w = weights.copy()
    for _ in range(max_iter):
        w_prev = w.copy()

        if max_weight is not None:
            w = w.clip(upper=max_weight)
        if min_weight is not None:
            # Only enforce min_weight on strategies with non-trivial allocations
            # to avoid forcing weight on essentially-excluded strategies
            w = w.where(w > 1e-6, 0.0)
            w = w.where(w == 0.0, w.clip(lower=min_weight))

        total = w.sum()
        if total > 0:
            w = w / total

        if np.allclose(w.values, w_prev.values, atol=1e-9):
            break

    return w


def risk_contributions(weights: pd.Series, cov: pd.DataFrame) -> pd.Series:
    """
    Compute each strategy's contribution to total portfolio variance.

    RC_i = w_i * (Sigma w)_i / (w' Sigma w)

    Sums to 1.0. For a risk-parity portfolio, all RC_i = 1/N.
    """
    w = weights.values
    Sigma = cov.loc[weights.index, weights.index].values
    portfolio_var = float(w @ Sigma @ w)
    if portfolio_var <= 0:
        return pd.Series(np.nan, index=weights.index)
    marginal = Sigma @ w
    rc = w * marginal / portfolio_var
    return pd.Series(rc, index=weights.index)


def portfolio_volatility(weights: pd.Series, cov: pd.DataFrame) -> float:
    """Annualized portfolio volatility under the given weights."""
    w = weights.values
    Sigma = cov.loc[weights.index, weights.index].values
    return float(np.sqrt(w @ Sigma @ w))


def portfolio_expected_return(weights: pd.Series, stats: pd.DataFrame) -> float:
    """Annualized portfolio expected return (linear in weights)."""
    means = stats.loc[weights.index, 'mean_return']
    return float((weights * means).sum())
