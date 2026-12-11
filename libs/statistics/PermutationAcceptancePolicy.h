// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, December 2026
//

/**
 * @file PermutationAcceptancePolicy.h
 * @brief Permutation-acceptance policies: which permuted backtests count in a permutation test.
 *
 * A permutation test compares the real pattern's statistic with the statistics of the same pattern
 * backtested on permuted series. An acceptance policy decides, from a permuted backtest's trade and
 * bar counts, whether that permutation is part of the null distribution. Permutations that are not
 * accepted are drawn and discarded: they count neither in the number of permutations nor in the
 * number at least as good as the real one.
 *
 * Every policy is constructed from the real pattern's trade count and the matching tolerance (a
 * policy that needs neither ignores them), so DefaultPermuteMarketChangesPolicy can build any of
 * them the same way, and answers:
 *   - accepts(trades, bars): whether a backtest with these counts counts;
 *   - kNeedsBars: whether accepts() reads the bar count (when false, the caller may pass 0).
 *
 * The real pattern itself is tested only if the policy accepts its own counts (and it has the
 * statistic's minimum number of trades); see DefaultPermuteMarketChangesPolicy.
 */

#ifndef __PERMUTATION_ACCEPTANCE_POLICY_H
#define __PERMUTATION_ACCEPTANCE_POLICY_H 1

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace mkc_timeseries
{
  /**
   * @class AcceptAllPermutations
   * @brief Every permutation counts, whatever its trade count (the old counting).
   *
   * Kept for the callers that do not condition on trade counts and for comparison in tests.
   *
   * Constructor arguments are accepted for a uniform interface and ignored.
   * @param realTrades Ignored.
   * @param tolerance  Ignored.
   */
  class AcceptAllPermutations
  {
  public:
    /// This policy does not read the bar count.
    static constexpr bool kNeedsBars = false;

    /**
     * @brief Constructs the policy; both arguments are ignored.
     * @param realTrades Ignored.
     * @param tolerance  Ignored.
     */
    AcceptAllPermutations(std::uint32_t /*realTrades*/ = 0, double /*tolerance*/ = 0.0)
    {}

    /**
     * @brief Accepts every permutation.
     * @param trades Ignored.
     * @param bars   Ignored.
     * @return Always true.
     */
    bool accepts(std::uint32_t /*trades*/, std::size_t /*bars*/) const noexcept
    {
      return true;
    }
  };

  /**
   * @class TradeCountMatchedAcceptance
   * @brief A permutation counts only when its trade count is close to the real pattern's.
   *
   * Accepts a permuted backtest whose trade count n satisfies
   *   realTrades / (1 + tolerance) <= n <= realTrades * (1 + tolerance),
   * both bounds inclusive and evaluated in double precision (so with 9 real trades and a tolerance
   * of 0.10 only 9 is accepted; with 0.25, 8 to 11). The trade count is the backtester's
   * getNumTrades(): closed trades plus positions still open at the end.
   *
   * Conditioning on the trade count removes the confound between a pattern's statistic and how
   * often it trades on a permuted series: a statistic that grows with exposure (total log return)
   * is otherwise compared with permutations that trade far less or far more than the real pattern.
   *
   * @param realTrades The real pattern's trade count on the unpermuted series.
   * @param tolerance  The relative tolerance (e.g. 0.25 for +-25%); must be positive and finite.
   */
  class TradeCountMatchedAcceptance
  {
  public:
    /// This policy does not read the bar count.
    static constexpr bool kNeedsBars = false;

    /**
     * @brief Constructs the acceptance window around the real trade count.
     * @param realTrades The real pattern's trade count.
     * @param tolerance  The relative tolerance; must be > 0.
     * @throws std::invalid_argument if tolerance is not positive.
     */
    TradeCountMatchedAcceptance(std::uint32_t realTrades, double tolerance)
      : mLower(static_cast<double>(realTrades) / (1.0 + tolerance)),
        mUpper(static_cast<double>(realTrades) * (1.0 + tolerance))
    {
      if (!(tolerance > 0.0) || tolerance > 1.0e6)
        throw std::invalid_argument("TradeCountMatchedAcceptance: the tolerance must be positive");
    }

    /**
     * @brief Whether a permutation with this trade count counts.
     * @param trades The permuted backtest's trade count.
     * @param bars   Ignored.
     * @return true when trades is within [realTrades / (1 + tolerance), realTrades * (1 + tolerance)].
     */
    bool accepts(std::uint32_t trades, std::size_t /*bars*/) const noexcept
    {
      const double n = static_cast<double>(trades);
      return n >= mLower && n <= mUpper;
    }

    /**
     * @brief The lower bound of the accepted trade counts (inclusive).
     * @return realTrades / (1 + tolerance).
     */
    double getLowerBound() const noexcept
    {
      return mLower;
    }

    /**
     * @brief The upper bound of the accepted trade counts (inclusive).
     * @return realTrades * (1 + tolerance).
     */
    double getUpperBound() const noexcept
    {
      return mUpper;
    }

  private:
    double mLower;
    double mUpper;
  };

  namespace detail
  {
    template <class T, class = void>
    class HasMinBarSeriesSize : public std::false_type
    {};

    template <class T>
    class HasMinBarSeriesSize<T, std::void_t<decltype(T::getMinBarSeriesSize())>> : public std::true_type
    {};
  }

  /**
   * @class MinimumTradesAcceptance
   * @brief A permutation counts only when the statistic is defined on it ("valid-only" counting).
   *
   * Accepts a permuted backtest with at least StatisticPolicy::getMinStrategyTrades() trades and, if
   * the statistic policy defines getMinBarSeriesSize(), at least that many high-resolution bars.
   * Below those minimums a statistic policy returns its neutral substitute value; excluding such
   * permutations, instead of counting the substitute, is the valid-only design (A).
   *
   * @tparam StatisticPolicy The permutation-test statistic policy (e.g. RegularizedLogProfitFactorPolicy).
   * @param realTrades Ignored.
   * @param tolerance  Ignored.
   */
  template <class StatisticPolicy>
  class MinimumTradesAcceptance
  {
  public:
    /// This policy reads the bar count when the statistic has a bar minimum.
    static constexpr bool kNeedsBars = detail::HasMinBarSeriesSize<StatisticPolicy>::value;

    /**
     * @brief Constructs the policy; both arguments are ignored.
     * @param realTrades Ignored.
     * @param tolerance  Ignored.
     */
    MinimumTradesAcceptance(std::uint32_t /*realTrades*/ = 0, double /*tolerance*/ = 0.0)
    {}

    /**
     * @brief Whether the statistic is defined on a backtest with these counts.
     * @param trades The backtest's trade count.
     * @param bars   The backtest's number of high-resolution bar returns.
     * @return true when trades and (if the statistic has a bar minimum) bars meet the minimums.
     */
    bool accepts(std::uint32_t trades, std::size_t bars) const noexcept
    {
      if (trades < StatisticPolicy::getMinStrategyTrades())
        return false;
      if constexpr (kNeedsBars)
        return bars >= static_cast<std::size_t>(StatisticPolicy::getMinBarSeriesSize());
      else
        return true;
    }
  };
}

#endif
