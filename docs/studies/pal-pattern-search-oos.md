# PAL pattern search: out-of-sample study (final summary)

**Period of work:** 2026-12-09 to 2026-12-11. **Status:** closed.

**Outcome:** the PAL-style pattern search, validated with palvalidator, shows no forward edge.
- The meta-strategies it accepts did not beat buy-and-hold or random entries going forward.
- The validation windows show no excess of small p-values once the permutation test is calibrated.
- A pre-registered screen of six exit variants found no signal in any cell or side.

This line of work stops here. Masters adjusted testing, the first anchor's 8- and 9-year windows ("item 5") and the
European confirmation family are closed, not on hold.

All results were produced in scratch directories and are not in the repository; section 10 lists them.

## 1. The question

The study asked how long the out-of-sample (validation) period must be. It used development markets that will never
be traded, so their data could be used freely for method decisions.

Three questions were decided before any result:

1. **The gap.** How does the gap between the in-window result and the forward result shrink as the window lengthens,
   in years and in out-of-sample trades?
2. **The corrected bound.** Does the selection-corrected bound predict the forward return? How often is the forward
   return at or above it, by window length?
3. **The shortest window.** What is the shortest window, in years and as a minimum trade count, at which
   meta-strategies that pass also clear the hurdle going forward in most markets?

A decision rule was also stated before the full study's results: *trade only if the selection-corrected level-0 bound
clears the hurdle* (recorded in `STUDY_PLAN_end_anchored.txt`).

The first results raised a broader question: does the pipeline find strategies with a forward edge at all? The rest
of the study answered that one: the random-entry baselines, the permutation-test calibration and the exit-variant
screen.

## 2. Data and windows

- **Markets:** EFA, EWW, KRE, MDY, XLB, XLI, XLP, XLU. These are development markets, never to be traded. The
  European family (EWG, EWU, EWQ, EWL) was held back for a confirmation run that never happened; it was read only
  for the initial bad-print screen.
- **Data:** daily bars, PAL format, unadjusted prices, from `/home/collison/PAL_Search_Scratch`. The study used scratch
  copies in which single-market spikes above 5× the 20-bar ATR were repaired and logged (`data/repairs.txt`; 11
  repairs, 5 of them in study markets, none after 2012).
- **First anchor:**
  - windows of 3, 4, 5, 6 and 7 years, all ending 2023-12-29;
  - each window has its own search, on in-sample data from the clean start to the bar before the window;
  - the forward period is 2024-01-02 to 2026-12-08 (2.9 years) for every window;
  - 40 windows.
- **Second anchor:**
  - windows of 3–9 years, all ending 2020-12-31;
  - the forward period is 2021-01-04 to 2023-12-29;
  - KRE's 7–9-year windows are left out, since their in-sample period would be under 8 years;
  - 53 windows.
- **The anchors overlap.** A second-anchor window of L years and a first-anchor window of L + 3 years share the same
  search. The second anchor's forward period lies inside every first-anchor validation window.
- **Search:** palsearch with its defaults: PAL exit rules, same-day exits on, 521 templates and the setup's BCa target
  and stop widths.
- **Validation:** palvalidator, with `--profile standard --no-prompts --same-day-exits no`. This is the Unadjusted
  method with the trade-level bootstrap and a maximum hold of 8 bars. The permutation seed is the default; a second
  seed was run on XLI and EWW.
- **Forward evaluation:** the level-0 meta-strategy (the accepted strategies, no pyramiding) backtested with the
  production backtester over the forward period. It is compared with:
  - 200 random-entry portfolios with the same trades per year, sides and exits;
  - buy-and-hold, price only.

## 3. Cost model

All forward returns are net of the tick/ATR cost model unless marked gross.

- **Entries and time exits:** one tick each.
- **Profit targets:** no cost.
- **Stops:** an allowance of 5% of the in-sample average true range. A stop that gaps through fills at the open, and
  the allowance is added on top.

Measured drag (gross minus net, both sides, forward periods):

| Anchor | Gross (% a year) | Net (% a year) | Drag (points a year) | Gap-throughs among stop exits |
|---|---|---|---|---|
| First | −0.3 | −2.1 | 1.77 | 24% |
| Second | 2.6 | 0.1 | 2.52 | 29% |

Costs per trade were 3–6% of the profit target.

## 4. Forward results

### The decision rule and the three questions

First anchor, 40 windows (`summary_end_anchored.md`):

- **Clearing the hurdle.** Only XLI 6y (12.5% a year) and XLI 7y (12.8%) cleared the hurdle forward; hurdles were
  about 8–11%. The mean forward return was about −2% a year at every window length.
- **The decision rule.**
  - The corrected-bound rule matched the outcome in 20 of 40 windows, and the regular bound in 4.
  - The corrected rule said trade 20 times and was right once. A rule that never trades would have matched 38 of 40.
- **Ranking.** Neither bound ranks forward returns. The pooled Spearman correlations are −0.15 for the corrected
  bound and −0.30 for the regular bound.

Answers to the three questions:

1. **The gap.** It doesn't shrink with the window; it grows. Mean selection optimism rose from 9 points at 3 years to
   45–48 points at 6–7 years. Mean corrected bounds were still 12–15% at 5–7 years, against forward returns near −2%.
2. **The corrected bound.** It doesn't predict the forward return. It beats the regular bound only by declining to
   trade.
3. **The shortest window.** There is none: no window from 3 to 7 years, and no minimum level-0 trade count from 0 to
   400, gave a majority of markets clearing the hurdle. At most 12% did.

The second anchor (`summary_anchor2.md`) agrees:
- the corrected rule matched in 23 of 53 windows, against 51 of 53 for never trading;
- 2 of 53 windows cleared the hurdle forward (2021–2023), and none over 2021–2026.

### Against random entries and buy-and-hold, under both same-day settings

The accepted sets were re-evaluated forward with same-day exits off (the validation's setting) and on (the search's
setting). The random entries use the same setting.

| Anchor | Same-day exits | Windows | Net (% a year) | Random-entry percentile (mean) | Above random median | In random top 10% | Beat B&H return | Beat B&H scaled by time in market |
|---|---|---|---|---|---|---|---|---|
| First | off | 40 | −2.1 | 46.6 | 22/40 | 5/40 | 0/40 | 6/40 |
| First | on | 40 | −2.9 | 46.2 | 17/40 | 4/40 | 0/40 | 4/40 |
| Second | off | 53 | 0.1 | 64.3 | 34/53 | 14/53 | 12/53 | 18/53 |
| Second | on | 53 | −0.6 | 61.6 | 37/53 | 9/53 | 11/53 | 14/53 |

How to read the table:
- With no edge, the random-entry percentile is 50, and 10% of windows land in the top 10%.
- Buy-and-hold averaged 8.8% a year over the first anchor's forward period and 5.5% over the second's.
- Scaled buy-and-hold is (1 + B&H)^f − 1, where f is the meta-strategy's share of forward bars in the market.

**Market-level sign tests.** The unit here is the market:
- 16 market-anchor means: 10 above 50 and 6 below, p = 0.45;
- 8 market averages: 6 above and 2 below, p = 0.29;
- the results are the same under both same-day settings.

**Power.** With 8 markets, a market-level test detects only a large edge. A t-test needs a mean percentile of about
65 for 80% power (`costs/power.py`).

**Seed noise** (XLI and EWW, 10 window pairs):
- verdicts were identical;
- forward returns differed by at most 1.2 points;
- corrected bounds differed by up to 5.5 points, which flipped one decision.

## 5. The permutation-test bug and the Bt fix

### What was wrong

The Unadjusted method's permutation test compared the real pattern's statistic with every permutation
(`calibration_findings.md`):
- **Permutations with too few trades.** The statistic is undefined below 9 trades and was scored 0. Under the N1 null,
  most permuted series fall below 9 trades: the median permuted trade count was 6, against 10 for the real patterns.
- **Patterns with too few trades.** Patterns below the minimum were tested too.

The null was therefore mostly a point mass at 0. Patterns with a positive statistic were pushed toward p = 0, and the
rest toward p = 1. The result was a U-shaped p-value distribution: 16.4% below 0.05 and 15.6% above 0.95.

The study's permutation survivors were almost entirely this artifact. On the 63,898 patterns with at least 9 trades,
15.6% had p < 0.05. Separately, the logged Wilson upper bound with early stopping floored p near 0.009, which left
Benjamini–Hochberg without any resolution.

### The fix

Several designs were compared on real data and under a synthetic null (`compare/design_comparison.md`). The design
chosen was **Bt ±25%**:
- the total log return as the statistic;
- only permutations whose trade count is within ±25% of the real pattern's count;
- sequential stopping:
  - stop at 10 extremes (Besag–Clifford);
  - otherwise stop at a target of 1,000 accepted permutations, or at a cap of 20,000 draws;
  - ties count half;
- a pattern is untestable with fewer than 40 accepted permutations at the cap;
- patterns with fewer than 9 real trades are not permuted.

It was merged as PR #367 (`validation/permutation-matched-null`) as policies in the library's permutation test. It
is opt-in, and palvalidator's Unadjusted method is the first client.

### Verification

- **Synthetic null** (11,966 patterns):
  - 4.95% of p-values below 0.05, against 4.98% expected;
  - π0 = 1.035;
  - every histogram bin within 0.92–1.07 of the exact null;
  - every production p-value identical to the reference analysis.
- **Real data, first anchor:**
  - 4.95% of tested patterns have p < 0.05, about the null rate;
  - the U shape is gone;
  - permutation survivors fell from 9,963 to 3,154;
  - bootstrap survivors fell only from 1,868 to 1,804, so the bootstrap was already the binding filter;
  - the whole pipeline ran 4× faster.
- **Patterns below the minimum,** by window length:

  | Window (years) | 3 | 4 | 5 | 6 | 7 |
  |---|---|---|---|---|---|
  | Share below 9 trades | 98.9% | 96.2% | 91.7% | 84.5% | 76.5% |

Benjamini–Hochberg, Masters and Romano–Wolf still use the old counting. palvalidator warns when they are selected
(branch `validation/old-methods-warning`).

## 6. Extreme-tail check

The question: could a handful of strong patterns be hiding among the null ones (which would have justified fixing
Masters)? The check used the corrected p-values of the 40 first-anchor windows (`compare/tail/`).

| Pooled | Tested | p ≤ 0.001 (sequential-test null) | At the smallest achievable p (expected) |
|---|---|---|---|
| Long | 39,722 | 37 (37.0) | 45 (49.3) |
| Short | 23,958 | 8 (22.0) | 17 (30.8) |

- **Pooled,** the extreme tail is at or below chance.
- **The only window-sides above expectation** (Poisson P < 0.01) were KRE long at 5, 6 and 7 years. These windows
  overlap, so this is one finding. Only 4 of the 23 patterns involved had a positive forward return.

No hidden strong patterns were found, so fixing Masters was not justified.

## 7. The screen

### The pre-registered rule

The screen tested whether different exit rules would reveal signal. It was set out in `plan_search_variants.md`, with
the null reference values fixed before any screen data existed.

**Cells:**
- exit variants:
  - (i) current: palsetup's BCa widths;
  - (ii) point estimates: the sample q90 − q50 and q50 − q10 of the in-sample ROC(1);
  - (iii) 1:1: the mean of the two point widths;
- each variant with same-day exits on and off, applied the same way in search and validation;
- 6 cells; long and short reported separately.

**Windows:** the first anchor's 5- and 7-year windows for XLI, EFA, XLP, MDY and KRE (10 windows).

**Validation:** permutation-only, Bt ±25%, cap 20,000, at least 40 permutations at the cap. No bootstrap,
meta-strategy or forward data were used.

**Rule (fixed).** A cell shows signal for one side if, pooled over the 10 windows, all three hold:
- the share of p < 0.05 is at least 6.95%;
- the excess over 4.95% is positive in at least 7 of the 10 windows;
- π0 is below 0.95.

If no cell shows signal, the pattern search has no edge and that line of work stops.

### Results

Time exits were 5.6–6.6% of closed trades in every cell, so no cell was flagged; the threshold was 10%.

| Cell | Side | Tested | p < 0.05 | Windows with positive excess | π0 | Verdict |
|---|---|---|---|---|---|---|
| (i) current, same-day on | long | 15,142 | 3.63% | 3 | 0.984 | no signal |
| | short | 9,743 | 3.86% | 2 | 0.918 | no signal |
| (i) current, same-day off | long | 14,777 | 4.51% | 4 | 1.004 | no signal |
| | short | 8,781 | 4.79% | 4 | 0.919 | no signal |
| (ii) point estimates, same-day on | long | 14,264 | 3.58% | 2 | 0.969 | no signal |
| | short | 9,526 | 4.14% | 3 | 0.892 | no signal |
| (ii) point estimates, same-day off | long | 15,103 | 4.75% | 4 | 0.979 | no signal |
| | short | 9,253 | 5.17% | 5 | 0.934 | no signal |
| (iii) 1:1, same-day on | long | 15,571 | 3.74% | 3 | 0.984 | no signal |
| | short | 11,040 | 3.96% | 4 | 0.916 | no signal |
| (iii) 1:1, same-day off | long | 17,572 | 4.62% | 4 | 0.976 | no signal |
| | short | 10,158 | 4.75% | 3 | 0.944 | no signal |

- **No cell or side met the first two conditions.** The best share below 0.05 was 5.17%, and at most 5 of 10 windows
  had a positive excess.
- **π0 below 0.95 on the short sides** comes from the middle and upper parts of the distribution, not from small
  p-values. Every short side has a negative low-tail minus high-tail excess.
- **Extreme tail:** only one cell-side is significant. (iii) 1:1 with same-day exits off, long, has 29 patterns at
  p ≤ 0.001 against a null of 16.3 (Poisson P = 0.008). Its whole excess comes from the same KRE long windows as
  section 6. No other cell-side has P below 0.3, and 10 of 12 are at or below the null.

## 8. Known limitations

- **Eight markets.** These are US sector, size and country ETFs, all correlated. Market-level tests have little power
  (section 4), so a modest edge could go undetected. A large one could not.
- **Daily data only.** No intraday data or other bar lengths were tested.
- **Overlapping windows.**
  - Within an anchor, every window shares the same end date and forward period. The 40 or 53 windows are one draw of
    market conditions per anchor, not independent tests.
  - The anchors share searches, and the second anchor's forward period lies inside the first anchor's validation
    windows.
- **Low trade counts.**
  - Most patterns have very few trades in the validation window: 77–99% have fewer than 9, depending on the window
    length, and are not tested.
  - The tested patterns mostly have 9–15 trades, so each one's test has little power.
  - The screen pools thousands of patterns to compensate.
- **One forward period per anchor,** each about 3 years.
- **Unadjusted prices.** Buy-and-hold is price only; with dividends the strategies fall further behind.
- **Untested variants.** Search settings other than palsearch's defaults (such as other target multiples, candidate
  windows or templates) were not screened. Nor were validation statistics other than the total log return under the
  fixed design.

## 9. Conclusion

On these eight markets, the PAL-style pattern search, followed by palvalidator's validation, finds no patterns with an
edge.

- **In the validation windows,** once the permutation test is calibrated, the p-values of tested patterns look like
  the null: about 5% below 0.05 and no excess in the extreme tail.
- **Going forward,** the accepted meta-strategies did no better than random entries:
  - mean percentile 46–64 depending on anchor and setting, with no significant market-level difference;
  - never beat buy-and-hold on the first anchor;
  - mostly lost money after costs.
- **Changing the exits** (point estimates, 1:1, same-day exits on or off) did not change this.

The study's original question, how long the validation window must be, has no answer here, because no window length
produces patterns that hold up forward. Longer windows mainly increase the selection optimism the validation reports.

Two lasting results come out of the study:
- **The corrected permutation test** (PR #367). Its p-values are calibrated and it runs about 4× faster.
- **The warning** for the methods still on the old counting.

Masters adjusted testing, item 5 and the European family are closed.

## 10. Scratch results

All paths are under `/home/collison/PAL_Search_Scratch/oos_study/` unless absolute. These files are not in the
repository.

| Topic | Path |
|---|---|
| Study plan and decision rule | `STUDY_PLAN_end_anchored.txt`, `phase1_notes.txt` |
| Data repairs | `data/repair.py`, `data/repairs.txt` |
| First anchor: windows, validations, forward results | `<SYM>/e_<L>y/`, `<SYM>/results_end_anchored.tsv`, `summary_end_anchored.md` |
| Second anchor | `<SYM>/a2_<L>y/`, `summary_anchor2.md`, `anchor2_excluded.txt` |
| Random-entry baselines | `baseline/` |
| Costs, both same-day settings, power check | `costs/report.md`, `costs/sameday.md`, `costs/section_e.md`, `costs/bh_both_settings.txt`, `costs/power.py` |
| Permutation-test calibration | `calibration_findings.md`, `pvalues/` |
| Design comparison and checks | `compare/design_comparison.md`, `compare/production_design_bt.md`, `compare/analyze_compare.py` |
| Cap and minimum at the cap | `compare/cap/cap_check.py` |
| Production verification: null and before/after | `compare/verify/report_null_final.txt`, `compare/verify/report_before_after.txt` |
| Extreme-tail check | `compare/tail/extreme_tail.py`, `compare/tail/extreme_tail_first_anchor.txt` |
| Screen plan and pre-registered rule | `plan_search_variants.md` |
| Screen runs and report | `screen/run_screen.sh`, `screen/<cell>/<SYM>_<L>y/`, `screen/screen_report.txt` |
| Masters options note | `masters_options_note.md` |
| Scratch tools (point widths, exit kinds, forward, random entries, null series) | `tools/` |
