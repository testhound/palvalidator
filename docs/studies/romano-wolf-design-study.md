# Romano–Wolf step-down: design study

Branch 4a of the plan in `pal-validation-pipeline-assessment.md` (section 3.2). Sections 1–6 are the plan as
approved before any study code was written; sections 7–10 are the results and the chosen design. The study changes no production behavior;
it decides the design that branch 4b builds.

## 1. Questions

The family-wise test replaces the per-pattern Unadjusted gate with one step-down test over the whole family
(Romano–Wolf, which Masters' method implements). Four choices are open:

1. **Scale.** How each pattern's statistic is put on a common scale before the maximum is taken.
2. **Statistic.** Profit factor (log, regularized) or total log return, the statistic PR #367 chose for the
   Unadjusted test.
3. **Out-of-range permutations.** What a pattern contributes to a joint permutation in which its trade count is below
   the minimum or far from its real count.
4. **Permutation count.** How many joint permutations the step-down needs.

## 2. Candidates

All candidates use the same joint permutations: one synthetic market per permutation (N1, seeded as the Unadjusted
test is), with every pattern scored on it, so that the null of the maximum carries the dependence between patterns.
All run the step-down in one pass over a stored matrix (patterns × permutations).

| | Scale | Out-of-range permutations |
|---|---|---|
| V0 | raw statistic (today's Masters and Romano–Wolf) | scored as the lowest value (today) |
| V1 | raw statistic | excluded: a pattern enters a permutation's maximum only if its trade count is ≥ 9 and within ±25% of its real count |
| V2 | **standardized**: (statistic − its permutation mean) / its permutation standard deviation, per pattern | excluded, as V1 |
| V3 | **studentized**: t statistic of the mean trade log return | excluded, as V1 |
| V4 | **min-p** (Westfall–Young): each value turned into its p-value among the pattern's own permutations | excluded (p = 1) |

V0 is the baseline and is expected to fail calibration. V1 isolates the trade-count fix.

V2 and V3 are the two ways to make the maximum fair across patterns, and V2 works with profit factor.

**A correction to my earlier recommendation of min-p.** With M permutations a pattern's marginal p-value cannot go
below 1/(M + 1). Over thousands of patterns, many reach that floor in every permutation, so the best real pattern
ties with the permutation minima and cannot be rejected. This is the resolution problem of section 2.1 again. V4 is
included to measure how bad this is at 418 and 14,638 patterns. If it is as expected, V2 is the way to keep profit
factor: it puts every pattern on one scale, as min-p does, but stays continuous.

V0, V1, V2 and V4 are each run with both statistics. V3 has its own.

## 3. Experiments

**E1 — Family-wise error under a complete null.**
- Data: the 418 QQQ test patterns, on "real" series that are N1 permutations of QQQ (no edge, as in
  `NullCalibrationTest`).
- Method: every permutation is exchangeable with the real series under the null, so one matrix of M + 1 columns gives
  M + 1 experiments: each column plays the real series in turn against the others. 20 independent null series confirm
  the shortcut.
- Pass: P(any rejection at α = 0.05) ≤ 5% + 4 standard errors, allowing for the correlation between experiments.

**E2 — Power and strong control with planted edges.**
- Method: on the E1 matrices, give k patterns (k = 1, 5, 20) an edge by shifting their real trades' log returns by δ
  per trade. δ is set at 1, 1.5 and 2 times each pattern's detectable edge (as in the diagnostics). The permuted
  columns are unchanged: a real edge would be destroyed by permutation anyway.
- Measured:
  - power: the share of planted patterns rejected;
  - strong control: P(any unplanted pattern rejected) ≤ 5%.
- Limitation: this is an approximation. A real edge would also change the pattern's trade count and path; shifting
  returns does not.

**E3 — Real data.**
- Data: XLI's 7-year window (14,638 patterns) and two other study windows.
- Recorded for each variant:
  - the rejections;
  - their overlap with the Unadjusted survivors;
  - the runtime and matrix memory.
- Descriptive only. These windows' reserves have already been read (the holdout PR's verification, and the study's
  forward periods), so holdout results are reported but not used to choose.

**E4 — Permutation count.** M = 500, 1,000, 2,000 and 5,000 on E1 and E3. Measured: the Monte Carlo standard error of
the adjusted p-values near 0.05, and whether the set of rejections is stable.

## 4. How the choice is made (stated before the results)

1. Keep only the variants calibrated in E1, and whose strong control holds in E2.
2. Among those, choose the highest average power in E2 at δ = 1.5 × detectable edge.
3. Profit factor versus total log return: also by E2 power. If the difference is within 2 standard errors, keep profit
   factor: it is the established choice and is also reported.
4. Choose the smallest M whose E4 rejections are stable, in steps of 1,000.

## 5. Cost

| | Size | Estimate |
|---|---|---|
| E1 and E2 | 418 patterns × 5,001 columns, plus 20 × 418 × 1,001 | minutes |
| E3 | 14,638 patterns × 1,000–5,000 columns, per window | 7–35 minutes per window; a Masters run took 7 minutes at 1,000 |
| Matrix memory | 14,638 × 5,000 × (statistic + trade count) | about 0.9 GB at double precision; float or int16 counts halve it |

## 6. Deliverables of branch 4a

- The study code, as hidden Catch2 tests (as the calibration tests are), plus a scratch tool for E3.
- The matrix and step-down code, written so that branch 4b can promote it: the matrix builder and the step-down with
  pluggable scale and statistic policies.
- This document with the results and the chosen design.
- No change to palvalidator's behavior.

## 7. What E1 found, and what was added to the plan

**Every matched variant (V1–V4) failed calibration.** The cause is structural, not a tuning problem. Excluding a
pattern from a permutation's maximum when its trade count is out of range makes the maximum asymmetric: the real
column's maximum is taken over every tested pattern, while each permutation's maximum is taken over only the patterns
that matched in it. The permutation maxima are therefore systematically smaller than the real one, and the test
rejects too often (12–18% at α = 0.05). Matching trade counts works for one pattern (the Unadjusted test) because
there is no maximum; inside a maximum it breaks exchangeability.

Two things were added to the plan to get around this:

- **V5, stratified standardization, with every cell counted.** Each cell is z-scored against the same pattern's
  cells whose trade count is within ±25% of its own (never crossing the 9-trade minimum; at least 40 cells per
  stratum). Every pattern has a value in every column, so the maximum is symmetric, while the z-score still compares
  each value only with permutations of similar trade count. (Plain standardization over all cells, U2/U3, is
  symmetric too but lets low-trade cells dominate; it is reported for comparison.)
- **A fourth statistic, log profit factor with no trade minimum ("PF any").** The production profit factor
  (`RegularizedLogProfitFactorPolicy`, used today by Masters and Romano–Wolf) is 0 below 9 trades. Under V5 that
  constant makes a pattern drop out of every permutation in which it has fewer than 9 trades, which brings the
  asymmetry back (V5 on it: 10%). "PF any" is the same formula (`computeLogProfitFactorRobust_LogPF`, prior 0.01)
  without the minimum.

The bootstrap gates use a related profit factor (`LogProfitFactorFromLogBarsStat_LogPF_Custom`, count-fading
denominator). It differs only in how the loss side is regularized when losing bars are few, which is where profit
factor's problem lies (below), so it was not tested separately.

E1 used 2,001 columns rather than 5,001: 2,001 already gives a binomial standard error of 0.0097 on each rate.

## 8. Results

### E1: family-wise error under a complete null (418 QQQ patterns, 2,001 columns, α = 0.05)

P(any rejection). Pass: ≤ 0.05 + 4 SE = 0.089.

| Variant | M = 500 | M = 1,000 | M = 2,000 | E1b: null series with a rejection, of 20 |
|---|---|---|---|---|
| V0 log PF | 0.146 | 0.126 | 0.114 | 4 |
| V0 TLR | 0.058 | 0.064 | 0.070 | 1 |
| V1 log PF / TLR | 0.182 / 0.106 | 0.182 / 0.116 | 0.168 / 0.126 | 5 / 1 |
| V2 log PF / TLR | 0.146 / 0.130 | 0.150 / 0.144 | 0.138 / 0.128 | 4 / 2 |
| V3 t | 0.150 | 0.156 | 0.168 | 5 |
| V4 log PF / TLR | 0.078 / 0.082 | 0.106 / 0.102 | 0.102 / 0.106 | 2 / 1 |
| U2 log PF / TLR / PF any | 0.524 / 0.136 / 0 | 0.498 / 0.158 / 0 | 0.492 / 0.150 / 0 | 11 / 1 / 0 |
| U3 t | 0 | 0 | 0 | 0 |
| V5 log PF | 0.106 | 0.096 | 0.096 | 2 |
| **V5 TLR** | **0.046** | **0.042** | **0.042** | **1** |
| V5 t | 0.030 | 0.036 | 0.038 | 0 |
| V5 PF any | 0.020 | 0.014 | 0.020 | 0 |

Calibrated: V0 TLR (at the limit's lower half, but above 5% at every M and rising with it), V5 TLR, V5 t, V5 PF any.
E1b (20 independent null series, 1,000 permutations each) agrees with the exchangeability shortcut.

### E2: power and strong control (200 columns as the real series, M = 1,000)

Power at δ = 1.5 × the detectable edge, for k = 1 / 5 / 20 planted patterns, and the family-wise error among the
unplanted patterns (range over all nine settings):

| Variant | k = 1 | k = 5 | k = 20 | Mean | Unplanted FWER |
|---|---|---|---|---|---|
| V0 TLR | 0.650 | 0.608 | 0.609 | 0.622 | 0.070–0.085 |
| **V5 TLR** | 0.685 | 0.580 | 0.585 | **0.617** | **0.035–0.055** |
| V5 PF any | 0.315 | 0.309 | 0.318 | 0.314 | 0.010–0.015 |
| V5 t | 0.030 | 0.024 | 0.021 | 0.025 | 0.030–0.050 |
| *V5 log PF (not calibrated)* | 0.560 | 0.536 | 0.551 | 0.549 | 0.070–0.100 |

**Why profit factor loses.** A diagnostic (`[RomanoWolfStudyDiag]`) separated the two halves of power. A planted
edge of 1.5 × the detectable edge moves a pattern's stratified z by the same amount for every statistic (TLR 3.50,
PF any 3.48, PF 3.48, t 3.21). What differs is the bar: the 95th percentile of the null column maxima is 3.18 for TLR
but 3.66 for PF any and 4.54 for t. Profit factor and the t statistic have heavy right tails at low trade counts, and
those low-count cells set the null maximum (for PF any, 42% of the null maxima come from cells with fewer than 9
trades). The 9-trade cutoff removes the tail but breaks calibration. Total log return is well behaved at every trade
count. The profit-factor cap (log 100) plays no part: 2.3% of low-trade cells are near it.

### E3: real data (level-0 exits: max hold 8, no same-day exits; column 0 is the real series)

| Window | Patterns (tested) | Build, 5,001 columns, 32 threads | Peak memory | Rejections, any variant, any M | Smallest adjusted p (M = 5,000) |
|---|---|---|---|---|---|
| XLI 2017–2023 | 14,638 (3,261 matched / 3,357 V0) | 34 min | 2.0 GB | **0** | V1 0.078; V0 PF 0.18; V5 t 0.29; V5 TLR 0.97 |
| XLB 2017–2023 | 14,100 (2,950 / 3,014) | 32 min | 1.9 GB | **0** | V1 0.22; V0 PF 0.37; V5 TLR 0.82 |
| EFA 2017–2023 | 16,539 (3,384 / 3,429) | 55 min | 2.2 GB | **0** | V0 PF 0.50; V5 t 0.65; V5 TLR 0.98 |

The memory is for four statistics and the trade counts; one statistic at M = 1,000 needs about 90 MB for XLI, and
the build scales with M (about 7 minutes at M = 1,000).

**No variant rejects any pattern in any window**, the liberal ones included. On XLI the Unadjusted test had 137
patterns at p ≤ 0.05 out of 3,344 tested, *fewer* than the 167 expected if every pattern were noise, and its best
pattern under V5 TLR is entirely typical of the null maximum (adjusted p 0.97). Individually, no XLI pattern is
distinguishable from the best of ~3,300 null patterns. (XLB and EFA have no Unadjusted run, so their overlap column is
empty.) XLI's holdout pass (PR #376) was a result for the meta-strategy as a whole, not for any single pattern.

### E4: permutation count

- E1: V5's error rates are flat from M = 500 to 2,000 (TLR 0.046 / 0.042 / 0.042).
- E3: no rejections at any M, so the rejection sets are trivially stable.
- The Monte Carlo standard error of an adjusted p-value near 0.05 is 0.0069 at M = 1,000 and 0.0049 at M = 2,000.

## 9. Decision (by section 4)

1. **Calibrated with strong control:** V5 TLR, V5 t, V5 PF any; V0 TLR passes the stated limit but is above 5% in
   every measurement (E1 0.058–0.070, rising with M; E2 0.070–0.085).
2. **Power:** V0 TLR 0.622 and V5 TLR 0.617 are tied (the standard error of each mean is about 0.02); the others are
   far behind.
3. **Statistic:** total log return. Its power (0.617) exceeds profit factor's calibrated form (0.314) by far more
   than 2 standard errors.
4. **M = 1,000.**

**Chosen design: V5 with total log return** — stratified standardization, every cell counted, M = 1,000. The rule
ties V0 TLR with it; V5 is chosen because it is the only one of the two at or below 5% in every experiment. V0 TLR
would be simpler to build (today's Masters step-down with the statistic changed) and is the alternative if that
matters more than its 1–3 point excess error.

## 10. Consequence for the pipeline

The family-wise test works as designed, but over a whole IR of 14,000–16,500 patterns (about 3,000 tested) it has no
power on these windows. Branch 4b can build it as chosen, but it will gate nothing until the family is smaller:
branch 6 (family reduction) is what makes it useful, and it should be considered before 4c and 5.
