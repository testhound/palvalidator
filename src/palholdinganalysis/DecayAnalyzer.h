// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file DecayAnalyzer.h
 *
 * @brief Consumes a TrajectoryPool and produces a DecayAnalysisResult
 *        containing the conditional expected P&L curve, the recommended
 *        holding period, and supporting diagnostics.
 *
 * For a description of the analysis itself see Section 5 of the
 * holding period optimization Phase 2 design document.
 */

#ifndef __DECAY_ANALYZER_H
#define __DECAY_ANALYZER_H 1

#include <memory>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "DecayCurve.h"
#include "TradeTrajectoryRecord.h"
#include "number.h"

namespace palholdinganalysis
{
  /**
   * @class DecayAnalysisRequest
   * @brief Inputs to a single decay analysis run (one direction).
   *
   * Constructor validates:
   *   - maxHoldingPeriod >= 2 (we need at least two bars to compute a marginal)
   *   - numEdgeBuckets is 0 (disabled) or >= 2
   *
   * The pool is held by const reference; the caller owns its lifetime
   * and must keep it alive for the duration of analyze().
   */
  class DecayAnalysisRequest
  {
  public:
    /**
     * @param pool                    Trajectory pool to analyze.
     * @param maxHoldingPeriod        Maximum HP to consider in the search.
     * @param weightByEdge            Apply per-pattern win-rate weighting.
     * @param numEdgeBuckets          Number of edge-bucket curves (0 = disabled).
     * @param plateauThresholdFraction
     *     Plateau-end rule threshold as a fraction of the bar-2 conditional
     *     E[PnL]. A bar's conditional E[PnL] falling below this fraction of
     *     bar 2's value (e.g., 0.75 = "25% drop") signals the end of the
     *     plateau when sustained. See findRecommendation for full semantics.
     * @param plateauSustainmentBars
     *     How many consecutive bars must remain below the threshold to
     *     confirm a structural break (default 3, filters single-bar dips).
     */
    DecayAnalysisRequest(const TrajectoryPool& pool,
                         unsigned int maxHoldingPeriod,
                         bool weightByEdge                 = false,
                         unsigned int numEdgeBuckets       = 3,
                         double plateauThresholdFraction   = 0.75,
                         unsigned int plateauSustainmentBars = 3)
      : mPool(pool),
        mMaxHoldingPeriod(maxHoldingPeriod),
        mWeightByEdge(weightByEdge),
        mNumEdgeBuckets(numEdgeBuckets),
        mPlateauThresholdFraction(plateauThresholdFraction),
        mPlateauSustainmentBars(plateauSustainmentBars)
    {
      if (mMaxHoldingPeriod < 2)
        throw std::invalid_argument(
            "DecayAnalysisRequest: maxHoldingPeriod must be >= 2 "
            "(at least two bars needed to compute marginal P&L)");
      if (mNumEdgeBuckets == 1)
        throw std::invalid_argument(
            "DecayAnalysisRequest: numEdgeBuckets must be 0 (disabled) or >= 2");
      if (mPlateauThresholdFraction <= 0.0 || mPlateauThresholdFraction >= 1.0)
        throw std::invalid_argument(
            "DecayAnalysisRequest: plateauThresholdFraction must be in (0, 1)");
      if (mPlateauSustainmentBars == 0)
        throw std::invalid_argument(
            "DecayAnalysisRequest: plateauSustainmentBars must be >= 1");
    }

    DecayAnalysisRequest(const DecayAnalysisRequest&)            = default;
    DecayAnalysisRequest& operator=(const DecayAnalysisRequest&) = delete;  // const member
    // Move constructors need to handle the const reference; default works.
    DecayAnalysisRequest(DecayAnalysisRequest&&)                 = default;
    DecayAnalysisRequest& operator=(DecayAnalysisRequest&&)      = delete;

    const TrajectoryPool& getPool()                       const { return mPool; }
    unsigned int          getMaxHoldingPeriod()           const { return mMaxHoldingPeriod; }
    bool                  getWeightByEdge()               const { return mWeightByEdge; }
    unsigned int          getNumEdgeBuckets()             const { return mNumEdgeBuckets; }
    double                getPlateauThresholdFraction()   const { return mPlateauThresholdFraction; }
    unsigned int          getPlateauSustainmentBars()     const { return mPlateauSustainmentBars; }

  private:
    const TrajectoryPool& mPool;
    unsigned int          mMaxHoldingPeriod;
    bool                  mWeightByEdge;
    unsigned int          mNumEdgeBuckets;  // 0 to disable
    double                mPlateauThresholdFraction;
    unsigned int          mPlateauSustainmentBars;
  };

  /**
   * @class DecayAnalysisResult
   * @brief Output of a decay analysis: primary curve, recommended HP,
   *        boundary flag, and diagnostic curves.
   *
   * The DecayAnalyzer is granted friend access to populate fields
   * during analysis. External readers see immutable getters.
   */
  class DecayAnalysisResult
  {
  public:
    DecayAnalysisResult() = default;

    DecayAnalysisResult(const DecayAnalysisResult&)            = default;
    DecayAnalysisResult& operator=(const DecayAnalysisResult&) = default;
    DecayAnalysisResult(DecayAnalysisResult&&)                 = default;
    DecayAnalysisResult& operator=(DecayAnalysisResult&&)      = default;

    /**
     * The primary unweighted decay curve, used to derive the recommendation.
     */
    const DecayCurve& getPrimaryCurve() const { return mPrimaryCurve; }

    /**
     * The recommended holding period in bars, derived by the plateau-end rule.
     *
     * The rule searches for a structural break: the smallest bar N at which
     * the conditional E[PnL] drops and stays below
     * `plateauThresholdFraction * cond_E[bar 2]` for `plateauSustainmentBars`
     * consecutive bars. The recommendation is N (the last "good" bar before
     * the break).
     *
     * If no qualifying break exists in the search range, the recommendation
     * hits the maxHoldingPeriod boundary and isAtBoundary() returns true.
     * That outcome is meaningful for rising-curve cases: it indicates either
     * that edge accumulates over the full search range (extend `--max-hp`)
     * or that the plateau extends through the end of the analysis window.
     */
    unsigned int getRecommendedHoldingPeriod() const { return mRecommendedHoldingPeriod; }

    /**
     * True if the recommendation hit the maxHoldingPeriod boundary
     * (i.e., the analysis suggests extending --max-hp would be informative).
     */
    bool isAtBoundary() const { return mAtBoundary; }

    /**
     * Diagnostic: the holding period that the legacy "first non-positive
     * marginal" rule would have recommended. Useful for comparison: if
     * this value differs substantially from getRecommendedHoldingPeriod(),
     * the primary recommendation is robust against the choice of rule.
     *
     * Returns 0 if no bar in the search range had a non-positive marginal.
     */
    unsigned int getFirstNonPositiveMarginalBar() const { return mFirstNonPositiveMarginalBar; }

    /**
     * Diagnostic: the conditional E[PnL] at bar 2, used as the plateau
     * reference value.
     */
    const Decimal& getPlateauReferenceValue() const { return mPlateauReferenceValue; }

    /**
     * Diagnostic: the threshold value computed from the reference and
     * the configured threshold fraction. A bar's conditional E[PnL] must
     * fall below this value (and stay below for the sustainment count)
     * to trigger the structural-break detection.
     */
    const Decimal& getPlateauThresholdValue() const { return mPlateauThresholdValue; }

    /**
     * Edge-bucketed curves, keyed by bucket label (e.g., "low", "mid", "high").
     * Returned by const reference. Empty when edge bucketing was disabled.
     */
    const std::vector<std::pair<std::string, DecayCurve>>& getEdgeBucketCurves() const
    {
      return mEdgeBucketCurves;
    }

    /**
     * Optional weighted curve produced when the request enables --weight-by-edge.
     * empty() when not requested.
     */
    const DecayCurve& getWeightedCurve() const { return mWeightedCurve; }

    /**
     * Number of trades from the originating pool that contributed to the
     * analysis. All records with non-empty trajectories contribute,
     * including those with single-bar trajectories (exitBar=1) which now
     * contribute to the bar 1 conditional mean.
     */
    unsigned long getEligibleTradeCount() const { return mEligibleTradeCount; }

    /**
     * Number of trades excluded due to malformed records (empty trajectory).
     * Expected to be zero in production runs since TradeTrajectoryRecord's
     * constructor enforces trajectory.size() == exitBar >= 1. Retained for
     * diagnostic purposes.
     */
    unsigned long getExcludedTradeCount() const { return mExcludedTradeCount; }

    /**
     * Fraction of the eligible pool that had resolved (exited) by the end
     * of bar N. Computed as 1.0 - fractionOpen(bar=N+1) for N in
     * [1, maxHp-1]. For N >= maxHp, returns 1.0 since by definition every
     * trade has resolved by maxHp (the analyzer ran with that as the cap).
     *
     * A high resolution rate at low N is consistent with anomaly-style
     * fast-resolution patterns. For example, "70% resolved by bar 2"
     * indicates that the majority of trades hit their PT or SL within
     * the first two bars, which the report writer can surface as a
     * structural diagnostic.
     *
     * Returns 0.0 if barNumber is 0 or the curve is empty.
     */
    double getResolutionFractionAt(unsigned int barNumber) const
    {
      if (mPrimaryCurve.empty() || barNumber == 0) return 0.0;
      const size_t curveSize = mPrimaryCurve.size();
      // For barNumber >= maxHp, every trade has resolved by definition
      // (the analyzer ran with maxHp as the cap).
      if (barNumber >= curveSize) return 1.0;
      // Normal case: 1.0 - fractionOpen at the next bar.
      return 1.0 - mPrimaryCurve.atBar(barNumber + 1).getFractionOpen();
    }

  private:
    friend class DecayAnalyzer;

    DecayCurve   mPrimaryCurve;
    unsigned int mRecommendedHoldingPeriod = 0;
    bool         mAtBoundary               = false;

    // Diagnostics from the recommendation algorithm
    unsigned int mFirstNonPositiveMarginalBar = 0;  // 0 if none found
    Decimal      mPlateauReferenceValue;             // cond_E at bar 2
    Decimal      mPlateauThresholdValue;             // reference * fraction

    std::vector<std::pair<std::string, DecayCurve>> mEdgeBucketCurves;
    DecayCurve   mWeightedCurve;

    unsigned long mEligibleTradeCount = 0;
    unsigned long mExcludedTradeCount = 0;
  };

  /**
   * @class DecayAnalyzer
   * @brief Runs the decay analysis and returns the populated result.
   *
   * Constructed with a request and an output stream for progress and
   * warnings. The analyze() method runs the analysis end-to-end. The
   * analyzer holds no state between calls; constructing one and
   * immediately calling analyze() is the expected usage.
   */
  class DecayAnalyzer
  {
  public:
    DecayAnalyzer(const DecayAnalysisRequest& request,
                  std::ostream& outputStream)
      : mRequest(request),
        mOutputStream(outputStream)
    {}

    DecayAnalyzer(const DecayAnalyzer&)            = delete;
    DecayAnalyzer& operator=(const DecayAnalyzer&) = delete;

    DecayAnalysisResult analyze();

  private:
    /**
     * Compute a single decay curve from a list of (terminalPnLPercent,
     * exitBar) trade summaries, optionally weighted.
     *
     * @param tradesPnL       Per-trade terminal P&L percent.
     * @param tradesExitBar   Per-trade exit bar (1-indexed).
     * @param tradesWeight    Per-trade weight (size == tradesPnL.size).
     *                        Pass all-1.0 weights for unweighted analysis.
     */
    DecayCurve buildCurve(const std::vector<Decimal>& tradesPnL,
                          const std::vector<unsigned int>& tradesExitBar,
                          const std::vector<double>& tradesWeight) const;

    /**
     * Compute the recommendation from a populated decay curve and write
     * the result into `result` (mRecommendedHoldingPeriod, mAtBoundary,
     * mFirstNonPositiveMarginalBar, mPlateauReferenceValue,
     * mPlateauThresholdValue).
     */
    void findRecommendation(const DecayCurve& curve,
                            DecayAnalysisResult& result) const;

    const DecayAnalysisRequest& mRequest;
    std::ostream&               mOutputStream;
  };

  /**
   * @brief Write a DecayCurve to CSV.
   *
   * One row per bar. Columns:
   *   barNumber, fractionOpen, tradesOpen, conditionalExpectedPnLPercent,
   *   standardError, marginalPnLPercent
   *
   * @throws std::runtime_error if csvPath cannot be opened for writing.
   */
  void writeDecayCurveCsv(const DecayCurve& curve,
                          const std::string& csvPath);

  /**
   * @brief Write a multi-curve report (primary plus bucketed curves)
   *        for a DecayAnalysisResult.
   *
   * One row per (curveLabel, bar) tuple. The primary curve uses label
   * "primary"; bucketed curves use their bucket labels; weighted curve
   * (if present) uses label "weighted".
   *
   * @throws std::runtime_error if csvPath cannot be opened for writing.
   */
  void writeDecayAnalysisResultCsv(const DecayAnalysisResult& result,
                                   const std::string& csvPath);

} // namespace palholdinganalysis

#endif // __DECAY_ANALYZER_H
