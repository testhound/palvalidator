# Assessment of the validation pipeline: multiple selection and other issues

**Date:** 2027-01-01. **Status:** proposal; no code has been changed.

**Scope:** palvalidator's default pipeline (the Unadjusted method's permutation test on the out-of-sample window,
then the bootstrap stage and the level-0 meta-strategy), as used in the PAL pattern-search study
(`pal-pattern-search-oos.md`). The findings and numbers below come from that study and from the current code.

**Summary:** the pipeline controls the false-positive rate of each test, not of the family of tests. On a search of
tens of thousands of patterns it passes a steady stream of false discoveries whether or not any edge exists, and
its one selection correction is reported, not gated on, and too small. The forward results in the study are what
that predicts. Section 3 proposes fixes. The central ones are:
- an untouched holdout period for the final decision;
- a family-wise permutation test (Romano–Wolf step-down with a max-statistic null) in place of the Unadjusted gate,
  after fixing the problems in the current Masters implementation listed in 3.2;
- gating on a benchmark (random entries, buy-and-hold) rather than only on a cost hurdle.

## 1. The multiple-selection problem

### 1.1 The permutation stage tests each pattern on its own

The Unadjusted method gives each pattern its own p-value and keeps it if p < 0.05. Every pattern found by the search
is tested on the same out-of-sample window: about 64,000 tested on the first anchor.

- With no edge anywhere, about 5% of tested patterns pass by chance.
- After the permutation-test fix, 4.95% of tested patterns had p < 0.05 and there were 3,154 survivors, which is
  about what chance alone produces.

The stage therefore passes a false-positive rate rather than filtering for signal.

### 1.2 The bootstrap stage repeats the problem

Each survivor is kept if its own 95% lower bound on the annualized geometric return clears the cost hurdle
(`FilteringPipeline.cpp`, gate "AutoCI GeoLB >= hurdle"). There is no adjustment for the number of strategies that
go through this gate.

The bootstrap removed the most candidates (3,154 to 1,804 after the fix), but with thousands of candidates a per-test
95% bound also passes noise.

### 1.3 The selection correction is reported, not gated, and too small

`MetaSelectionOptimism.h` estimates how much the final selection flatters the level-0 meta-strategy. Its own
documentation notes two limits:
- the estimate "is reported, not gated on";
- it does not repeat the permutation stage's selection, so it is a lower limit on the selection bias.

The study confirms it under-corrects:
- mean corrected bounds were 12–15% a year at 5–7 years, against forward returns near −2%;
- the corrected-bound decision rule said trade 20 times on the first anchor and was right once.

The optimism grew with the window, from 9 points at 3 years to about 45 at 6–7 years. That is the signature of
multiple testing: a longer window gives more patterns enough trades to be tested, so the family grows and its best
members look better.

### 1.4 What is not the problem

The out-of-sample test is clean with respect to the in-sample search: patterns are found on earlier data and tested
on later data. The problem is the size of the family tested on the out-of-sample window, and that the same window is
then used again to select and size the meta-strategy.

## 2. Other issues

### 2.1 The test cannot reach the p-values a family-wise correction needs

Sequential stopping ends at 1,000 accepted permutations, or at the cap of 20,000 draws. The smallest reachable p-value
is therefore about 0.001, or about 5×10⁻⁵ at the cap.

| Correction over 40,000 tests | Threshold for the best pattern |
|---|---|
| Bonferroni or Holm at 0.05 | 1.25×10⁻⁶ |
| Benjamini–Hochberg at 0.05, one true signal | 1.25×10⁻⁶ |
| Benjamini–Hochberg at 0.05, 100 true signals | 1.25×10⁻⁴ |

A per-pattern correction added to the current test would return no survivors by construction. That would have been
the right answer in this study, but the design could not tell a real edge from none. Max-statistic methods avoid
this (section 3.2).

### 2.2 Most patterns cannot be tested, and the rest have little power

- 77–99% of patterns have fewer than 9 trades in the validation window, depending on its length, and are not tested.
- The tested patterns mostly have 9–15 trades. One test that small cannot tell a modest edge from noise.

The design depends on pooling many weak tests, which is where the multiplicity problem is worst.

### 2.3 The patterns are strongly dependent

Many of the 521 templates are near-variants on the same bars, so their trades overlap and their survivors cluster.
The effective number of tests is unknown and much smaller than the count of patterns.
- Bonferroni-type corrections ignore this and are too conservative.
- Benjamini–Hochberg is valid under positive dependence, but still needs the p-value resolution of 2.1.
- Max-statistic permutation methods (Westfall–Young, Romano–Wolf, Masters) use the dependence directly, because one
  permutation is applied to all patterns at once.

The codebase has Masters' step-down, but it still uses the old counting (section 3.2), so the pipeline has no
calibrated method that handles dependence.

### 2.4 The null is "no timing skill", not "better than the alternative"

The permutation test asks whether a pattern's entries beat shuffled data. It does not ask whether the pattern beats
buy-and-hold or random entries with the same exposure after costs. The accepted strategies never beat buy-and-hold on
the first anchor. The cost hurdle is the pipeline's only economic gate.

### 2.5 The meta-strategy pools the survivors' noise

The level-0 meta-strategy merges all accepted patterns. If most survivors are false positives, the merge behaves like
random entries plus costs; forward, it sat at the 46th–64th percentile of random entries. Merging adds trades, not
signal.

### 2.6 Earlier results with the old counting

Before PR #367 the U-shaped p-values made the permutation stage far too generous (9,963 survivors against 3,154
after), and the Wilson floor near 0.009 left Benjamini–Hochberg without resolution. Earlier results from the
Unadjusted, Benjamini–Hochberg, Masters or Romano–Wolf methods carry that bias. palvalidator now warns when the last
three are selected (PR #369).

## 3. Proposed fixes

The fixes are in order of priority. The first does not depend on the others and gives an honest final answer even if
the rest are never done.

### 3.1 Keep an untouched holdout period for the final decision

Split the data three ways:
1. **In-sample:** the search.
2. **Validation:** every test, filter and selection, including the meta-strategy's composition.
3. **Holdout:** the final go/no-go, used once, on the single meta-strategy that leaves step 2.

The holdout decision is one test, so it needs no multiplicity correction. Its result is unbiased by every choice made
before it, including ones the corrections below miss (settings tried, templates dropped, windows compared).

Costs and limits:
- It spends data. With about 3 years of holdout, a single meta-strategy's test has modest power; the decision rule
  should be stated, with its power, before the holdout is read.
- A holdout that is read, acted on and read again is no longer a holdout. Record each use.

This is what the study's forward periods did after the fact. The proposal is to make it part of the pipeline.

### 3.2 Use a family-wise permutation test: Romano–Wolf step-down with a max-statistic null

**Recommendation:** yes, use an adjustment of this kind, but not the current Masters implementation as it is.

Romano–Wolf's step-down (which Masters' method implements) is the right kind of test here:
- **It controls the family-wise error rate strongly,** under any mix of true and false nulls.
- **It handles dependence.** One synthetic market is generated per permutation and every pattern is scored on it,
  so the null of the maximum statistic carries the correlation between patterns. Near-duplicate patterns cost little
  power.
- **It removes the resolution problem of 2.1.** The best pattern's adjusted p-value is its rank against the
  permutation maxima, so 1,000–5,000 joint permutations resolve p = 0.05 well. No pattern needs a p-value of 10⁻⁶.

Benjamini–Hochberg is the weaker choice here. It needs per-pattern p-values at the resolution of 2.1, and false
discovery control is a poor fit for a meta-strategy that merges every survivor: 5% false discoveries among few true
ones still dilutes the merge.

The current `MastersRomanoWolf` and `MastersPermutationTestComputationPolicy` need these changes first:

1. **Studentize the statistic, or use min-p.** The maximum is taken over raw statistics. Patterns with more trades
   have statistics on a different scale, so they dominate the maximum and the rest have almost no power. Either
   divide each pattern's statistic by its standard error, or use the Westfall–Young min-p form, in which each
   pattern's statistic is first turned into its marginal p-value within the same permutations.
2. **Handle permutations below the minimum trade count.** A pattern with fewer than the minimum trades in a
   permutation gets the lowest possible score. That shrinks the null maximum and makes the test too liberal, the
   same failure as the old Unadjusted counting. The matched-count design of PR #367 accepts or rejects a permutation
   for each pattern, which does not carry over to joint permutations directly. Options to compare:
   - score a pattern only in permutations where its trade count is within ±25% of the real count, and take the
     maximum over the patterns that qualify in that permutation;
   - compare each pattern with its own matched null within the joint draws (the min-p form).
   As with PR #367, choose between them on a synthetic null and on real data, and keep the design that is calibrated.
3. **Reuse the permutations across steps.** The loop draws new permutations and re-backtests every active pattern at
   each step, so the cost is steps × permutations × patterns. Storing one matrix of permuted statistics (patterns ×
   permutations) and running the step-down on it gives the same test at the cost of one pass. At about 40,000 patterns
   this is what makes the method practical.
4. **Calibrate it the way PR #367 was:** synthetic null with no edge (family-wise error near 5%), planted-signal runs
   for power, and the before/after on the study's data.

The step-down is conservative over tens of thousands of patterns. Sections 3.4 and 3.6 reduce the family and raise the
trade counts, and both improve its power.

### 3.3 Gate on a selection-corrected bound that includes every selection step

If a bound on the meta-strategy's return is kept as a gate, it must be corrected for all the selection on the
validation window:
- repeat the permutation stage's selection inside each bootstrap replicate, not only the final selection;
- gate on the corrected bound, not the regular one.

With a holdout (3.1), this gate becomes a filter before the holdout rather than the final decision, and it can be
simpler.

### 3.4 Make the family smaller and state it in advance

- **Fix the family before the validation data is read:** templates, sides, exits and window. Record it, as the
  study's screen did.
- **Remove near-duplicates.** Cluster patterns by trade overlap in the in-sample period (for example, Jaccard
  overlap of entry dates above a threshold) and keep one per cluster, chosen on in-sample data only.
- **Drop patterns that cannot be tested** before the test, and report how many were dropped.

A smaller family raises the power of every family-wise method and makes the size of the correction visible.

### 3.5 Compare with a benchmark as part of the decision

Add a benchmark gate on the validation window, and use the same benchmark in the holdout:
- **Random entries:** the meta-strategy's percentile against random-entry portfolios with the same trades per year,
  sides and exits (the study's baseline). Require, for example, the 90th percentile or above.
- **Buy-and-hold:** return scaled by time in the market, with dividends where available.

This tests what a trading decision actually needs: better than the cheapest alternative, not only better than
shuffled data.

### 3.6 Choose the window length by power, not by pass rate

- Report the share of patterns that can be tested and the trade counts of the tested ones, for each window length.
- Choose the validation window so that a single pattern of the size worth trading has a stated power (for example,
  80% for the smallest edge that clears costs). The study's window lengths left most patterns untested and the rest
  at 9–15 trades.
- Where data is too short for that, say so and do not trade, rather than pooling weak tests.

### 3.7 Use the Unadjusted p-values as a diagnostic, not a gate

The calibrated Unadjusted p-values are still useful for a check on the whole family: the histogram, the share below
0.05 and π0 show whether any signal is present. The study's screen used them that way. Report them, but do not select
patterns with them.

### 3.8 Keep the calibration checks as tests

Add the synthetic-null check to the test suite for every method that gates: p-values uniform (or family-wise error
near nominal) on a series with no edge. The bug of section 2.6 went unnoticed because no such check existed.

## 4. What this would have changed in the study

With 3.1 and 3.2, the study's outcome would most likely have been reached directly: no patterns surviving the
family-wise test, or a meta-strategy that fails the holdout. That is the same conclusion, reached without first
accepting thousands of strategies and trading them forward. None of the fixes would have created an edge; they make
the pipeline report the absence of one, and make a real one, where it exists, identifiable.

## 5. Open questions

- **Which form of the joint null** (3.2, item 2) is calibrated with the matched trade counts. This needs the same
  comparison on synthetic and real data that PR #367 used.
- **How much power the step-down keeps** over a family of 40,000 dependent patterns, before and after the reduction
  of 3.4. A planted-signal study would answer it.
- **Whether to reopen the line of work.** The study closed the PAL pattern search. These fixes matter for any future
  search that palvalidator validates, whether or not that line is reopened.
