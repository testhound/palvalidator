# Longer-horizon pattern study (plan)

Follows the cross-market study (`cross-market-study.md`). **This document is the plan, for review before any study
code is run; its rules are fixed before any result is seen.** Results will be added below it. The study changes no
production behavior.

## 1. Why

Every earlier study searched for moves that resolve in 1–2 days: palsetup sizes the target and stop from the 1-day
rate of change, and most trades exit 1–3 bars after entry. None found a detectable edge, on one market or pooled over
22. This study asks whether the same patterns predict **longer moves**, of about one and two weeks.

- **Why a longer horizon could help.** An edge that is a persistent tilt in direction grows in proportion to the
  holding time, while the noise grows with its square root, so each trade carries more signal. Fixed trading costs
  are also smaller against a larger target. An edge that resolves in 1–2 days is diluted instead; the study tests
  whether edges of the first kind exist.
- **The patterns can see far enough.** The templates compare prices up to 8 bars back, and with a delay of up to 5
  bars a pattern's conditions reach 13 bars back (in the cross-market family, 89 of 219 patterns reach 9–13 bars).
  That is about 2½ weeks of daily bars, enough context for a 1- or 2-week horizon, so daily bars are used unchanged.
  A monthly horizon would need weekly bars and is not part of this study.

## 2. Horizons

Two arms, each searched and validated on its own:

| Arm | `--holding-period` (ROC period of the target and stop) | Max hold (bars, both sides) |
|---|---|---|
| H5 (one week) | 5 | 20 |
| H10 (two weeks) | 10 | 40 |

- The target and stop come from palsetup's bootstrap of the N-day rate of change, so they scale with the horizon
  (about √N × the 1-day values). The maximum hold is four times the horizon, so that most trades end at the target
  or the stop and the time exit is a backstop.
- **Amended before any validation result was read.** The plan first set the maximum hold to twice the horizon (10 and
  20 bars). The first discovery searches showed that 36% (H5) and 31% (H10) of their trades then ended on the time
  exit, against 5% in the 1-day study, so the time exit was deciding a third of the trades. The run was stopped
  during its first family test, its output deleted unread, and discovery rerun at four times the horizon: time exits
  14% (H5) and 12% (H10). The families and exits committed with the first setting were replaced.
- **Same-day exits on** in search and validation, as in the cross-market study; the simulation counts a bar that
  touches both the target and the stop as a loss (DESIGN.md 3.6).
- Before the family is built, one search per arm is checked for the intended effect: targets and stops larger than
  the cross-market study's by about √5 and √10, and trades lasting longer.

## 3. Markets, data and periods

The cross-market study's, unchanged:

- **Markets (22):** KRE, MDY, VTI, XLB, XLI, XLP, XLU; EEM, EFA, EWG, EWI, EWJ, EWL, EWQ, EWU, EWW, EWZ, FXI; GLD, SLV,
  UNG, USO. Fixed here; none is added or dropped after the results are seen.
- **Data:** the same repaired copies (spike repairs logged; UNG 2018-11-14 kept as the real squeeze).
- **Periods:** discovery to 2016-12-30; validation 2017-01-03 to 2023-12-29 (1,760 bars, the same days in every
  market); reserved 2024-01-02 onward.
- **Earlier use of these periods.** The cross-market study read the 2017–2023 window of all 22 markets, for 1-day
  hypotheses. The same pattern conditions may recur here, but with different targets, stops and holds; nothing in
  this plan (the horizons, the family rule, the test) was chosen from that study's validation results. The reserve
  is unread for all 22 markets except as noted in the cross-market study (8 markets, single-market patterns).

## 4. Hypotheses and family (per arm)

As in the cross-market study:

- **Discovery:** one palsearch run per market and arm, `--setup --is-end 20161230 --oos-end 20231229
  --same-day-exits yes --holding-period N --max-hold 4N`.
- **A hypothesis** is a pattern's side and conditions as a canonical string (the bar offsets carry the delay).
- **Recurrence:** the number of markets whose discovery found it. **The family** of an arm: hypotheses with
  recurrence ≥ k, k the smallest integer ≥ 3 that leaves at most 1,000. Each arm's family and each market's targets
  and stops are fixed in files (`longer-horizon-family-H5.tsv`, `-H10.tsv`, `longer-horizon-exits.tsv`) and
  committed before the validation data is read.
- **On every market:** each hypothesis is run on all 22 markets with that market's target and stop for its side.

## 5. Statistic and null

- **Per hypothesis:** the sum over markets of the validation total log return, trade counts summed; the Romano–Wolf
  design of branch 4a (stratified standardization by total trade count, step-down), M = 1,000.
- **Synchronized N1 permutations:** every market cut to the validation range (as `JointPermutationMatrix` now does,
  PR #382) and the same seed per column, so all markets get the same reordering of days. The cross-market study
  checked that this keeps the markets' correlations.
- **Two arms, one error budget:** each arm is tested at α = 0.025 (Bonferroni over the two arms), so the study's
  family-wise error is at most 0.05.

## 6. Experiments (per arm)

**L1 — Calibration.** Each of the 1,000 synchronized null columns as the real series: family-wise error at 0.025 must
be ≤ 2.5% + 4 standard errors.

**L2 — Power.** Planted edges of 1.5 × the detectable edge, in one market and in all markets, k = 1 and 5, at 0.025.

**L3 — Recurrence.** The discovery searches on 20 synchronized N1 versions of the discovery data (the common span
2007-04-18 to 2016-12-30, as in the cross-market study's C3), against the real count at each recurrence level.

**L4 — Validation.** The family test on the real 2017–2023 data: rejections and adjusted p-values, with the best
hypotheses' results per market and long and short reported apart.

Also reported, not tested: each arm's trade counts and average holding time against the cross-market (1-day) study,
since longer trades mean fewer of them.

## 7. Decision rule (stated before the results)

1. **L1 must pass in an arm** for that arm's L4 to count; otherwise the arm stops and the study reports why.
2. **If L4 rejects any hypothesis (in either arm):** each rejected hypothesis is tested once on the reserved period
   (2024 onward), pooled over all markets, with a one-sided t-test on its trade log returns and Holm's correction
   across all rejected hypotheses of both arms, at 0.05. One that passes is a candidate edge; the next step is to
   design how palvalidator tests such rules.
3. **If L4 rejects nothing in either arm:** patterns show no detectable edge at one- and two-week horizons either,
   and L2 states the size of edge that could have been missed.

L3 is reported either way and does not decide. It does not screen out an arm either: the family test costs minutes,
so both arms are tested whatever L3 shows.

## 8. Cost

| | Estimate |
|---|---|
| Discovery searches (22 markets × 2 arms) | about a minute |
| L3 synthetic searches (20 sets × 22 markets × 2 arms) | 10–20 minutes |
| Family test, L1, L2 (per arm) | about 8 minutes, as in the cross-market study |

## 9. Deliverables

- The cross-market study tool (`cm_study`, outside the repo) with the maximum hold and α as arguments instead of the
  fixed 8 bars and 0.05; otherwise unchanged.
- This document with the results and the decision, and the family and exit files committed before validation.
- No change to palvalidator's or palsearch's behavior.

## 10. How the study ran

- **Discovery** (max hold 4 × the horizon, section 2): 44 searches in 24 seconds. Targets relative to the 1-day
  study's, median over the 22 markets: 2.14 (H5) and 2.81 (H10), a little under √5 and √10, in every market. Trades
  ending on the time exit: 14% (H5) and 12% (H10).
- **Families** (committed before validation, `longer-horizon-family-H5.tsv`, `-H10.tsv`, `longer-horizon-exits.tsv`):
  - H5: 187,674 distinct patterns; k = 5; **880** hypotheses, 727 long;
  - H10: 172,329 distinct patterns; k = 5; **637** hypotheses, 557 long.
- **Tool:** `lh_study.cpp` (outside the repo): `cm_study` with the maximum hold and α as arguments. M = 1,000; seeds
  `0x4c4f4e4735` (H5) and `0x4c4f4e4731` (H10); α = 0.025 per arm. Its output prints α as "0.03"; the value used is
  0.025 (the bar is the 97.5% quantile of the null maxima). About 35 minutes per arm.
- **L3** used the cross-market study's 21 cut data sets (real and 20 synchronized N1, 2007-04-18 to 2016-12-30),
  searched with each arm's exits.

## 11. Results

**L1 — Calibration.** Family-wise error at 0.025 against synchronized nulls: **0.025** in both arms (limit 0.045).
Independent per-market nulls would give 0.283 (H5) and 0.201 (H10).

**L2 — Power** at 1.5 × the detectable edge, at 0.025:

| Edge | H5, k = 1 / 5 | H10, k = 1 / 5 |
|---|---|---|
| In one market | 0.000 / 0.004 | 0.000 / 0.004 |
| In all 22 markets (pooled detectable edge) | 0.34 / 0.39 | 0.46 / 0.44 |

**L3 — Recurrence is what chance gives**, as at the 1-day horizon. Patterns found in at least k markets, real against
20 synchronized N1 sets, mean (range):

| k | H5 real | H5 synthetic | H10 real | H10 synthetic |
|---|---|---|---|---|
| 4 | 2,505 | 2,299 (1,740–3,401) | 1,778 | 1,780 (1,181–3,064) |
| 5 | 565 | 515 (337–893) | 380 | 374 (205–799) |
| 6 | 129 | 109 (57–217) | 78 | 74 (32–177) |
| 7 | 39 | 22 (7–55) | 18 | 16 (4–38) |

**L4 — Validation, 2017–2023: no hypothesis is rejected in either arm.**

- H5: 806 of 880 tested, bar 3.87. Best: a long pattern with z = 3.24, adjusted p = 0.264, positive in 20 of 22
  markets; the next adjusted p-values are 0.74 and 0.87.
- H10: 585 of 637 tested, bar 3.74. Best: a short pattern with z = 3.08, adjusted p = 0.332; next 0.70 and 0.84.
  Seven of H10's ten best are short, in a family that is 87% long.

## 12. Decision (by section 7)

1. L1 passes in both arms.
2. L4 rejects nothing, so there is no holdout test.
3. **By rule 3: patterns show no detectable edge at one- and two-week horizons either.** L2 states what could have
   been missed: an edge shared by all 22 markets at 1.5 × the pooled detectable edge would be found 34–46% of the
   time; an edge in one market would not be found.

With the cross-market study, the same patterns have now been tested pooled over 22 markets at 1-, 5- and 10-day
horizons, and recurrence across markets was no better than chance at any of them.
