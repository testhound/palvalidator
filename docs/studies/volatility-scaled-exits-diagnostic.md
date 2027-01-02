# Volatility-scaled exits: a diagnostic on the discovery period

A scratch diagnostic, not a validation test: no p-values, no edge claims. It asks whether exits that scale with
current volatility behave more consistently from year to year than palsetup's fixed percent exits. It reads only the
discovery period, so the validation years stay unused for this design question.

## Why

palsetup sets each market's target and stop once, as percents, from the in-sample volatility. In the validation years
volatility was far from that level. Daily volatility in each year over the in-sample volatility, median across the 22
markets:

| 2017 | 2018 | 2019 | 2020 | 2021 | 2022 | 2023 |
|---|---|---|---|---|---|---|
| 0.44 | 0.71 | 0.59 | 1.48 | 0.70 | 1.01 | 0.68 |

So in 2017 the exits were more than twice the market's typical moves, and in 2020 they were too tight.

## Method

- **Patterns:** the three committed families: 1-day (`cross-market-family.tsv`, max hold 8), H5 and H10
  (`longer-horizon-family-H5.tsv`, `-H10.tsv`, max holds 20 and 40). Each is run on all 22 markets.
- **Period:** 2007-04-18 to 2016-12-30, the cross-market studies' common discovery span.
- **Simulation:** DESIGN.md 3.6 with same-day exits, the maximum hold and production's one-position rule (a signal is
  taken only at or after the previous trade's exit bar). It reproduces palsearch's trade counts exactly for 99.8–99.9%
  of about 42,000 discovery patterns on XLI, GLD and EWZ, and is never off by more than one trade.
- **Exit versions,** per market, horizon N and side:
  - A: palsetup's exits as used (conservative bounds);
  - B: fixed percent, point estimates: q90 − q50 and q50 − q10 of the forward N-day close-to-close return;
  - C: volatility-scaled: the same widths of z = forward N-day return / (ATR20% at the signal × √N), applied at each
    signal as k × ATR20% × √N. The ATR uses bars up to the signal only.

  B and C are calibrated on the same period and differ only in the scaling.
- **Tool:** `vh_study.py` (Python, outside the repo).

## Results

Range across the ten years:

| Family | Time exits, B | Time exits, C | Target hit, B | Target hit, C | Trade return SD, B | Trade return SD, C |
|---|---|---|---|---|---|---|
| 1-day | 0.2–14.1% | 1.2–2.6% | 47.6–59.1% | 53.1–58.4% | 1.88–1.98% | 1.47–4.38% |
| H5 | 3.0–32.5% | 5.7–17.0% | 34.5–57.7% | 42.7–58.3% | 3.74–4.42% | 3.06–8.50% |
| H10 | 2.0–27.3% | 3.7–20.2% | 35.7–61.5% | 40.3–62.0% | 5.10–6.14% | 4.24–10.65% |

- **Calm years.** With fixed exits, 27–33% of H5 and H10 trades ended on the time exit in 2013–2014; scaled exits cut
  that to 4–10%. At the 1-day horizon the mean holding time is about 2 bars in every year with scaled exits, against
  0.9–3.8 with fixed.
- **2008 at the longer horizons.** Scaled exits raised time exits in 2008 from 2–4% to 17–20%: after a volatility
  spike, the 20-day ATR set targets wider than the market moved over the next one or two weeks. Volatility that falls
  back after spikes and crash-period reversals (N-day moves smaller than √N × the daily range) are the likely reasons.
- **Risk per trade.** Fixed exits keep the spread of trade returns nearly constant across years; scaled exits let it
  follow the market, about threefold.
- **A against B.** palsetup's conservative bounds behave like the point estimates from year to year; they only shift
  outcomes by about 3–5 points towards target hits, since their targets are smaller.

## Conclusions

1. Volatility scaling makes the outcome mix consistent at the 1-day horizon and much more consistent at 5 and 10 days.
2. For 1–2 week horizons a slower or blended volatility estimate (e.g. a 60-day ATR, or short- and long-run volatility
   mixed) should be tested against the 20-day ATR on this same diagnostic.
3. Scaled exits make risk per trade follow volatility, so position sizes would need to shrink as volatility rises.
4. Before any validation test with scaled exits, the permutation test's calibration must be checked on synthetic data
   that keeps volatility clustering: N1 removes it, so on synthetic data scaled exits barely vary, while on real data
   they widen the spread of the statistic.
5. Scaled exits would change the backtester, palsearch's simulation and the pattern file format; nothing here changes
   them.
