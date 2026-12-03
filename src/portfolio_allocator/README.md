# Portfolio Allocator

A Python tool for computing risk-aware portfolio weights across multiple metastrategies
from per-trade backtest CSVs.

## Purpose

Given trade-by-trade CSV exports from `paltradehistory` for N instruments, this tool computes
recommended portfolio allocation weights using volatility and correlation analysis. It
handles heterogeneous OOS date windows correctly, produces multiple allocation methods for
comparison, and provides diagnostic information about the statistical confidence of its
recommendations.

## Input Format

CSV files matching the schema produced by `paltradehistory`:

```
Ticker,Direction,EntryDateTime,EntryPrice,ExitDate,ExitPrice,PercentReturn,BarsInPosition,PatternIndex,IndexDate
SPY,Long,2010-03-15 09:30:00,115.42,2010-03-17,116.83,1.22,2,42,20100301
```

One CSV per instrument. The tool scans a directory and processes all matching files.

## Usage

```bash
python -m portfolio_allocator \
    --logs-dir trade_logs/ \
    --capital 100000 \
    --output report/ \
    --method risk_parity \
    --min-weight 0.03 \
    --max-weight 0.25
```

## Output

The tool produces:

- `allocations.csv`: recommended weights and dollar allocations per strategy
- `correlations.csv`: pairwise correlation matrix with sample-size info
- `risk_contributions.csv`: each strategy's contribution to portfolio variance
- `portfolio_equity.csv`: simulated equity curve under recommended weights
- `report.md`: human-readable summary with all of the above plus diagnostics

## Allocation Methods

- **equal_weight**: 1/N baseline for comparison
- **inverse_vol**: weights proportional to 1/volatility (ignores correlations)
- **risk_parity**: equal risk contribution per strategy (accounts for correlations)
- **min_variance**: minimizes total portfolio variance (often produces extreme weights)

All methods respect optional min/max weight constraints.

## Design Notes

- Returns are computed as **weekly aggregates** of per-trade P&L, with zero-return weeks for
  inactive periods. This captures correlation structure correctly even when strategies trade
  at different frequencies.
- Correlations are computed on **pairwise overlap** of OOS periods (each pair uses as much
  data as both strategies have). The matrix is regularized via **Ledoit-Wolf shrinkage**
  before optimization to handle the resulting non-stationarity.
- Each pairwise correlation reports its **sample size** so you can assess which numbers
  to trust most.
- A **high-confidence** version of weights (using only the common-overlap period across
  all strategies) is computed alongside the full-data version. Agreement between the two
  indicates robust weights; disagreement flags strategies whose allocations depend on
  short-sample correlations.
