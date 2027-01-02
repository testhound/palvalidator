# Cross-market pattern study (plan)

Follows the split in-sample confirmation (`split-in-sample-confirmation.md`). **This document is the plan, for review
before any study code is written; its rules are fixed before any result is seen.** Results will be added below it.
The study changes no production behavior.

## 1. Why

The three earlier studies found that a pattern tested on one market has too little evidence to judge: 9–15 trades in
a 7-year validation window, so only a large edge is detectable. They also found that the search's in-sample score is
selected luck. This study changes the hypothesis:

- **The hypothesis is a rule, tested on many markets at once:** "this exact pattern, on this side, has an edge on
  daily ETFs." A pattern's conditions are comparisons between prices, so they mean the same on any market; only the
  target and stop are set per market. Pooling markets multiplies the trades per hypothesis.
- **The family is chosen by recurrence, not by score:** a pattern that the discovery searches find independently in
  several markets is a better candidate than one found in a single market, and recurrence is evidence the
  single-market score could not give.

## 2. Markets and periods

- **Markets (22):**
  - US equity: KRE, MDY, VTI, XLB, XLI, XLP, XLU;
  - international equity: EEM, EFA, EWG, EWI, EWJ, EWL, EWQ, EWU, EWW, EWZ, FXI;
  - commodities: GLD, SLV, UNG, USO.
  The list is fixed here; no market is added or dropped after the results are seen.
- **Data.** The 15 existing files in `PAL_Search_Scratch` (unadjusted prices; none has a split, checked by the
  largest daily move) and 7 files downloaded from Tiingo's end-of-day endpoint on 2027-01-01 (EWJ, EWZ, FXI, GLD,
  SLV, UNG, USO), adjusted for splits only: each price is divided by the product of the split factors after its
  date (USO 1:8 in 2020; UNG four reverse splits; SLV, FXI and EWJ one split each). All 22 files have the same
  1,760 bars in 2017–2023 and no bar with its OHLC order broken. As in the earlier study, the study uses copies in
  which single-market spikes above 5× the 20-bar ATR are repaired and logged; the one known case is XLP on
  2000-04-18 (+43%), which the earlier study also repaired.
- **Periods:** discovery from each market's clean start to 2016-12-30; validation 2017-01-03 to 2023-12-29 (1,760 bars,
  the same days for all 22 markets); reserved 2024-01-02 onward, for a holdout of anything the validation accepts.
- **Earlier use of these periods.** The 2017–2023 window and the 2024–2026 reserve of EFA, EWW, KRE, MDY, XLB, XLI,
  XLP and XLU were read by the earlier studies, but for single-market patterns, not for these hypotheses. The other
  14 markets are unused.

## 3. Exits

**Same-day exits on, maximum hold 8 bars per side, in both the searches and the validation.**

- The targets and stops come from palsetup's bootstrap of the 1-day ROC, and most trades exit 1–3 bars after entry,
  so the entry bar is where many exits happen. Searching with same-day exits (palsearch's default) and validating
  without them, as the earlier studies did, tests a different rule from the one found.
- The simulation is conservative where daily bars cannot tell the order: if the target and the stop are both touched
  on the same bar, the trade is a loss (DESIGN.md 3.6).
- The earlier study found the forward results the same under both settings, so this is a consistency choice, not a
  tuning one. palsearch is run with `--same-day-exits yes --max-hold 8`, and palvalidator's backtester with the same
  rules.

## 4. Hypotheses and family

- **Discovery:** one palsearch run per market, `--setup --is-end 20161230 --oos-end 20231229 --same-day-exits yes
  --max-hold 8`, with its target and stop from palsetup.
- **A hypothesis** is a pattern's conditions and side, as a canonical string of its comparisons (including the bar
  offsets, which carry the delay). Two markets' patterns are the same hypothesis if the strings are identical.
- **Recurrence** of a hypothesis: the number of markets whose discovery search found it.
- **The family:** hypotheses with recurrence ≥ k, where k is the smallest integer ≥ 3 for which the family has at most
  1,000 hypotheses. k and the family are fixed and written to a file before the validation data is read.
- **On every market:** each hypothesis in the family is run on all markets, not only those where it was found, with
  each market's own target and stop for that side.

## 5. Statistic and null

- **Per hypothesis:** the sum over markets of the validation total log return, with the trade counts summed. The
  family test is the Romano–Wolf design of branch 4a: stratified standardization by total trade count, step-down at
  α = 0.05, M = 1,000.
- **Synchronized permutations.** Many of these markets move together (XLI, XLB, MDY, VTI; EWG, EWQ, EWI, EFA; GLD,
  SLV), so a
  hypothesis often trades on the same days in several of them. Each permutation column must apply the **same**
  reordering of days to every market; permuting each market separately would break that link and make the pooled
  test too liberal. The first step is to check whether N1 gives identical reorderings for equal-length series from
  the same seed. If it does, one seed per column synchronizes them; if not, a synchronized generator is written.

## 6. Experiments

**C1 — Calibration.** On the joint matrix of the family × markets × 1,000 synchronized columns, each null column in
turn plays the real series: family-wise error at α = 0.05 must be ≤ 5% + 4 standard errors. The same check with
independent per-market permutations is reported, to measure how liberal those would be.

**C2 — Power.** Planted edges of 1.5 × the detectable edge, in one market and in all markets, for k = 1 and 5
hypotheses, as in the earlier studies.

**C3 — Recurrence.** Is recurrence more frequent than chance? The discovery searches are run on synthetic (N1)
versions of every market, and the count of hypotheses at each recurrence level is compared with the real count. If
recurrence on real data is no higher than on synthetic data, it carries no information.

**C4 — Validation.** The family test on the real 2017–2023 data: rejections and adjusted p-values. Also reported per
market, for the best hypotheses.

## 7. Decision rule (stated before the results)

1. **C1 must pass**; if the synchronized test is not calibrated, the study stops and reports why.
2. **If C4 rejects any hypothesis:** each rejected hypothesis is tested once on the reserved period (2024 onward),
   pooled over all markets, with a one-sided t-test on its trade log returns and Holm's correction across the
   rejected hypotheses, at 0.05. A hypothesis that passes is a candidate edge, and the next step is to design how
   palvalidator tests such rules.
3. **If C4 rejects nothing:** cross-market patterns show no detectable edge either, and C2 states the size of edge
   that could have been missed.

C3 is reported either way; it does not decide on its own.

## 8. Cost

| | Estimate |
|---|---|
| Discovery searches | about a second per market |
| Synthetic searches for C3 (e.g. 20 per market) | minutes |
| Joint matrix: ≤ 1,000 hypotheses × 22 markets × 1,001 columns | about 22 million backtests, 15–30 minutes |

## 9. Deliverables

- The study code as a scratch tool, as before; a synchronized generator in `libs/statistics` only if N1 does not
  synchronize on its own, with unit tests.
- This document with the results and the decision.
- No change to palvalidator's or palsearch's behavior.

## 10. How the study ran

- **Data.** Repaired copies of the 22 files, made with the earlier study's `repair.py` (5× the 20-bar ATR, a spike
  only if fewer than 3 other markets move 1.5× the same day). It made 13 repairs, all before 2017, and flagged one more bar. **The
  exception:** it flagged UNG on 2018-11-14 (+19%, then −19% the next day), which was the real natural-gas squeeze,
  not a bad print; the screen was written for equity ETFs. That bar was restored to the original before any search
  was run.
- **VTI** had no entry in `SecurityAttributesFactory.h`, so neither palsearch nor palvalidator could load it. An entry
  was added (Vanguard Total Stock Market ETF, expense ratio 0.03%, inception 2001-05-24).
- **Discovery.** 22 searches, `--setup --is-end 20161230 --oos-end 20231229 --same-day-exits yes --max-hold 8`:
  9,790–18,263 patterns per market.
- **Family** (committed before any validation backtest, `cross-market-family.tsv` and `cross-market-exits.tsv`):
  210,612 distinct patterns; recurrence 1: 145,257, 2: 46,608, 3: 14,029, 4: 3,716, 5: 783, 6: 178, 7: 31, 8: 9,
  9: 1. k = 6 (k = 5 gives 1,002), so the family is 219 patterns found in 6–9 markets (167 long, 52 short).
- **Permutations.** Each market is cut to the validation range before permuting, as production does
  (`FilterTimeSeries`), so all 22 have the same 1,760 bars and one seed per column gives every market the same N1
  reorderings. Check (daily log return correlation, real / synchronized / independent N1): XLI–MDY 0.918 / 0.906 /
  0.025; EWG–EWQ 0.947 / 0.946 / −0.006; GLD–SLV 0.783 / 0.766 / 0.012.
- **Tools** (outside the repo, as before): `PAL_Search_Scratch/oos_study/tools/cm_study.cpp` (C1, C2, C4; M = 1,000,
  seed `0x43524f5353`) and `mk_sync.cpp` (the C3 data files). C3 cut every market to 2007-04-18 to 2016-12-30 (2,446
  common bars, `--split 99,1,0`), so that real and synthetic searches see the same bars.

## 11. Results

**C1 — Calibration.** Each of the 1,000 synchronized null columns as the real series: family-wise error **0.050**
against synchronized nulls (limit 0.078). Against independent per-market nulls the same columns give **0.274**: a test
that permuted each market separately would be five times too liberal.

**C2 — Power** at 1.5 × the detectable edge (100 experiments each):

| Edge | k = 1 | k = 5 |
|---|---|---|
| In one market (that market's detectable edge) | 0.000 | 0.004 |
| In all 22 markets (the pooled test's detectable edge) | 0.370 | 0.388 |

An edge confined to one market is diluted by the other 21 and is practically never found; the test is built for
edges that the markets share.

**C3 — Recurrence is what chance gives.** Patterns found in at least k markets, real data against 20 synchronized N1
sets (2007–2016):

| k | Real | Synthetic mean (range) |
|---|---|---|
| 3 | 13,237 | 12,817 (11,579–13,774) |
| 5 | 848 | 795 (617–975) |
| 6 | 173 | 177 (123–250) |
| 7 | 44 | 37 (25–67) |

At every level the real count is inside the synthetic range. Patterns recur across markets because the markets move
together and share the templates, not because of an edge; recurrence carries no information about edge.

**C4 — Validation, 2017–2023.** 205 of the 219 hypotheses tested (pooled trades 90–310 each). The bar is 3.43;
**no hypothesis is rejected**. The best, four long patterns found in 7 markets, have positive total log returns in
17–20 of the 22 markets, z = 2.5–2.8 and adjusted p = 0.36–0.64. Long patterns gain from the markets' rise over
2017–2023, which N1 keeps in every permutation, so this is what the null expects of them.

## 12. Decision (by section 7)

1. C1 passes.
2. C4 rejects nothing, so there is no holdout test.
3. **By rule 3: patterns shared across markets show no detectable edge either.** C2 states what could have been
   missed: an edge present in all 22 markets at 1.5 × the pooled detectable edge would be found about 38% of the
   time; an edge in only one market would not be found.

C3 adds that the way this family was chosen, recurrence across markets, is itself no better than chance.

## 13. A flaw found in the earlier studies

`JointPermutationMatrix` (branch 4a) permutes the security's whole loaded history. palvalidator's production test
first cuts the series to the out-of-sample range. The real-data parts of the Romano–Wolf, family reduction and split
studies (E3, F1–F4, G2–G3 and the confirmation) therefore built their nulls from 2000–2026 returns rather than from
the validation period's own. This study cut the series, as production does. The null columns of those studies were
still exchangeable with each other, so their calibration results stand; what may be affected is how the real series
compares with the nulls. It should be checked, for example by rerunning the XLI window of the split study with the
series cut, and `JointPermutationMatrix` should cut to its range before branch 4b promotes it.
