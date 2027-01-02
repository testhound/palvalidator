# Family reduction: design study

Branch 6 of the plan in `pal-validation-pipeline-assessment.md` (section 3.4). Sections 1–6 are the plan as approved before any
study code was written; sections 7–9 are the results and the decision. The study changes no production behavior; the
opt-in filter it chooses is built afterwards, on this branch or the next, as you prefer.

## 1. Why, and what the Romano–Wolf study changes

The Romano–Wolf study found that the chosen family test (stratified standardization, total log return) rejects no
pattern in the XLI, XLB and EFA 7-year windows. About 3,000 patterns are tested in each, and the best must beat the
best of 3,000 null patterns.

The assessment proposed three reductions. The study changes how much each is expected to help:

| Reduction (assessment 3.4) | Expected effect on the family test |
|---|---|
| **Remove near-duplicates** (cluster by in-sample trade overlap, keep one per cluster) | **Small.** The max-statistic null already carries the dependence between patterns: a near-duplicate adds almost nothing to the null maximum, so removing it lowers the bar very little. It helps methods that ignore dependence (Bonferroni, Holm), which the pipeline will not gate on. |
| **Drop untestable patterns** (too few trades) | **None.** The test already leaves out patterns with fewer than 9 real trades, and they never enter the maximum. Only the reporting changes. |
| **Fix the family in advance** | The only one that lowers the bar: fewer, genuinely different patterns. It needs a rule that uses in-sample data only. |

So the study adds a fourth reduction that the assessment implied but did not spell out: **a cap chosen on in-sample
strength**, and measures all of them.

## 2. Candidate reductions

Every rule uses only what is known before the out-of-sample period: the IR file and the in-sample data (before the
settings file's `inSampleEnd`). The family test stays valid under any such rule, because the choice never looks at the
out-of-sample data.

| | Rule | Parameters |
|---|---|---|
| R0 | None (today) | — |
| R1 | **Near-duplicates:** patterns whose in-sample entry dates overlap (Jaccard) above a threshold are clustered; keep the one with the best in-sample score | threshold 0.5, 0.7, 0.9 |
| R2 | **In-sample cap:** keep the N patterns with the best in-sample score | N = 100, 300, 1,000 |
| R3 | R1, then R2 | the best of each |

**In-sample score.** The IR gives PAL's in-sample win rate and trade count for each pattern (`PL:86.67% Trades:15`).
The score is the binomial z of the win rate against the rate its target and stop imply by chance. Trades are short,
so a backtest over the in-sample period also gives each pattern's trade t statistic of log returns; the study uses
whichever of the two predicts out-of-sample results better (F3), and reports both. The same in-sample backtest gives
the entry dates for R1.

## 3. Experiments

**F1 — The bar after reduction.** On the XLI, XLB and EFA matrices (M = 1,000, rebuilt with the real series as column
0), take each reduced family and compute the 95th percentile of the null column maxima: the z the best pattern must
reach. This is the direct measure of what each reduction buys, independent of whether any pattern has an edge.

**F2 — Calibration and power.** On the same matrices, with each column in turn playing the real series (as in E1 and
E2 of the Romano–Wolf study):
- family-wise error under the null, for each reduced family. It should stay at or below 5%; this confirms the
  in-sample rule does not leak.
- power with planted edges at 1.5 × the detectable edge, **for patterns kept by the rule.**

**F3 — Does in-sample strength predict out-of-sample results?** A cap helps only if the patterns it keeps are the
ones more likely to have an edge. Measured on XLI, XLB and EFA: the rank correlation between each in-sample score and
the out-of-sample statistic, and the share of the top-N whose out-of-sample total log return is positive, against
the share for all patterns. If in-sample strength predicts nothing, R2 lowers the bar but keeps edges no more often
than a random sample of the same size would: that is worth knowing before building it.

**F4 — Real data.** Rejections of the family test under each reduction on the three windows. Descriptive only; the
reserves of these windows have already been read, so they are not used to choose.

## 4. How the choice is made (stated before the results)

1. Keep only the reductions whose family-wise error in F2 stays at or below 5% + 4 standard errors.
2. If F3 shows in-sample strength predicts out-of-sample results (rank correlation significantly above zero in at
   least two of three windows), choose the reduction with the highest F2 power; R2's N is the smallest whose power is
   within 2 standard errors of the best.
3. If it does not, choose R1 only (it removes redundancy without discarding information), record that a cap has no
   support on this data, and report the F1 bar for each N so the user can set a cap knowingly.

## 5. Cost

| | Estimate |
|---|---|
| In-sample backtests (entry dates, t statistics) | seconds per window |
| Matrices for F1, F2 and F4, M = 1,000 | about 7–11 minutes per window |
| Clustering 14,638 patterns by Jaccard overlap | under a minute |

## 6. Deliverables

- The study code, as hidden Catch2 tests and a scratch tool (as in the Romano–Wolf study), using
  `JointPermutationMatrix` and `StepDownPermutationTest` from branch 4a.
- This document with the results and the chosen rule.
- Then, for your approval: an opt-in `FamilyReduction` filter in palvalidator, applied before the permutation stage.
  It writes the kept family (pattern hashes, the rule and its parameters, counts before and after) to a file before
  any out-of-sample data is read, so the family is recorded in advance, as the assessment asks. Default off; no change
  to existing behavior.

## 7. How the study ran, and what was added to the plan

- **Tool.** All four experiments ran in one scratch tool, `PAL_Search_Scratch/oos_study/tools/fr_study.cpp`, on the
  XLI, XLB and EFA 7-year windows (in sample from 2000–2001 to 2016-12-30, out of sample 2017–2023), with M = 1,000
  and seed `0x46524544554345`. It needs each window's IR and in-sample data, which the unit-test data does not have,
  so no hidden Catch2 test was added. F4 and F1 use branch 4a's `buildStepDownValues` and `stepDownAdjustedPValues`
  directly. F2 computes the stratified z once per pattern and reuses it for every real column; the tool checks that
  shortcut against the library on three columns per family (tested sets and z equal) and stops if they differ.
- **F2 details.** The family-wise error uses all 1,000 null columns as the real series in turn (SE 0.007). Power uses
  100 of them, with k = 1 and k = 5 planted patterns at 1.5 × the detectable edge, chosen among the family's tested
  patterns with at least 9 closed trades.
- **Added: R4, expected testable.** The check run showed that a plain in-sample cap (R2) spends most of its places on
  patterns that cannot be tested: of XLI's 100 patterns with the best in-sample t, 3 have 9 trades out of sample. R4
  keeps only patterns whose in-sample entry rate × out-of-sample years is at least 9, and then applies the cap. It
  uses in-sample data only. This is the assessment's "drop untestable patterns", decided before the test.

## 8. Results

### F3: in-sample strength does not predict out-of-sample results

Spearman correlation between each in-sample score and the out-of-sample stratified z (total log return) over the
tested patterns, with its p-value against the same correlation on the 1,000 null columns (which carries the
dependence between patterns):

| Window | Tested | In-sample t | PAL score |
|---|---|---|---|
| XLI | 3,070 | 0.021 (p = 0.22) | 0.019 (p = 0.20) |
| XLB | 2,758 | 0.042 (p = 0.064) | 0.024 (p = 0.16) |
| EFA | 3,219 | 0.015 (p = 0.33) | 0.032 (p = 0.15) |

None is significant in any window. The share of tested patterns with a positive out-of-sample total log return is
48–51% overall, and 41–67% for the top 100–1,000 by either score, with no consistent direction. The two in-sample
scores agree with each other (Spearman 0.54–0.63), so this is not a failure of one score.

### F1, F2 and F4

| Family | Size | Tested (XLI / XLB / EFA) | Bar F1 (XLI / XLB / EFA) | Power, k = 1 | FWER (F2) | Rejections (F4) |
|---|---|---|---|---|---|---|
| R0 all | 14,100–16,539 | 3,070 / 2,758 / 3,219 | 4.19 / 4.70 / 4.24 | 0.15 / 0.17 / 0.26 | 0.047 / 0.021 / 0.038 | 0 |
| R1 Jaccard > 0.5 | −10–11% | 2,687 / 2,353 / 2,762 | 4.16 / 4.68 / 4.22 | 0.17 / 0.16 / 0.28 | 0.045 / 0.020 / 0.037 | 0 |
| R1 Jaccard > 0.7 | −4–5% | 2,908 / 2,581 / 3,014 | 4.18 / 4.68 / 4.23 | 0.19 / 0.07 / 0.17 | 0.047 / 0.020 / 0.037 | 0 |
| R4 expected testable | 1,439–2,469 | 1,196 / 1,081 / 1,703 | 3.91 / 4.19 / 4.01 | 0.37 / 0.36 / 0.34 | 0.050 / 0.046 / 0.047 | 0 |
| R4 top 1,000 (t) | 1,000 | 766 / 765 / 711 | 3.81 / 3.98 / 3.71 | 0.41 / 0.37 / 0.45 | 0.050 / 0.047 / 0.053 | 0 |
| R4 top 300 (t) | 300 | 228 / 223 / 219 | 3.45 / 3.52 / 3.44 | 0.51 / 0.54 / 0.51 | 0.051 / 0.050 / 0.049 | 0 |
| R4 top 100 (t) | 100 | 72 / 71 / 73 | 3.14 / 3.16 / 3.08 | 0.73 / 0.68 / 0.70 | 0.051 / 0.057 / 0.052 | 0 |
| R2 top 300 (PAL) | 300 | 111 / 107 / 142 | 3.24 / 3.36 / 3.25 | 0.60 / 0.64 / 0.62 | 0.048 / 0.048 / 0.054 | 0 |

The PAL-score versions of R4, the other R2 and R3 families, and power at k = 5 are in the tool's output. They follow
the same pattern: the bar depends on how many patterns are tested, not on how they were chosen.

- **Calibration holds for every family** (F2 FWER 0.020–0.060 against a limit of 0.078): a rule that uses only
  in-sample data does not leak, as expected.
- **Near-duplicate removal (R1) does almost nothing** to the bar (4.19 → 4.16 at the strongest threshold), as
  section 1 predicted: the max-statistic null already accounts for the dependence.
- **Caps lower the bar a lot** (4.2–4.7 → about 3.1 at 100 tested patterns) and roughly triple the power per kept
  pattern.
- **No family rejects any pattern in any window.** The smallest adjusted p-value over all families and windows is
  0.089 (XLB, R4 top 100 by PAL score).

## 9. Decision (by section 4)

1. **Calibrated:** every family.
2. **Does in-sample strength predict?** No: no score is significant in any of the three windows.
3. **So, by the rule: R1 only,** with the bar reported for each cap size (above).

**Without a predictive score, a cap costs more than it gains.** Power rises from about 0.2 to about 0.7, but a real
edge is found only if the cap keeps it. If the score ranks nothing, the chance of that is the kept share: 228 of
3,070 tested patterns for R4's top 300 on XLI. Discoveries per real edge would fall from about 0.15–0.26 (R0) to
about 0.5 × 0.07 ≈ 0.04. A cap helps only if the score concentrates the edges at the top, which F3 found no sign of.

**Recommendation: do not build the `FamilyReduction` filter now.** R1, the rule the decision selects, changes the bar
by less than 1%, so as a filter it would add a step and a file for no measurable gain. Two things are worth keeping:
- **Report** how many patterns the in-sample data expects to be testable (R4), next to the tested count; this is
  the assessment's reporting item and costs nothing.
- **Test the split in-sample period.** The IR scores come from the same data the search selected on, so they carry
  the winner's curse; F3 cannot tell that apart from there being no edges to find. Scoring on in-sample years the
  search never saw would. It needs a palsearch run per window with an earlier end date (for example, discovery to
  2012 and scoring 2013–2016); `fr_study` already does the scoring and the family tests. XLI's patterns trade about
  0.85 times a year, so a 4-year scoring period would score groups (R1 clusters or templates) rather than single
  patterns.
