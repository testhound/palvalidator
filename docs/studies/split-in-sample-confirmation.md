# Split in-sample period: five-market confirmation (stated in advance)

Follows `split-in-sample-study.md` (section 10). **This section was written and committed before any search or
backtest of these markets was run.** Results are added below it.

## 1. Hypothesis

In the split in-sample study, the per-pattern scoring-period score (S1: each pattern's trade t statistic over
2013–2016, a period the search never saw) had a positive rank correlation with the validation results in all three
windows (XLI 0.095, XLB 0.022, EFA 0.048), significant only on XLI. That consistency was noticed after the fact.
This test checks it on markets the study did not use.

**H1:** S1 ranks the patterns by their validation results better than chance.

## 2. Design (unchanged from the study, except the markets)

- **Markets:** EWW, KRE, MDY, XLP, XLU: all five remaining study markets, none left out after the fact.
  KRE's data starts in June 2006, so its discovery period is 6.5 years (1,643 bars) rather than 13.
- **Search:** `palsearch --setup --data <study data> --symbol <SYM> --is-end 20121231 --oos-end 20161230`, in the
  scratchpad.
- **Tool:** `ss_study`, unchanged: M = 1,000, seed `0x53504c4954`, validation 2017-01-03 to 2023-12-29, validation
  exits (maximum hold 8, no same-day exits).
- **Statistic per market:** the G2 result for S1: Spearman between S1 and the validation stratified z (total log
  return) over the tested patterns with an S1 score, and its one-sided p-value against the same correlation on the
  1,000 null columns, p = (1 + #{null ≥ real}) / 1,001.

## 3. Decision rule

- **Primary: the Simes test** on the five one-sided p-values, at 0.05: reject if p₍ₖ₎ ≤ 0.05·k/5 for some k, with the
  p-values sorted. Simes stays valid when the p-values are positively dependent, which they may be here: the
  markets share the same years.
- **Reported, not deciding:** Fisher's combination (assumes independence, so it may overstate the evidence), the
  number of positive correlations, and the G1 and G3 results.
- **If H1 is confirmed:** the scoring-period design is worth building. The next step is a design for a scoring period
  in palvalidator's pipeline, with the family chosen by S1.
- **If not:** the XLI result is taken as chance, and the line of work on choosing the family ends.

No other score, market, window or parameter will be substituted after the results are seen.

## 4. Results

Run as stated: the searches found EWW 10,051, KRE 6,182, MDY 14,102, XLP 10,107 and XLU 10,871 patterns; `ss_study`
ran unchanged on each.

| Market | Tested in validation | S1 Spearman | One-sided p |
|---|---|---|---|
| EWW | 3,215 | −0.011 | 0.620 |
| KRE | 4,134 | −0.004 | 0.538 |
| MDY | 3,804 | −0.026 | 0.801 |
| XLP | 3,853 | 0.013 | 0.398 |
| XLU | 3,636 | 0.085 | 0.049 |

- **Simes: p = 0.245. H1 is not confirmed.**
- Fisher's combination: p = 0.40. Positive correlations: 2 of 5.

Reported, not deciding:
- **G1:** the discovery score again has no correlation with the scoring-period score (Spearman −0.037 to 0.057).
- **D (discovery score) against validation:** p = 0.066 / 0.018 / 0.23 / 0.42 / 0.75. KRE's 0.018 is the only value
  below 0.05 among the eight markets of the two studies.
- **G3:** every family stays calibrated (FWER 0.035–0.063). One family rejects one pattern: KRE's top 100 expected
  testable by D (adjusted p = 0.045). The two studies ran 17 overlapping families in each of eight markets, each at a
  5% family-wise error, so one rejection is what chance would give.

## 5. Conclusion

By the rule of section 3, the XLI result of the split in-sample study is taken as chance, and the line of work on
choosing the family ends. Across the three studies (family reduction, split in-sample, this confirmation), no score
available before the validation window (the IR's win rate, the discovery t statistic, or a t statistic from in-sample
years the search never saw) ranks these patterns by their validation results in a way that holds up on new markets.
The family test rejects nothing in these markets with or without a reduction, which is the correct answer if, as
these results indicate, the pattern families have no detectable edge.
