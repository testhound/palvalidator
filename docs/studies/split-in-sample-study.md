# Split in-sample period: design study

Follows the family reduction study (`family-reduction-study.md`, section 9). Sections 1–7 are the plan as approved before
any study code was written; sections 8–10 are the results and the conclusion. The study changes no production behavior and no
palsearch code: it uses palsearch's existing `--is-end` and `--oos-end` options.

## 1. Question

The family reduction study found that in-sample strength does not predict out-of-sample results in the XLI, XLB and
EFA 7-year windows. The in-sample scores (the IR's win rate, the in-sample trade t statistic) come from the same data
the search selected the patterns on, so two explanations fit:

- **Winner's curse:** the scores are dominated by the luck the search selected for, and hide a real edge that a
  fresh score would show.
- **No edge:** there is no edge in these pattern families for any score to find.

This study separates them. The search runs on an earlier part of the in-sample period; the patterns it finds are
scored on the later part, which the search never saw; the validation window is unchanged.

| | Discovery | Scoring | Validation | Reserved |
|---|---|---|---|---|
| Today | 2000–2016 (search and IR scores) | — | 2017–2023 | 2024 → |
| Split | 2000–2012 (search) | 2013–2016 | 2017–2023 | 2024 → |

## 2. Searches

- One palsearch run per window, in the scratchpad (not in the study folders), with the study's settings except the
  dates: `palsearch --setup --data <study data> --symbol <SYM> --is-end <last bar of 2012> --oos-end 20161230`.
  palsearch's "out-of-sample" period is then the scoring period. Its target and stop widths come from the shorter
  in-sample period, as part of discovery.
- Markets: XLI, XLB and EFA, as in the two earlier studies.

## 3. Scores

All scores use the validation exits (maximum hold 8, no same-day exits), so they describe the rule that is validated.

| | Score | Data |
|---|---|---|
| D | the discovery score: in-sample trade t statistic over 2000–2012 (as in the family reduction study) | discovery |
| S1 | **per pattern:** trade t statistic over 2013–2016 | scoring |
| S2 | **per group:** the same, with the scoring-period trades of all the group's patterns pooled; a group is one template in one search mode and one side (XLI's 14,638 patterns form 871 groups) | scoring |

Why S2: XLI's patterns trade about 0.85 times a year, so a 4-year scoring period gives a pattern 3–4 trades, too few
to rank it. A group pools about 17 patterns and several dozen trades. S2 ranks templates ("this template works on
this market"); each pattern gets its group's score.

## 4. Experiments

**G1 — Does the discovery score hold up in the scoring period?** Spearman between D and S1 over the patterns with at
least 2 scoring trades. A winner's curse shows as a correlation near zero. This is a direct measure of how much of
the in-sample score is selected luck.

**G2 — Does each score predict the validation results?** As F3 of the family reduction study: Spearman between each
score (D, S1, S2) and the validation window's stratified z (total log return) over the tested patterns, with its
p-value against the same correlation on the 1,000 null columns. Also the share with a positive validation return
for the top N by each score.

**G3 — The family test on families chosen by the scores.** As F1, F2 and F4 of the family reduction study, for the top
100, 300 and 1,000 expected-testable patterns by D, S1 and S2, and for S2's top 10, 30 and 100 groups (all their
patterns): the bar, the family-wise error, power with planted edges, and the rejections on the real series.

## 5. How the conclusion is drawn (stated before the results)

1. **If S1 or S2 predicts the validation results** (p < 0.05 in at least two of three windows) **and D does not,**
   the winner's curse is real and the split is the fix. The next step would be a design for it in the pipeline:
   a scoring period in palvalidator's settings, and the family chosen by the best of S1 and S2 (by G3 power).
2. **If none predicts,** the scores carry no information about these patterns' validation results. Together with the
   family test rejecting nothing, the conclusion is that these pattern families show no detectable edge in these
   markets, and family reduction ends here.
3. **If D predicts as well as S1 or S2,** the split adds nothing over the full in-sample score.

G1 is reported either way; it does not decide on its own.

## 6. Cost

| | Estimate |
|---|---|
| palsearch, per window | measured on the first run (32 threads) |
| Scores and matrix, per window (the family reduction tool, extended) | about 12 minutes |

## 7. Deliverables

- The scratch tool, extended from `fr_study` (outside the repo, as before).
- This document with the results and the conclusion.
- No change to palvalidator or palsearch.

## 8. How the study ran

- **Searches.** `palsearch --setup --is-end 20121231 --oos-end 20161230` on the study's data files, in the scratchpad.
  Each search took about a second. Patterns: XLI 10,923, XLB 10,967, EFA 11,690 (against 14,100–16,539 with
  discovery to 2016).
- **Tool.** `PAL_Search_Scratch/oos_study/tools/ss_study.cpp`, derived from `fr_study` (the family reduction study),
  M = 1,000, seed `0x53504c4954`, validation 2017-01-03 to 2023-12-29. Trade returns for D, S1 and S2 come from each
  closed position's return, with the validation exits. A group's pooled trades keep one trade per entry day, so
  patterns that take the same trade count it once; a group needs 10 pooled trades to be scored.
- **Scored.** Patterns average 14 trades in discovery and 4.2–4.7 in the scoring period. S1 scores 85% of the
  patterns (at least 2 scoring trades). S2 scores 648–666 of 786–809 groups, with a median of 48–55 pooled trades.
- **Families for G3:** the patterns expected to be testable in validation (from their discovery and scoring entry
  rate), capped at the top 100 / 300 / 1,000 by each score, and all the patterns of S2's top 10 / 30 / 100 groups.

## 9. Results

### G1: the discovery score does not carry into the scoring period

| Window | Spearman(D, S1), patterns | Spearman(mean D, S2), groups |
|---|---|---|
| XLI | −0.005 (9,269) | 0.140 (660) |
| XLB | 0.031 (9,221) | 0.193 (666) |
| EFA | 0.003 (9,935) | −0.191 (648) |

A pattern's discovery t statistic says nothing about its t statistic in the next four years. At the group level the
sign is mixed. The median scoring-period t is slightly negative in every window (−0.03 to −0.05).

### G2: which scores predict the validation results

Spearman correlation with the validation stratified z, p-value against the 1,000 null columns:

| Window | Tested | D (discovery) | S1 (scoring, per pattern) | S2 (scoring, per group) |
|---|---|---|---|---|
| XLI | 3,848 | 0.002 (p = 0.46) | **0.095 (p = 0.009)** | **0.132 (p = 0.035)** |
| XLB | 3,781 | 0.010 (p = 0.39) | 0.022 (p = 0.24) | 0.030 (p = 0.31) |
| EFA | 4,154 | −0.008 (p = 0.62) | 0.048 (p = 0.057) | 0.028 (p = 0.23) |

The share of tested patterns with a positive validation return: 45% / 51% / 53% overall; for the top 300 expected
testable by S1, 54% / 55% / 52%; by D, 48% / 54% / 50%.

### G3: the family test

| Family | Bar (XLI / XLB / EFA) | Power, k = 1 | FWER | Rejections |
|---|---|---|---|---|
| all | 4.18 / 4.65 / 4.24 | 0.23 / 0.16 / 0.14 | 0.045 / 0.030 / 0.042 | 0 |
| expected testable | 4.01 / 4.33 / 4.05 | 0.30 / 0.20 / 0.34 | 0.050 / 0.044 / 0.049 | 0 |
| top 100 by S1 | 3.16 / 3.20 / 2.97 | 0.73 / 0.77 / 0.68 | 0.049 / 0.053 / 0.050 | 0 |
| top 300 by S1 | 3.40 / 3.53 / 3.34 | 0.55 / 0.60 / 0.60 | 0.056 / 0.051 / 0.052 | 0 |
| S2 top 10 groups | 2.85 / 3.01 / 2.82 | 0.81 / 0.73 / 0.79 | 0.062 / 0.056 / 0.049 | 0 |

Every family stays calibrated (FWER 0.030–0.062). No family rejects any pattern in any window; the smallest adjusted
p-values are 0.059 (XLB, S2 top 10 groups) and 0.069 (XLB, top 100 by S2). The rest of the families are in the tool's
output and show the same.

## 10. Conclusion (by section 5)

**Rule 1 is not met.** A fresh score predicts the validation results at p < 0.05 in one window of three (XLI, both
S1 and S2), not two. **D predicts in none.** By rule 2, the conclusion is that these pattern families show no
detectable edge in these markets that a family could be chosen by, and family reduction ends here.

What the study does show:
- **The in-sample score the search produces is selected luck.** The discovery t statistic has no correlation with the
  same pattern's results in the next four years (G1) or in validation (G2), in any window. Ranking or capping the
  IR by it, as the family reduction study did, cannot help.
- **The fresh score leans the right way, weakly.** S1's correlation is positive in all three windows (0.095, 0.022,
  0.048). This was not the pre-stated test and the windows are not independent (the same years; XLI and XLB are both
  US sectors), so it is a reason for a further test, not a result. Even if real, a rank correlation of 0.02–0.10
  moves the share of profitable patterns in the top 300 by a few points; no family chosen by it produced a rejection.

**If the line is pursued**, the next test should be stated in advance and run on the markets not used here (EWW,
KRE, MDY, XLP, XLU): S1 only, one-sided, with the windows' p-values combined. The searches take seconds and the tool
about 10 minutes per window.

## 11. Rerun of the XLI window with the series cut (branch validation/joint-matrix-range-cut)

The cross-market study (section 13 there) found that `JointPermutationMatrix` permuted the security's whole loaded
history (2000–2026), while palvalidator's production test first cuts the series to the validation range. So this
study's nulls were built from returns outside 2017–2023. The matrix now cuts the series to its range before
permuting. The XLI window was rerun with the same tool, M and seed:

| | Original (whole history) | Rerun (cut to 2017–2023) |
|---|---|---|
| Patterns tested in validation | 3,848 | 3,881 |
| G2, D | 0.002 (p = 0.46) | 0.004 (p = 0.44) |
| G2, S1 | 0.095 (p = 0.009) | 0.076 (p = 0.013) |
| G2, S2 | 0.132 (p = 0.035) | 0.084 (p = 0.070) |
| G3 rejections, all 14 families | 0 | 0 |
| G3 FWER of the null columns | 0.045–0.062 | 0.043–0.056 |
| G3 power, k = 1, top 100 by S1 | 0.73 | 0.69 |

**The conclusion does not change.** S1 still predicts in XLI at p < 0.05 and D still does not. S2 drops to p = 0.070,
so XLI now supports only one fresh score instead of two. Either way a fresh score predicts in one window of three,
and rule 1 needs two. No family rejects anything, and calibration is unchanged, as expected: the null columns were
always exchangeable with each other. XLB, EFA and the five-market confirmation were not rerun. The confirmation's
conclusion (Simes p = 0.245) was a negative one, and the change seen here is small compared with the gap between
0.245 and 0.05.
