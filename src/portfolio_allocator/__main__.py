"""
Portfolio allocator - command-line interface.

Usage:
    python -m portfolio_allocator --logs-dir trade_logs/ --capital 100000 --output report/

Reads all paltradehistory CSVs from --logs-dir, computes recommended portfolio
weights using multiple methods, and writes a report and supporting CSVs to
--output.
"""

from __future__ import annotations
import argparse
import sys
from pathlib import Path
import pandas as pd
import numpy as np

from . import data_loader as dl
from . import statistics as stx
from . import allocation as alloc
from . import simulation as sim
from . import reporting as report


def parse_args() -> argparse.Namespace:
    p = argparse.ArgumentParser(
        description="Portfolio allocation from paltradehistory CSVs.",
        formatter_class=argparse.ArgumentDefaultsHelpFormatter,
    )
    p.add_argument('--logs-dir', type=Path, required=True,
                   help='Directory containing one paltradehistory CSV per instrument')
    p.add_argument('--capital', type=float, default=100_000.0,
                   help='Total portfolio capital in dollars')
    p.add_argument('--output', type=Path, default=Path('./report'),
                   help='Output directory for the report and CSV files')
    p.add_argument('--method', type=str, default='risk_parity',
                   choices=['equal_weight', 'inverse_vol', 'risk_parity', 'min_variance'],
                   help='Allocation method to use for final dollar allocations')
    p.add_argument('--min-weight', type=float, default=0.03,
                   help='Minimum weight per strategy (0 to disable)')
    p.add_argument('--max-weight', type=float, default=0.25,
                   help='Maximum weight per strategy (1.0 to disable)')
    p.add_argument('--shrinkage', type=float, default=0.2,
                   help='Ledoit-Wolf shrinkage intensity for correlation matrix (0 = no shrinkage, 1 = full shrinkage to average-correlation target)')
    return p.parse_args()


def run(args: argparse.Namespace) -> None:
    print(f"Loading trade logs from {args.logs_dir}...")
    strategies = dl.load_all_strategies(args.logs_dir)
    print(f"  Loaded {len(strategies)} strategies: {sorted(strategies.keys())}")

    summary = dl.summarize_strategies(strategies).set_index('ticker')
    print("\nStrategy summary:")
    print(summary.to_string())
    print()

    # Convert per-trade data to weekly returns
    returns_panel = dl.build_returns_panel(strategies)
    print(f"Returns panel: {returns_panel.shape[0]} weeks x {returns_panel.shape[1]} strategies")
    print(f"  Earliest week: {returns_panel.index.min().date()}")
    print(f"  Latest week:   {returns_panel.index.max().date()}")

    common_start, common_end, common_weeks = stx.common_overlap_window(returns_panel)
    print(f"  Common-overlap window: {common_start.date()} to {common_end.date()} ({common_weeks} weeks)")

    # Single-strategy statistics
    stats = stx.compute_strategy_stats(returns_panel)

    # Full-data pairwise overlap correlations
    print("\nComputing pairwise-overlap correlations...")
    corr_full, n_obs = stx.pairwise_overlap_correlations(returns_panel)

    # Apply shrinkage for optimization-grade matrix
    corr_full_shrunk = stx.ledoit_wolf_shrinkage(corr_full, intensity=args.shrinkage)
    cov_full = stx.make_covariance_matrix(corr_full_shrunk, stats)

    # Common-overlap correlations (robustness check)
    corr_common, _ = stx.common_overlap_correlations(returns_panel)
    corr_common_shrunk = stx.ledoit_wolf_shrinkage(corr_common, intensity=args.shrinkage)
    cov_common = stx.make_covariance_matrix(corr_common_shrunk, stats)

    # Compute weights under each method
    print("\nComputing allocations under each method...")
    tickers = list(stats.index)

    w_equal = alloc.equal_weight(tickers).rename('equal_weight')
    w_invvol = alloc.inverse_volatility(stats).rename('inverse_vol')
    w_rp_full = alloc.risk_parity(cov_full).rename('risk_parity')
    w_rp_full_constrained = alloc.apply_weight_constraints(
        w_rp_full, min_weight=args.min_weight, max_weight=args.max_weight
    ).rename('risk_parity_constrained')
    w_rp_common = alloc.risk_parity(cov_common).rename('risk_parity_common_overlap')
    w_rp_common_constrained = alloc.apply_weight_constraints(
        w_rp_common, min_weight=args.min_weight, max_weight=args.max_weight
    )
    w_minvar = alloc.min_variance(cov_full).rename('min_variance')

    allocation_df = pd.concat([
        w_equal, w_invvol, w_rp_full, w_rp_full_constrained,
        w_rp_common_constrained.rename('risk_parity_common_overlap'),
        w_minvar,
    ], axis=1)

    # Pick the deployed method
    deployed_method_map = {
        'equal_weight': w_equal,
        'inverse_vol': w_invvol,
        'risk_parity': w_rp_full_constrained,
        'min_variance': w_minvar,
    }
    deployed = deployed_method_map[args.method].copy().rename('deployed')

    # Risk contributions table (only for the methods that produce them meaningfully)
    rc_eq = alloc.risk_contributions(w_equal, cov_full).rename('equal_weight')
    rc_iv = alloc.risk_contributions(w_invvol, cov_full).rename('inverse_vol')
    rc_rp = alloc.risk_contributions(w_rp_full_constrained, cov_full).rename('risk_parity_constrained')
    rc_df = pd.concat([rc_eq, rc_iv, rc_rp], axis=1)

    # Simulate each method's portfolio
    print("\nSimulating portfolio behavior under each method...")
    sims = {}
    method_stats_rows = []
    for name, w in [
        ('equal_weight', w_equal),
        ('inverse_vol', w_invvol),
        ('risk_parity', w_rp_full),
        ('risk_parity_constrained', w_rp_full_constrained),
        ('risk_parity_common_overlap', w_rp_common_constrained),
        ('min_variance', w_minvar),
    ]:
        r = sim.simulate_portfolio(returns_panel, w)
        sims[name] = r
        method_stats_rows.append({
            'method': name,
            'annual_return': r.annual_return,
            'annual_vol': r.annual_volatility,
            'sharpe': r.sharpe,
            'max_drawdown': r.max_drawdown,
            'mar': r.mar,
        })
    method_comparison = pd.DataFrame(method_stats_rows).set_index('method')

    # Write outputs
    args.output.mkdir(parents=True, exist_ok=True)
    print(f"\nWriting outputs to {args.output}/")

    report.write_allocation_csv(args.output, allocation_df, args.capital)
    report.write_correlation_csv(args.output, corr_full, n_obs)
    report.write_risk_contributions_csv(args.output, rc_df)
    report.write_equity_curve_csv(args.output, {k: v.equity_curve for k, v in sims.items()})

    # Build report context
    final_alloc = allocation_df.copy()
    final_alloc['dollars'] = (final_alloc['risk_parity_constrained'] * args.capital).round(2)

    risk_contributions_table = rc_df.copy()

    context = {
        'capital': args.capital,
        'method': args.method,
        'min_weight': args.min_weight if args.min_weight > 0 else None,
        'max_weight': args.max_weight if args.max_weight < 1.0 else None,
        'common_overlap_start': common_start.date().isoformat(),
        'common_overlap_end': common_end.date().isoformat(),
        'common_overlap_weeks': common_weeks,
        'strategies_summary': summary,
        'final_allocation': final_alloc,
        'method_comparison': method_comparison,
        'risk_contributions_table': risk_contributions_table,
        'correlation_display': corr_full,
        'n_obs_display': n_obs,
    }
    report_path = report.write_report_md(args.output, context)
    print(f"\nReport written to: {report_path}")
    print(f"\nDeployed method: {args.method}")
    print(f"\nFinal dollar allocations:")
    deployed_dollars = (deployed * args.capital).round(2)
    print(deployed_dollars.to_string())
    print(f"\nTotal allocated: ${deployed_dollars.sum():,.2f} ({100*deployed.sum():.1f}% of capital)")


def main():
    args = parse_args()
    try:
        run(args)
    except FileNotFoundError as e:
        print(f"Error: {e}", file=sys.stderr)
        sys.exit(1)
    except Exception as e:
        print(f"Error: {e}", file=sys.stderr)
        raise


if __name__ == '__main__':
    main()
