// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "DecayAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <utility>

#include "DecimalConstants.h"
#include "number.h"

namespace palholdinganalysis
{
  using mkc_timeseries::DecimalConstants;

  namespace
  {
    /**
     * Compute the IS profit factor for a single pattern's trades:
     *   PF = sum(positive PnL) / |sum(negative PnL)|
     *
     * For patterns with no losing trades, returns a large sentinel value
     * (we conventionally cap at 100.0 here so these patterns sort into
     * the high-edge bucket without producing infinity in downstream code).
     *
     * For patterns with no winning trades, returns 0.0.
     */
    double computeProfitFactor(const std::vector<Decimal>& patternTradesPnL)
    {
      double sumPos = 0.0;
      double sumNeg = 0.0;
      for (const auto& pnl : patternTradesPnL)
      {
        const double v = num::to_double(pnl);
        if (v > 0.0) sumPos += v;
        else if (v < 0.0) sumNeg += -v;
      }
      if (sumPos == 0.0) return 0.0;
      if (sumNeg == 0.0) return 100.0;  // sentinel for "no losers"
      return sumPos / sumNeg;
    }

    /**
     * Compute a short-window win rate for one pattern: the fraction of
     * its trades whose trajectory at bar 2 has MFE strictly greater than zero.
     * This is the HP-independent edge proxy used for --weight-by-edge.
     *
     * Trades whose trajectory has fewer than 2 points are excluded from
     * both the numerator and denominator, since by definition they have
     * no bar-2 MFE to inspect. This exclusion is specific to the
     * win-rate proxy; the main decay analysis includes single-bar trades.
     */
    double computeShortWindowWinRate(const std::vector<TradeTrajectoryRecord>& patternTrades)
    {
      unsigned long eligible = 0;
      unsigned long winners  = 0;
      const Decimal zero = DecimalConstants<Decimal>::DecimalZero;
      for (const auto& trade : patternTrades)
      {
        const auto& traj = trade.getTrajectory();
        if (traj.size() < 2) continue;
        ++eligible;
        if (traj[1].getMfe() > zero) ++winners;
      }
      if (eligible == 0) return 0.0;
      return static_cast<double>(winners) / static_cast<double>(eligible);
    }

    /**
     * Assign each value in `values` to a bucket index in [0, numBuckets)
     * based on its sorted rank position. Returns a vector of bucket
     * indices the same length as `values`, in original order.
     *
     * Ties are broken by index, which means that two values that compare
     * equal can land in different buckets. This is acceptable for our
     * use case: we are bucketing *trades* by their pattern's profit
     * factor, and we want each bucket to receive roughly the same
     * number of trades, even if that means some pattern's trades are
     * split across two adjacent buckets when its PF equals a cutpoint.
     *
     * For K=3 with N=150 values: rank 0..49 → bucket 0, rank 50..99 →
     * bucket 1, rank 100..149 → bucket 2.
     */
    std::vector<unsigned int>
    assignBucketsByRank(const std::vector<double>& values, unsigned int numBuckets)
    {
      std::vector<unsigned int> assignments(values.size(), 0);
      if (numBuckets < 2 || values.empty()) return assignments;

      // Compute the sorted-rank position of each original index.
      const size_t n = values.size();
      std::vector<size_t> indices(n);
      for (size_t i = 0; i < n; ++i) indices[i] = i;
      std::sort(indices.begin(), indices.end(),
                [&values](size_t a, size_t b) { return values[a] < values[b]; });

      for (size_t rank = 0; rank < n; ++rank)
      {
        const size_t origIdx = indices[rank];
        // Bucket boundary: rank in [bucket * n / K, (bucket+1) * n / K).
        // Use floor division to map rank to bucket.
        const unsigned int bucket = static_cast<unsigned int>(
            (rank * numBuckets) / n);
        assignments[origIdx] = std::min(bucket, numBuckets - 1);
      }
      return assignments;
    }

    /**
     * Convert a bucket index in [0, K) into a human-readable label like
     * "low", "mid", "high" for K=3, or "q1", "q2", ... for larger K.
     */
    std::string bucketLabel(unsigned int bucket, unsigned int numBuckets)
    {
      if (numBuckets == 3)
      {
        if (bucket == 0) return "low";
        if (bucket == 1) return "mid";
        return "high";
      }
      if (numBuckets == 2)
      {
        return (bucket == 0) ? "low" : "high";
      }
      std::ostringstream oss;
      oss << "q" << (bucket + 1);
      return oss.str();
    }

    /**
     * Per-pattern aggregation of a TrajectoryPool's records.
     * Patterns are keyed by patternHash; each entry holds the list of
     * records for that pattern.
     */
    using PatternMap = std::map<std::string, std::vector<TradeTrajectoryRecord>>;

    PatternMap groupRecordsByPattern(const TrajectoryPool& pool)
    {
      PatternMap byPattern;
      for (const auto& rec : pool)
      {
        byPattern[rec.getPatternHash()].push_back(rec);
      }
      return byPattern;
    }
  } // anonymous namespace


  // ------------------------------------------------------------------
  // DecayAnalyzer::buildCurve
  //
  // The core computation. For each bar N from 1 to maxHoldingPeriod:
  //   - openSet[N]   = trades with exitBar >= N
  //   - cond_E[N]    = weighted mean of openSet[N]'s terminal PnL
  //   - SE[N]        = stdev of openSet[N]'s terminal PnL / sqrt(n_open)
  //   - marginal[N]  = cond_E[N+1] - cond_E[N]   (zero for N == maxBar)
  // ------------------------------------------------------------------

  DecayCurve DecayAnalyzer::buildCurve(
      const std::vector<Decimal>& tradesPnL,
      const std::vector<unsigned int>& tradesExitBar,
      const std::vector<double>& tradesWeight) const
  {
    DecayCurve curve;
    if (tradesPnL.empty()) return curve;

    const unsigned int maxBar = mRequest.getMaxHoldingPeriod();
    curve.reservePoints(maxBar);

    // Total weight is needed for fractionOpen denominator.
    double totalWeight = 0.0;
    for (double w : tradesWeight) totalWeight += w;
    if (totalWeight <= 0.0) return curve;

    // For each bar N, compute conditional weighted mean and stderr.
    // Doing this in a single O(N_bars * N_trades) pass; trades pools are
    // typically tens of thousands and bar counts are small (<= 20), so
    // this is well under a second even for the full 7000-pattern pool.
    std::vector<Decimal> condMeanPerBar(maxBar, DecimalConstants<Decimal>::DecimalZero);
    std::vector<Decimal> stderrPerBar(maxBar, DecimalConstants<Decimal>::DecimalZero);
    std::vector<unsigned long> openCountPerBar(maxBar, 0);
    std::vector<double> openWeightPerBar(maxBar, 0.0);

    for (unsigned int bar = 1; bar <= maxBar; ++bar)
    {
      double sumW = 0.0;
      double sumWX = 0.0;
      double sumWXX = 0.0;
      unsigned long count = 0;

      for (size_t i = 0; i < tradesPnL.size(); ++i)
      {
        if (tradesExitBar[i] < bar) continue;  // already exited
        const double w = tradesWeight[i];
        const double x = num::to_double(tradesPnL[i]);
        sumW   += w;
        sumWX  += w * x;
        sumWXX += w * x * x;
        ++count;
      }

      const unsigned int idx = bar - 1;
      openCountPerBar[idx]  = count;
      openWeightPerBar[idx] = sumW;

      if (sumW > 0.0)
      {
        const double mean = sumWX / sumW;
        condMeanPerBar[idx] = num::fromString<Decimal>(std::to_string(mean));

        // Weighted standard error: sqrt(weighted_variance / n_eff).
        // Using the standard weighted-variance estimator and treating
        // the weighted count as n_eff for the SE.
        if (count >= 2)
        {
          const double var = std::max(0.0, sumWXX / sumW - mean * mean);
          // n_eff for unbiased SE: use unweighted count for simplicity
          // (weights here are pattern-level edge proxies, not sample weights).
          const double se  = std::sqrt(var / static_cast<double>(count));
          stderrPerBar[idx] = num::fromString<Decimal>(std::to_string(se));
        }
      }
    }

    // Now assemble the points with marginals.
    for (unsigned int bar = 1; bar <= maxBar; ++bar)
    {
      const unsigned int idx = bar - 1;
      const double fractionOpen = openWeightPerBar[idx] / totalWeight;

      Decimal marginal = DecimalConstants<Decimal>::DecimalZero;
      if (bar < maxBar && openCountPerBar[idx] > 0 && openCountPerBar[idx + 1] > 0)
      {
        marginal = condMeanPerBar[idx + 1] - condMeanPerBar[idx];
      }

      curve.appendPoint(DecayCurvePoint(
          bar,
          fractionOpen,
          openCountPerBar[idx],
          condMeanPerBar[idx],
          stderrPerBar[idx],
          marginal));
    }

    return curve;
  }


  // ------------------------------------------------------------------
  // DecayAnalyzer::findRecommendation
  //
  // Plateau-end rule (replaces the legacy "first non-positive marginal"
  // rule, which produced systematically misleading recommendations on
  // anomaly-style strategies where the bar-2 conditioning-set composition
  // shift triggered the algorithm at the resolution boundary rather than
  // the edge-degradation point).
  //
  // The plateau-end rule:
  //
  //   1. Take cond_E[bar 2] as the reference value (the population edge
  //      after the first resolution wave). For systems without "no exit
  //      on entry day," bar 1 would be the natural reference; we use
  //      bar 2 because it's the first conditioning set that excludes
  //      gap-resolved trades.
  //
  //   2. Compute the threshold = reference * plateauThresholdFraction.
  //      Default fraction is 0.75 (a 25% drop below baseline).
  //
  //   3. Search bars [2, maxHp - sustainmentBars] for the smallest bar N
  //      such that:
  //        - tradesOpen[N] >= 30 (sample-size floor)
  //        - cond_E[N+1], cond_E[N+2], ..., cond_E[N+sustainmentBars] are
  //          ALL strictly below the threshold (sustained break)
  //
  //      Returns N as the recommendation: the last "good" bar before
  //      the sustained drop.
  //
  //   4. If no qualifying break exists, recommend the boundary
  //      (atBoundary = true). This correctly handles rising or stable
  //      curves where edge does not degrade within the search range.
  //
  // Diagnostic: also compute what the legacy rule would have recommended
  // (the first bar with non-positive marginal), for comparison in the
  // report. This is informational only; it does not affect the primary
  // recommendation.
  //
  // The bar 1 to bar 2 transition is excluded from the search because
  // (a) cond_E[1] equals cond_E[2] in systems with "no exit on entry day,"
  // making the marginal a bookkeeping zero, and (b) when bar 1 includes
  // gap-resolved trades, the bar 1 -> bar 2 marginal reflects conditioning-
  // set composition rather than edge decay.
  // ------------------------------------------------------------------

  void
  DecayAnalyzer::findRecommendation(const DecayCurve& curve,
                                    DecayAnalysisResult& result) const
  {
    constexpr unsigned long minSampleAtRecommendation = 30;
    const Decimal zero = DecimalConstants<Decimal>::DecimalZero;
    const unsigned int maxHp = mRequest.getMaxHoldingPeriod();

    if (curve.empty())
    {
      result.mRecommendedHoldingPeriod = maxHp;
      result.mAtBoundary = true;
      result.mFirstNonPositiveMarginalBar = 0;
      result.mPlateauReferenceValue = zero;
      result.mPlateauThresholdValue = zero;
      return;
    }

    // -- Diagnostic: legacy rule (first non-positive marginal) --
    // We compute this even though it's not used for the primary
    // recommendation, because the report shows it for comparison.
    result.mFirstNonPositiveMarginalBar = 0;  // 0 means "not found"
    {
      const size_t lastIndex = curve.size() - 1;
      for (size_t i = 1; i < lastIndex; ++i)  // skip bar 1
      {
        const auto& point = curve.at(i);
        if (point.getTradesOpen() < minSampleAtRecommendation) continue;
        if (point.getMarginalPnLPercent() <= zero)
        {
          result.mFirstNonPositiveMarginalBar = point.getBarNumber();
          break;
        }
      }
    }

    // -- Plateau-end rule --
    // Bar 2 is the reference. If the curve doesn't have a bar 2 (e.g.,
    // maxHp=1 which is forbidden by the request validator), fall back
    // to bar 1.
    const Decimal& reference = curve.size() >= 2
                                   ? curve.at(1).getConditionalExpectedPnLPercent()
                                   : curve.at(0).getConditionalExpectedPnLPercent();
    result.mPlateauReferenceValue = reference;

    // Threshold computation. Convert the double fraction to Decimal
    // for the comparison; the threshold's numerical precision is
    // not critical (we're looking for ~25% drops, not basis points).
    const Decimal thresholdFraction =
        num::fromString<Decimal>(std::to_string(mRequest.getPlateauThresholdFraction()));
    const Decimal threshold = reference * thresholdFraction;
    result.mPlateauThresholdValue = threshold;

    const unsigned int sustainment = mRequest.getPlateauSustainmentBars();
    const size_t curveSize = curve.size();

    // Search bars [2, lastSearchableBar]. The search bar N requires that
    // bars N+1, N+2, ..., N+sustainment all exist in the curve, so
    // lastSearchableBar = curveSize - sustainment.
    if (curveSize <= sustainment)
    {
      // Curve too short to evaluate any sustained break.
      result.mRecommendedHoldingPeriod = maxHp;
      result.mAtBoundary = true;
      return;
    }

    const size_t lastSearchableIndex = curveSize - sustainment - 1;

    // Skip bar 1 (curve.at(0)); start at bar 2 (curve.at(1)).
    for (size_t i = 1; i <= lastSearchableIndex; ++i)
    {
      const auto& point = curve.at(i);
      if (point.getTradesOpen() < minSampleAtRecommendation) continue;

      // Sustainment check: bars i+1, i+2, ..., i+sustainment must all
      // have (a) cond_E strictly below threshold AND (b) tradesOpen
      // >= the sample-size floor.
      //
      // The sample-size requirement on lookahead bars protects against
      // false positives from the curve's tail. When the trajectory pool's
      // longest trade has resolved by some bar, all bars beyond have
      // tradesOpen=0 and cond_E=0, which trivially satisfies "below
      // threshold." Without the lookahead sample-size check, the rule
      // would fire spuriously at the first bar after which the
      // conditioning set runs out, treating "no evidence" as "evidence
      // of edge collapse."
      bool allBelow = true;
      for (unsigned int k = 1; k <= sustainment; ++k)
      {
        const auto& lookaheadPoint = curve.at(i + k);
        if (lookaheadPoint.getTradesOpen() < minSampleAtRecommendation)
        {
          allBelow = false;
          break;
        }
        const Decimal& v = lookaheadPoint.getConditionalExpectedPnLPercent();
        if (v >= threshold)
        {
          allBelow = false;
          break;
        }
      }
      if (allBelow)
      {
        result.mRecommendedHoldingPeriod = point.getBarNumber();
        result.mAtBoundary = false;
        return;
      }
    }

    // No qualifying sustained break. Boundary case.
    result.mRecommendedHoldingPeriod = maxHp;
    result.mAtBoundary = true;
  }


  // ------------------------------------------------------------------
  // DecayAnalyzer::analyze
  // ------------------------------------------------------------------

  DecayAnalysisResult DecayAnalyzer::analyze()
  {
    DecayAnalysisResult result;
    const TrajectoryPool& pool = mRequest.getPool();

    mOutputStream << "Decay analysis\n";
    mOutputStream << "  Pool size: " << pool.size() << " trade records\n";
    mOutputStream << "  Max holding period: " << mRequest.getMaxHoldingPeriod() << "\n";

    if (pool.empty())
    {
      mOutputStream << "  Pool is empty; no analysis to perform.\n";
      result.mRecommendedHoldingPeriod = mRequest.getMaxHoldingPeriod();
      result.mAtBoundary = true;
      return result;
    }

    // Group records by pattern hash. We need this for edge bucketing
    // (per-pattern PF) and for weight-by-edge (per-pattern win rate).
    const PatternMap byPattern = groupRecordsByPattern(pool);
    mOutputStream << "  Distinct patterns: " << byPattern.size() << "\n";

    // Flatten all eligible records into PnL and exitBar vectors, with
    // per-trade weights. Default weights are 1.0 (unweighted).
    std::vector<Decimal> allPnL;
    std::vector<unsigned int> allExitBars;
    std::vector<double> allWeights;

    // Per-trade pattern PF, recorded for the bucketing pass below.
    std::vector<double> allPatternPF;

    allPnL.reserve(pool.size());
    allExitBars.reserve(pool.size());
    allWeights.reserve(pool.size());
    allPatternPF.reserve(pool.size());

    for (const auto& kv : byPattern)
    {
      const auto& patternHash = kv.first;
      (void) patternHash;
      const auto& records     = kv.second;

      // Per-pattern proxies
      std::vector<Decimal> patternPnL;
      patternPnL.reserve(records.size());
      for (const auto& r : records) patternPnL.push_back(r.getTerminalPnLPercent());

      const double pf       = computeProfitFactor(patternPnL);
      const double winRate2 = computeShortWindowWinRate(records);

      const double weight = mRequest.getWeightByEdge() ? winRate2 : 1.0;

      for (const auto& rec : records)
      {
        // Include all records regardless of trajectory length. Trades that
        // exited at bar 1 (single-bar trajectories) contribute to the bar 1
        // conditional mean only — they have already exited by the bar 2
        // conditioning set's start. For bars 2 and later, only records
        // with exitBar >= N contribute, which is enforced inside buildCurve
        // via "if (tradesExitBar[i] < bar) continue;".
        //
        // Including exitBar=1 trades makes the bar 1 figure represent the
        // true population expected P&L. Excluding them (as the original
        // implementation did) made bar 1 and bar 2 conditioning sets
        // identical, hiding the contribution of trades resolved by overnight
        // gap or other fast-resolution mechanisms.
        //
        // mExcludedTradeCount is preserved for diagnostic purposes but is
        // expected to be zero in production: every constructed
        // TradeTrajectoryRecord has trajectory.size() == exitBar >= 1.
        if (rec.getTrajectory().empty())
        {
          ++result.mExcludedTradeCount;
          continue;
        }
        ++result.mEligibleTradeCount;
        allPnL.push_back(rec.getTerminalPnLPercent());
        allExitBars.push_back(rec.getExitBar());
        allWeights.push_back(weight);
        allPatternPF.push_back(pf);
      }
    }

    mOutputStream << "  Eligible trades: " << result.mEligibleTradeCount;
    if (result.mExcludedTradeCount > 0)
    {
      mOutputStream << " (excluded " << result.mExcludedTradeCount
                    << " malformed records)";
    }
    mOutputStream << "\n";

    // Build the primary (unweighted) curve regardless of whether
    // --weight-by-edge was requested. We always want it for the report.
    std::vector<double> unweighted(allPnL.size(), 1.0);
    result.mPrimaryCurve = buildCurve(allPnL, allExitBars, unweighted);

    findRecommendation(result.mPrimaryCurve, result);

    mOutputStream << "  Recommended HP: " << result.mRecommendedHoldingPeriod;
    if (result.mAtBoundary)
      mOutputStream << " (at boundary; consider extending --max-hp)";
    mOutputStream << "\n";
    if (result.mFirstNonPositiveMarginalBar > 0
        && result.mFirstNonPositiveMarginalBar != result.mRecommendedHoldingPeriod)
    {
      mOutputStream << "  (Legacy first-non-positive-marginal rule would have recommended HP="
                    << result.mFirstNonPositiveMarginalBar << ")\n";
    }

    // Build the optional weighted curve.
    if (mRequest.getWeightByEdge())
    {
      mOutputStream << "  Building weighted curve (--weight-by-edge)...\n";
      result.mWeightedCurve = buildCurve(allPnL, allExitBars, allWeights);
    }

    // Build edge-bucketed curves.
    const unsigned int K = mRequest.getNumEdgeBuckets();
    if (K >= 2 && !allPatternPF.empty())
    {
      mOutputStream << "  Building " << K << " edge-bucketed curves...\n";

      // Buckets are formed by sorted-rank position of each trade in the
      // per-trade PF series (each pattern's PF replicated across its
      // trades). Rank-based bucketing produces buckets of equal trade
      // count even when the PF series has many ties (e.g., when several
      // patterns share the same PF). This gives buckets of roughly equal
      // statistical power; it does not produce buckets of equal pattern
      // counts, which is fine — we want trade-level power, not pattern
      // representativeness.
      const std::vector<unsigned int> assignments =
          assignBucketsByRank(allPatternPF, K);

      // Partition trades into per-bucket vectors.
      std::vector<std::vector<Decimal>>      bucketPnL(K);
      std::vector<std::vector<unsigned int>> bucketExitBars(K);
      std::vector<std::vector<double>>       bucketWeights(K);
      for (size_t i = 0; i < allPnL.size(); ++i)
      {
        const unsigned int b = assignments[i];
        bucketPnL[b].push_back(allPnL[i]);
        bucketExitBars[b].push_back(allExitBars[i]);
        bucketWeights[b].push_back(1.0);
      }

      for (unsigned int b = 0; b < K; ++b)
      {
        DecayCurve c = buildCurve(bucketPnL[b], bucketExitBars[b], bucketWeights[b]);
        result.mEdgeBucketCurves.emplace_back(bucketLabel(b, K), std::move(c));
      }
    }

    mOutputStream << "  Decay analysis complete.\n";
    return result;
  }


  // ------------------------------------------------------------------
  // CSV writers
  // ------------------------------------------------------------------

  namespace
  {
    void writeCurveHeader(std::ofstream& out)
    {
      out << "label,barNumber,fractionOpen,tradesOpen,"
             "conditionalExpectedPnLPercent,standardError,marginalPnLPercent\n";
    }

    void writeCurveRows(std::ofstream& out, const std::string& label, const DecayCurve& curve)
    {
      out << std::fixed << std::setprecision(6);
      for (const auto& p : curve)
      {
        out << label << ','
            << p.getBarNumber() << ','
            << p.getFractionOpen() << ','
            << p.getTradesOpen() << ','
            << num::to_double(p.getConditionalExpectedPnLPercent()) << ','
            << num::to_double(p.getStandardError()) << ','
            << num::to_double(p.getMarginalPnLPercent()) << '\n';
      }
    }
  }

  void writeDecayCurveCsv(const DecayCurve& curve, const std::string& csvPath)
  {
    std::ofstream out(csvPath);
    if (!out)
      throw std::runtime_error("writeDecayCurveCsv: cannot open " + csvPath);

    writeCurveHeader(out);
    writeCurveRows(out, "primary", curve);
  }

  void writeDecayAnalysisResultCsv(const DecayAnalysisResult& result,
                                   const std::string& csvPath)
  {
    std::ofstream out(csvPath);
    if (!out)
      throw std::runtime_error("writeDecayAnalysisResultCsv: cannot open " + csvPath);

    writeCurveHeader(out);
    writeCurveRows(out, "primary", result.getPrimaryCurve());

    if (!result.getWeightedCurve().empty())
      writeCurveRows(out, "weighted", result.getWeightedCurve());

    for (const auto& kv : result.getEdgeBucketCurves())
      writeCurveRows(out, "bucket_" + kv.first, kv.second);
  }

} // namespace palholdinganalysis
