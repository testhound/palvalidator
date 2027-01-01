// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, December 2026
//

/**
 * @file SequentialStoppingPolicy.h
 * @brief The sequential permutation test's stopping rule (Besag-Clifford, a target and a cap), the
 *        tally that applies it in permutation-index order, and the test's parameters.
 *
 * Kept free of the backtester so the validation settings and the policy factory can use the
 * parameters; DefaultPermuteMarketChangesPolicy (PermutationTestComputationPolicy.h) runs the test.
 */

#ifndef __SEQUENTIAL_STOPPING_POLICY_H
#define __SEQUENTIAL_STOPPING_POLICY_H 1

#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include "PermutationTestOutcome.h"

namespace mkc_timeseries
{
  // ============================================================================
  // Sequential (Besag-Clifford) stopping with a target and a cap
  // ============================================================================

  /**
   * @class SequentialStoppingPolicy
   * @brief The sequential sampling rule of the Unadjusted method's permutation test.
   *
   * Permutations are drawn in permutation-index order; each is accepted or not by the acceptance
   * policy. With L accepted permutations so far, of which G have a statistic greater than the
   * real one and E an equal one (ties count half, so the extreme count is G + E/2):
   *   - Besag-Clifford: once G + E/2 >= h, stop; p = h / L;
   *   - target: once L reaches the target, stop; p = (G + E/2 + 1) / (L + 1);
   *   - cap: after the maximum number of draws (accepted or not), p = (G + E/2 + 1) / (L + 1) if
   *     L >= minAcceptedAtCap, otherwise the pattern is untestable.
   * Under the null hypothesis P(p <= h/l) = h/l for every Besag-Clifford value h/l (l = h .. target),
   * and P(p = 1) = 1/(h + 1) (Besag and Clifford 1991). The maximum number of draws is the test's
   * permutation count (runPermutationTest's numPermutations), not a member of this policy.
   *
   * Used as DefaultPermuteMarketChangesPolicy's EarlyStoppingPolicy, it selects the sequential test
   * (the policy then needs OutcomeReturnPolicy). shouldStop() exists only for the interface the
   * fixed-count loop uses and always returns false.
   *
   * @param besagCliffordExtremes h, the number of extremes that stops sampling (>= 1).
   * @param targetAccepted        The number of accepted permutations that stops sampling (>= h).
   * @param minAcceptedAtCap      The fewest accepted permutations at the cap for a p-value.
   */
  class SequentialStoppingPolicy
  {
  public:
    /// Marks the policy that selects DefaultPermuteMarketChangesPolicy's sequential test.
    static constexpr bool kSequential = true;

    /**
     * @brief Constructs the rule.
     * @param besagCliffordExtremes h (default 10).
     * @param targetAccepted        The target number of accepted permutations (default 1,000).
     * @param minAcceptedAtCap      The fewest accepted permutations at the cap (default 40).
     * @throws std::invalid_argument if h is 0 or the target is below h.
     */
    explicit SequentialStoppingPolicy(std::uint32_t besagCliffordExtremes = 10,
                                      std::uint32_t targetAccepted = 1000,
                                      std::uint32_t minAcceptedAtCap = 40)
      : mBesagCliffordExtremes(besagCliffordExtremes),
        mTargetAccepted(targetAccepted),
        mMinAcceptedAtCap(minAcceptedAtCap)
    {
      if (besagCliffordExtremes == 0)
        throw std::invalid_argument("SequentialStoppingPolicy: the Besag-Clifford count must be at least 1");
      if (targetAccepted < besagCliffordExtremes)
        throw std::invalid_argument("SequentialStoppingPolicy: the target must be at least the Besag-Clifford count");
    }

    /**
     * @brief h, the number of extremes (ties counting half) that stops sampling.
     * @return h.
     */
    std::uint32_t getBesagCliffordExtremes() const noexcept { return mBesagCliffordExtremes; }

    /**
     * @brief The number of accepted permutations that stops sampling.
     * @return The target.
     */
    std::uint32_t getTargetAccepted() const noexcept { return mTargetAccepted; }

    /**
     * @brief The fewest accepted permutations at the cap for the pattern to be testable.
     * @return The minimum.
     */
    std::uint32_t getMinAcceptedAtCap() const noexcept { return mMinAcceptedAtCap; }

    /**
     * @brief Interface compatibility with the fixed-count loop; never stops.
     * @return false.
     */
    template <typename PValueComputationPolicy, typename Decimal>
    bool shouldStop(std::uint32_t /*validPerms*/, std::uint32_t /*extremeCount*/, const Decimal& /*targetAlpha*/) noexcept
    {
      return false;
    }

  private:
    std::uint32_t mBesagCliffordExtremes;
    std::uint32_t mTargetAccepted;
    std::uint32_t mMinAcceptedAtCap;
  };

  /**
   * @class SequentialPermutationTally
   * @brief Applies a SequentialStoppingPolicy to permutations recorded in index order.
   *
   * Record each drawn permutation, in permutation-index order, until isStopped(); then
   * makeOutcome() gives the p-value and counts. Recording after the stop throws, so a caller that
   * draws permutations in parallel batches must replay each batch in index order and discard the
   * draws past the stop: the result then depends only on the permutations' indices.
   *
   * @param policy   The stopping rule.
   * @param maxDraws The cap on draws (accepted or not); must be > 0.
   */
  class SequentialPermutationTally
  {
  public:
    /**
     * @brief Starts an empty tally.
     * @param policy   The stopping rule.
     * @param maxDraws The cap on draws.
     * @throws std::invalid_argument if maxDraws is 0.
     */
    SequentialPermutationTally(const SequentialStoppingPolicy& policy, std::uint32_t maxDraws)
      : mPolicy(policy),
        mMaxDraws(maxDraws),
        mDraws(0),
        mAccepted(0),
        mGreater(0),
        mTies(0),
        mStopReason(PermutationStopReason::kNone)
    {
      if (maxDraws == 0)
        throw std::invalid_argument("SequentialPermutationTally: the cap must be > 0");
    }

    /**
     * @brief Records the next permutation in index order.
     * @param accepted Whether the acceptance policy accepted it (false for a failed backtest).
     * @param greater  Whether its statistic is greater than the real one (read only if accepted).
     * @param tie      Whether its statistic equals the real one (read only if accepted).
     * @return true when sampling stops with this permutation.
     * @throws std::logic_error if sampling has already stopped.
     */
    bool record(bool accepted, bool greater, bool tie)
    {
      if (isStopped())
        throw std::logic_error("SequentialPermutationTally: permutation recorded after the stop");
      ++mDraws;
      if (accepted)
        {
          ++mAccepted;
          if (greater)
            ++mGreater;
          else if (tie)
            ++mTies;
          // G + E/2 >= h, in integers: 2G + E >= 2h.
          if (2ull * mGreater + mTies >= 2ull * mPolicy.getBesagCliffordExtremes())
            mStopReason = PermutationStopReason::kBesagClifford;
          else if (mAccepted >= mPolicy.getTargetAccepted())
            mStopReason = PermutationStopReason::kTarget;
        }
      if (!isStopped() && mDraws >= mMaxDraws)
        mStopReason = PermutationStopReason::kCap;
      return isStopped();
    }

    /**
     * @brief Whether sampling has stopped.
     * @return true after a Besag-Clifford, target or cap stop.
     */
    bool isStopped() const noexcept { return mStopReason != PermutationStopReason::kNone; }

    /**
     * @brief Permutations recorded so far.
     * @return The number of draws.
     */
    std::uint32_t getDraws() const noexcept { return mDraws; }

    /**
     * @brief Accepted permutations recorded so far.
     * @return The number accepted.
     */
    std::uint32_t getAccepted() const noexcept { return mAccepted; }

    /**
     * @brief The p-value and counts; call once sampling has stopped.
     * @tparam Decimal The numeric type.
     * @param realTrades    The real pattern's trade count.
     * @param realStatistic The real pattern's statistic.
     * @return A tested outcome, or an untestable one (p = 1) at the cap with too few accepted.
     * @throws std::logic_error if sampling has not stopped.
     */
    template <class Decimal>
    PermutationTestOutcome<Decimal> makeOutcome(std::uint32_t realTrades, const Decimal& realStatistic) const
    {
      if (!isStopped())
        throw std::logic_error("SequentialPermutationTally: the outcome is asked for before the stop");
      const double extremes = static_cast<double>(mGreater) + 0.5 * static_cast<double>(mTies);
      double p = 1.0;
      PermutationTestStatus status = PermutationTestStatus::kTested;
      if (mStopReason == PermutationStopReason::kBesagClifford)
        p = static_cast<double>(mPolicy.getBesagCliffordExtremes()) / static_cast<double>(mAccepted);
      else if (mStopReason == PermutationStopReason::kCap && mAccepted < mPolicy.getMinAcceptedAtCap())
        status = PermutationTestStatus::kUntestable;
      else
        p = (extremes + 1.0) / (static_cast<double>(mAccepted) + 1.0);
      return PermutationTestOutcome<Decimal>(Decimal(p), status, mStopReason, mDraws, mAccepted, mGreater, mTies,
                                             realTrades, realStatistic);
    }

  private:
    SequentialStoppingPolicy mPolicy;
    std::uint32_t mMaxDraws;
    std::uint32_t mDraws;
    std::uint32_t mAccepted;
    std::uint32_t mGreater;
    std::uint32_t mTies;
    PermutationStopReason mStopReason;
  };

  /**
   * @class SequentialTestParameters
   * @brief The settings of the sequential permutation test: the matching tolerance and the
   *        stopping rule (the cap is the test's permutation count).
   *
   * Passed from the validation through MonteCarloPermuteMarketChanges to
   * DefaultPermuteMarketChangesPolicy; ignored by computation policies that do not take it.
   *
   * @param matchTolerance        TradeCountMatchedAcceptance's tolerance (default 0.25).
   * @param besagCliffordExtremes h (default 10).
   * @param targetAccepted        The target number of accepted permutations (default 1,000).
   * @param minAcceptedAtCap      The fewest accepted permutations at the cap (default 40).
   */
  class SequentialTestParameters
  {
  public:
    /**
     * @brief Constructs the parameters.
     * @param matchTolerance        The trade-count matching tolerance (> 0).
     * @param besagCliffordExtremes h.
     * @param targetAccepted        The target number of accepted permutations.
     * @param minAcceptedAtCap      The fewest accepted permutations at the cap.
     * @throws std::invalid_argument for a non-positive tolerance or an invalid stopping rule.
     */
    explicit SequentialTestParameters(double matchTolerance = 0.25,
                                      std::uint32_t besagCliffordExtremes = 10,
                                      std::uint32_t targetAccepted = 1000,
                                      std::uint32_t minAcceptedAtCap = 40)
      : mMatchTolerance(matchTolerance),
        mStopping(besagCliffordExtremes, targetAccepted, minAcceptedAtCap)
    {
      if (!(matchTolerance > 0.0))
        throw std::invalid_argument("SequentialTestParameters: the matching tolerance must be positive");
    }

    /**
     * @brief The trade-count matching tolerance.
     * @return The tolerance (0.25 = +-25%).
     */
    double getMatchTolerance() const noexcept { return mMatchTolerance; }

    /**
     * @brief The stopping rule.
     * @return The policy.
     */
    const SequentialStoppingPolicy& getStoppingPolicy() const noexcept { return mStopping; }

  private:
    double mMatchTolerance;
    SequentialStoppingPolicy mStopping;
  };

  namespace detail
  {
    template <class T, class = void>
    class IsSequentialStopping : public std::false_type
    {};

    template <class T>
    class IsSequentialStopping<T, std::void_t<decltype(T::kSequential)>> : public std::bool_constant<T::kSequential>
    {};
  }
}

#endif
