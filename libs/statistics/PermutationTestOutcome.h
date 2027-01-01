// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, December 2026
//

/**
 * @file PermutationTestOutcome.h
 * @brief The full result of one pattern's sequential permutation test, and the result policy that
 *        returns it.
 */

#ifndef __PERMUTATION_TEST_OUTCOME_H
#define __PERMUTATION_TEST_OUTCOME_H 1

#include <cstdint>
#include <string>
#include "DecimalConstants.h"

namespace mkc_timeseries
{
  /// Whether a pattern was tested, and if not, why.
  enum class PermutationTestStatus
  {
    kTested,         ///< A p-value was computed.
    kBelowMinimum,   ///< The real pattern has too few trades (or bars); no permutations were run.
    kUntestable      ///< The cap was reached with too few accepted permutations.
  };

  /// What ended a pattern's permutation sampling.
  enum class PermutationStopReason
  {
    kNone,             ///< No permutations were run (below the minimum).
    kBesagClifford,    ///< The Besag-Clifford count of extremes was reached.
    kTarget,           ///< The target number of accepted permutations was reached.
    kCap               ///< The maximum number of draws was reached.
  };

  /**
   * @brief The status as written in the per-pattern p-value file.
   * @param status A status.
   * @return "tested", "below_minimum" or "untestable".
   */
  inline const char* permutationTestStatusText(PermutationTestStatus status)
  {
    switch (status)
      {
      case PermutationTestStatus::kTested:
        return "tested";
      case PermutationTestStatus::kBelowMinimum:
        return "below_minimum";
      case PermutationTestStatus::kUntestable:
        return "untestable";
      }
    return "unknown";
  }

  /**
   * @brief The stop reason as written in the per-pattern p-value file.
   * @param reason A stop reason.
   * @return "none", "bc", "target" or "cap".
   */
  inline const char* permutationStopReasonText(PermutationStopReason reason)
  {
    switch (reason)
      {
      case PermutationStopReason::kNone:
        return "none";
      case PermutationStopReason::kBesagClifford:
        return "bc";
      case PermutationStopReason::kTarget:
        return "target";
      case PermutationStopReason::kCap:
        return "cap";
      }
    return "unknown";
  }

  /**
   * @class PermutationTestOutcome
   * @brief One pattern's permutation-test result: p-value, status and the counts behind it.
   *
   * Built by DefaultPermuteMarketChangesPolicy's sequential test. Only an outcome with status
   * kTested carries a meaningful p-value; for kBelowMinimum and kUntestable the p-value is 1, a
   * placeholder: such patterns are excluded from every downstream use (selection, multiple-testing
   * counts, p-value distributions).
   *
   * @tparam Decimal The numeric type of the p-value and the statistic.
   * @param pValue         The p-value (1 when not tested).
   * @param status         Whether the pattern was tested.
   * @param stopReason     What ended the sampling.
   * @param draws          Permutations drawn (backtested), accepted or not.
   * @param accepted       Permutations accepted by the acceptance policy.
   * @param greater        Accepted permutations with a statistic greater than the real one.
   * @param ties           Accepted permutations with a statistic equal to the real one.
   * @param realTrades     The real pattern's trade count.
   * @param realStatistic  The real pattern's statistic.
   */
  template <class Decimal>
  class PermutationTestOutcome
  {
  public:
    /**
     * @brief Constructs an outcome.
     * @param pValue        The p-value (1 when not tested).
     * @param status        Whether the pattern was tested.
     * @param stopReason    What ended the sampling.
     * @param draws         Permutations drawn.
     * @param accepted      Permutations accepted.
     * @param greater       Accepted permutations with a greater statistic.
     * @param ties          Accepted permutations with an equal statistic.
     * @param realTrades    The real pattern's trade count.
     * @param realStatistic The real pattern's statistic.
     */
    PermutationTestOutcome(const Decimal& pValue,
                           PermutationTestStatus status,
                           PermutationStopReason stopReason,
                           std::uint32_t draws,
                           std::uint32_t accepted,
                           std::uint32_t greater,
                           std::uint32_t ties,
                           std::uint32_t realTrades,
                           const Decimal& realStatistic)
      : mPValue(pValue),
        mStatus(status),
        mStopReason(stopReason),
        mDraws(draws),
        mAccepted(accepted),
        mGreater(greater),
        mTies(ties),
        mRealTrades(realTrades),
        mRealStatistic(realStatistic)
    {}

    /**
     * @brief The p-value; a placeholder of 1 unless isTested().
     * @return The p-value.
     */
    const Decimal& getPValue() const noexcept { return mPValue; }

    /**
     * @brief Whether the pattern was tested.
     * @return The status.
     */
    PermutationTestStatus getStatus() const noexcept { return mStatus; }

    /**
     * @brief Whether a p-value was computed (status kTested).
     * @return true for a tested pattern.
     */
    bool isTested() const noexcept { return mStatus == PermutationTestStatus::kTested; }

    /**
     * @brief What ended the sampling.
     * @return The stop reason.
     */
    PermutationStopReason getStopReason() const noexcept { return mStopReason; }

    /**
     * @brief Permutations drawn (backtested), accepted or not.
     * @return The number of draws.
     */
    std::uint32_t getDraws() const noexcept { return mDraws; }

    /**
     * @brief Permutations accepted by the acceptance policy.
     * @return The number accepted.
     */
    std::uint32_t getAccepted() const noexcept { return mAccepted; }

    /**
     * @brief Accepted permutations with a statistic greater than the real one.
     * @return The count.
     */
    std::uint32_t getGreater() const noexcept { return mGreater; }

    /**
     * @brief Accepted permutations with a statistic equal to the real one.
     * @return The count.
     */
    std::uint32_t getTies() const noexcept { return mTies; }

    /**
     * @brief The real pattern's trade count.
     * @return The count.
     */
    std::uint32_t getRealTrades() const noexcept { return mRealTrades; }

    /**
     * @brief The real pattern's statistic.
     * @return The statistic.
     */
    const Decimal& getRealStatistic() const noexcept { return mRealStatistic; }

  private:
    Decimal mPValue;
    PermutationTestStatus mStatus;
    PermutationStopReason mStopReason;
    std::uint32_t mDraws;
    std::uint32_t mAccepted;
    std::uint32_t mGreater;
    std::uint32_t mTies;
    std::uint32_t mRealTrades;
    Decimal mRealStatistic;
  };

  /**
   * @class OutcomeReturnPolicy
   * @brief Result policy returning the full PermutationTestOutcome of a sequential permutation test.
   *
   * Used with DefaultPermuteMarketChangesPolicy and SequentialStoppingPolicy. The two- and
   * three-argument createReturnValue overloads exist for the policy interface the computation
   * policy checks at compile time; they build a tested outcome holding only the p-value and the
   * baseline statistic.
   *
   * @tparam Decimal The numeric type.
   */
  template <class Decimal>
  class OutcomeReturnPolicy
  {
  public:
    using DecimalType = Decimal;
    using ReturnType = PermutationTestOutcome<Decimal>;

    /**
     * @brief An outcome holding only a p-value (interface compatibility).
     * @param pValue        The p-value.
     * @param testStatistic Unused.
     * @return A tested outcome with zero counts.
     */
    static ReturnType createReturnValue(Decimal pValue, Decimal /*testStatistic*/)
    {
      return ReturnType(pValue, PermutationTestStatus::kTested, PermutationStopReason::kNone, 0, 0, 0, 0, 0,
                        DecimalConstants<Decimal>::DecimalZero);
    }

    /**
     * @brief An outcome holding only a p-value and the baseline statistic (interface compatibility).
     * @param pValue        The p-value.
     * @param testStatistic Unused.
     * @param baselineStat  The real pattern's statistic.
     * @return A tested outcome with zero counts.
     */
    static ReturnType createReturnValue(Decimal pValue, Decimal /*testStatistic*/, Decimal baselineStat)
    {
      return ReturnType(pValue, PermutationTestStatus::kTested, PermutationStopReason::kNone, 0, 0, 0, 0, 0,
                        baselineStat);
    }
  };
}

#endif
