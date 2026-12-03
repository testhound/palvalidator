"""
Output generation: writes the various CSV and Markdown deliverables.
"""

from __future__ import annotations
from pathlib import Path
import pandas as pd
import numpy as np


def write_allocation_csv(output_dir: Path, allocations: pd.DataFrame, capital: float) -> Path:
    """
    Write per-strategy allocation summary as CSV.

    Columns: ticker, equal_weight, inverse_vol, risk_parity, risk_parity_constrained,
             dollars_at_capital
    """
    df = allocations.copy()
    df['dollars'] = (df['risk_parity_constrained'] * capital).round(2)
    path = output_dir / 'allocations.csv'
    df.to_csv(path, index_label='ticker')
    return path


def write_correlation_csv(output_dir: Path, corr: pd.DataFrame, n_obs: pd.DataFrame) -> tuple[Path, Path]:
    """Write correlation matrix and sample-size matrix as separate CSVs."""
    p1 = output_dir / 'correlations.csv'
    p2 = output_dir / 'correlation_sample_sizes.csv'
    corr.round(4).to_csv(p1, index_label='ticker')
    n_obs.to_csv(p2, index_label='ticker')
    return p1, p2


def write_risk_contributions_csv(output_dir: Path, contributions: pd.DataFrame) -> Path:
    """Write risk contributions per allocation method."""
    path = output_dir / 'risk_contributions.csv'
    contributions.round(4).to_csv(path, index_label='ticker')
    return path


def write_equity_curve_csv(output_dir: Path, equity_curves: dict[str, pd.Series]) -> Path:
    """Write simulated equity curves for each allocation method."""
    df = pd.DataFrame(equity_curves)
    path = output_dir / 'portfolio_equity.csv'
    df.to_csv(path, index_label='week_end')
    return path


def write_report_md(output_dir: Path, context: dict) -> Path:
    """
    Build the human-readable markdown report.

    `context` is a dict with all the bits to render. See main.run() for the
    fields it provides.
    """
    lines = []
    a = lines.append

    a("# Portfolio Allocation Report")
    a("")
    a(f"**Total capital:** ${context['capital']:,.0f}")
    a(f"**Allocation method used for deployment:** {context['method']}")
    a(f"**Number of strategies:** {len(context['strategies_summary'])}")
    a(f"**Common-overlap period:** {context['common_overlap_start']} to {context['common_overlap_end']} ({context['common_overlap_weeks']} weeks)")
    a("")

    a("## Strategy Summary")
    a("")
    a(_df_to_md_table(context['strategies_summary']))
    a("")

    a("## Recommended Allocation")
    a("")
    a(_df_to_md_table(context['final_allocation']))
    a("")
    a("**Notes on the columns:**")
    a("")
    a("- `equal_weight`: 1/N baseline, for reference only")
    a("- `inverse_vol`: weights ∝ 1/volatility, ignores correlations")
    a("- `risk_parity`: equal risk contribution per strategy (unconstrained)")
    a("- `risk_parity_constrained`: risk parity with min/max weight limits applied")
    a("- `risk_parity_common_overlap`: risk parity computed using only the common-overlap period across all strategies (high-confidence check)")
    a("- `dollars`: dollar allocation under risk_parity_constrained × capital")
    a("")

    a("## Allocation Method Comparison")
    a("")
    a("Portfolio-level statistics under each method (annualized):")
    a("")
    a(_df_to_md_table(context['method_comparison']))
    a("")

    a("## Risk Contributions (Constrained Risk Parity)")
    a("")
    a("Each strategy's share of total portfolio variance:")
    a("")
    a(_df_to_md_table(context['risk_contributions_table']))
    a("")

    a("## Correlation Structure")
    a("")
    a(f"Pairwise correlation matrix (computed on pairwise-overlap data, with Ledoit-Wolf shrinkage applied for optimization):")
    a("")
    a(_df_to_md_table(context['correlation_display'].round(2)))
    a("")
    a("**Sample sizes** (overlapping weeks per pair):")
    a("")
    a(_df_to_md_table(context['n_obs_display']))
    a("")
    a("Cells with low sample counts (< ~100) indicate correlations with high uncertainty - these allocations should be treated as approximate.")
    a("")

    a("## Robustness Check")
    a("")
    a(_robustness_summary_md(context))
    a("")

    a("## Constraint Summary")
    a("")
    if context['min_weight'] is not None or context['max_weight'] is not None:
        if context['min_weight'] is not None:
            a(f"- Minimum weight per strategy: {context['min_weight']:.1%}")
        if context['max_weight'] is not None:
            a(f"- Maximum weight per strategy: {context['max_weight']:.1%}")
        a("")
        a("These constraints prevent operationally-impractical allocations (too small to trade efficiently) and concentration risk (too large to diversify).")
    else:
        a("No min/max weight constraints applied. Unconstrained allocations may include impractically-small weights.")
    a("")

    a("## Notes for Deployment")
    a("")
    a("- The `dollars` column shows initial dollar allocation per strategy. When a strategy's pattern triggers, deploy the full allocated amount to the trade.")
    a("- With `paltradehistory`'s one-share-per-trade convention, the actual share count per deployment is `dollars / current_price` at trade entry.")
    a("- Pyramid Level 0 (no pyramiding) is assumed. For Level 1+, divide each allocation by (1 + pyramid_level) to get per-slot capital, then deploy one slot per pattern fire.")
    a("- These weights should be rebalanced periodically (quarterly or annually) as strategy returns drift. Re-run this tool with updated trade logs to recompute.")
    a("")

    path = output_dir / 'report.md'
    path.write_text("\n".join(lines))
    return path


def _df_to_md_table(df: pd.DataFrame) -> str:
    """Render a pandas DataFrame as a Markdown table. Index is included as first column."""
    if df is None or len(df) == 0:
        return "_(empty)_"

    # Determine column names including index
    idx_name = df.index.name if df.index.name else 'index'
    cols = [idx_name] + list(df.columns)

    header = "| " + " | ".join(cols) + " |"
    sep = "|" + "|".join(["---"] * len(cols)) + "|"

    rows = []
    for idx, row in df.iterrows():
        cells = [str(idx)] + [_fmt_cell(v) for v in row]
        rows.append("| " + " | ".join(cells) + " |")

    return "\n".join([header, sep] + rows)


def _fmt_cell(v) -> str:
    if isinstance(v, float):
        if abs(v) < 1e-9:
            return "0"
        if abs(v) >= 100:
            return f"{v:,.1f}"
        if abs(v) >= 1:
            return f"{v:.3f}"
        return f"{v:.4f}"
    if isinstance(v, int):
        return f"{v:,d}"
    return str(v)


def _robustness_summary_md(context: dict) -> str:
    """Compare full-data weights vs common-overlap weights and flag disagreements."""
    full = context['final_allocation']['risk_parity_constrained']
    overlap = context['final_allocation'].get('risk_parity_common_overlap')
    if overlap is None:
        return "_(common-overlap version unavailable)_"

    diff = (full - overlap).abs()
    max_diff = diff.max()

    lines = []
    if max_diff < 0.02:
        lines.append("**The full-data and common-overlap allocations agree closely** (max weight difference < 2 percentage points). The recommended weights are robust to which portion of history is used.")
    elif max_diff < 0.05:
        lines.append(f"**Modest disagreement** between full-data and common-overlap allocations (max weight difference {max_diff:.1%}). Allocations are mostly robust; strategies with the largest disagreements are sensitive to short-sample correlations.")
    else:
        lines.append(f"**Significant disagreement** between full-data and common-overlap allocations (max weight difference {max_diff:.1%}). Some weights are driven heavily by short-sample correlations and should be treated cautiously.")
    lines.append("")
    lines.append("Strategies with largest differences:")
    lines.append("")
    top = diff.nlargest(min(5, len(diff)))
    lines.append("| ticker | full-data | common-overlap | difference |")
    lines.append("|---|---|---|---|")
    for ticker, d in top.items():
        f = full.loc[ticker]
        o = overlap.loc[ticker]
        lines.append(f"| {ticker} | {f:.1%} | {o:.1%} | {d:+.1%} |")

    return "\n".join(lines)
