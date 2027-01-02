#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

#include "JointPermutationMatrix.h"
#include "PermutationAcceptancePolicy.h"

namespace mkc_timeseries
{
  /**
   * @brief Acceptance policy: every permutation counts; one in which the pattern has fewer than
   *        the minimum trades is scored as the lowest possible value (today's Masters method).
   *
   * Used as the study's baseline V0 (romano-wolf-design-study.md).
   */
  class LowestBelowMinimumAcceptance
  {
  public:
    /// Uncounted permutations still enter the maximum, at the lowest value.
    static constexpr bool kScoresUncountedAsLowest = true;
    /// No minimum number of counted permutations for a pattern to be tested.
    static constexpr std::size_t kMinCountedColumns = 0;
    /// An undefined value leaves the cell out.
    static constexpr bool kCountsEveryCell = false;

    /**
     * @brief Whether a permutation counts for a pattern.
     * @param trades The pattern's trades in the permutation.
     * @param realTrades Its trades on the real series (unused).
     * @return true if trades reach the minimum of 9.
     */
    static bool isCounted(std::uint32_t trades, std::uint32_t /*realTrades*/) { return trades >= 9; }
  };

  /**
   * @brief Acceptance policy: a permutation counts for a pattern only if its trade count is at
   *        least 9 and within ±25% of the real count (TradeCountMatchedAcceptance, as PR #367);
   *        otherwise the pattern is left out of that permutation's maximum.
   *
   * A pattern needs at least kMinCountedColumns counted permutations to be tested, as the
   * sequential test needs 40 accepted permutations at its cap.
   */
  class MatchedTradeCountAcceptance
  {
  public:
    /// Uncounted permutations are left out.
    static constexpr bool kScoresUncountedAsLowest = false;
    /// The fewest counted permutations for a pattern to be tested.
    static constexpr std::size_t kMinCountedColumns = 40;
    /// An undefined value leaves the cell out.
    static constexpr bool kCountsEveryCell = false;

    /**
     * @brief Whether a permutation counts for a pattern.
     * @param trades The pattern's trades in the permutation.
     * @param realTrades Its trades on the real series.
     * @return true if trades >= 9 and within the ±25% matching window of realTrades.
     */
    static bool isCounted(std::uint32_t trades, std::uint32_t realTrades)
    {
      return trades >= 9 && TradeCountMatchedAcceptance(realTrades, 0.25).accepts(trades, 0);
    }
  };

  /**
   * @brief Acceptance policy: every cell counts, whatever its trade count; an undefined value
   *        (a t statistic with fewer than 2 trades) counts as 0. Every tested pattern then has a
   *        value in every permutation, so each permutation's maximum is over the same patterns as
   *        the real one's (the study's unmatched controls and V5).
   */
  class AllCellsAcceptance
  {
  public:
    /// Nothing is uncounted.
    static constexpr bool kScoresUncountedAsLowest = false;
    /// No minimum number of counted permutations (the scale may set one).
    static constexpr std::size_t kMinCountedColumns = 0;
    /// An undefined value counts as 0.
    static constexpr bool kCountsEveryCell = true;

    /**
     * @brief Whether a permutation counts for a pattern.
     * @return true, always.
     */
    static bool isCounted(std::uint32_t /*trades*/, std::uint32_t /*realTrades*/) { return true; }
  };

  /**
   * @brief Scale policy: the statistic as it is (the study's V0, V1 and V3).
   */
  class RawScale
  {
  public:
    /**
     * @brief Transforms one pattern's counted values in place.
     * @param values The counted values, the real one included.
     * @param trades Their trade counts (unused).
     * @param realPosition The real value's position (unused).
     * @return true (a raw pattern is always testable).
     */
    static bool transform(std::vector<double>& /*values*/, const std::vector<std::uint32_t>& /*trades*/,
                          std::size_t /*realPosition*/)
    {
      return true;
    }
  };

  /**
   * @brief Scale policy: each pattern's values standardized by their own mean and standard
   *        deviation over the counted permutations, the real value included (the study's V2).
   *
   * Works with any statistic, profit factor included, and keeps the values continuous.
   */
  class StandardizedScale
  {
  public:
    /**
     * @brief Transforms one pattern's counted values in place: (x - mean) / sd.
     * @param values The counted values.
     * @param trades Their trade counts (unused).
     * @param realPosition The real value's position (unused).
     * @return false if they have no spread (the pattern cannot be tested).
     */
    static bool transform(std::vector<double>& values, const std::vector<std::uint32_t>& /*trades*/,
                          std::size_t /*realPosition*/)
    {
      if (values.size() < 2)
        return false;
      double mean = 0.0;
      for (double v : values)
        mean += v;
      mean /= static_cast<double>(values.size());
      double ss = 0.0;
      for (double v : values)
        ss += (v - mean) * (v - mean);
      const double sd = std::sqrt(ss / static_cast<double>(values.size() - 1));
      if (!(sd > 0.0))
        return false;
      for (double& v : values)
        v = (v - mean) / sd;
      return true;
    }
  };

  /**
   * @brief Scale policy: each value replaced by minus its p-value among the pattern's counted
   *        values, the real one included (Westfall–Young min-p, the study's V4): p(x) = the share
   *        of counted values >= x.
   */
  class MinPScale
  {
  public:
    /**
     * @brief Transforms one pattern's counted values in place.
     * @param values The counted values.
     * @param trades Their trade counts (unused).
     * @param realPosition The real value's position (unused).
     * @return true if there is at least one value.
     */
    static bool transform(std::vector<double>& values, const std::vector<std::uint32_t>& /*trades*/,
                          std::size_t /*realPosition*/)
    {
      if (values.empty())
        return false;
      std::vector<double> sorted = values;
      std::sort(sorted.begin(), sorted.end());
      const double n = static_cast<double>(values.size());
      for (double& v : values)
        {
          const auto atOrAbove = sorted.end() - std::lower_bound(sorted.begin(), sorted.end(), v);
          v = -static_cast<double>(atOrAbove) / n;
        }
      return true;
    }
  };

  /**
   * @brief Scale policy: each value standardized against the pattern's values with a similar
   *        trade count (the study's V5): z = (x - mean) / sd over the pattern's cells whose trade
   *        count is within ±25% of this cell's (TradeCountMatchedAcceptance), the cell included.
   *
   * Every cell gets a value, so each permutation's maximum is over the same patterns, and the
   * trade count's effect on the statistic is removed cell by cell rather than by leaving cells
   * out. The pattern is tested only if the real cell's stratum has at least kMinStratum other cells
   * and a spread. A permutation cell whose stratum has no spread gets 0.
   */
  class StratifiedStandardizedScale
  {
  public:
    /// The fewest other cells in the real cell's stratum (as the sequential test's 40 at its cap).
    static constexpr std::size_t kMinStratum = 40;
    /// The statistics' trade minimum; no stratum mixes counts below it with counts at or above it.
    static constexpr std::uint32_t kMinTrades = 9;

    /**
     * @brief Transforms one pattern's values in place.
     * @param values The values, the real one included.
     * @param trades Their trade counts.
     * @param realPosition The real value's position.
     * @return false if the real cell's stratum is too small or has no spread.
     */
    static bool transform(std::vector<double>& values, const std::vector<std::uint32_t>& trades,
                          std::size_t realPosition)
    {
      const std::size_t n = values.size();
      std::vector<std::size_t> order(n);
      std::iota(order.begin(), order.end(), std::size_t{0});
      std::sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return trades[a] < trades[b]; });
      std::vector<double> sum(n + 1, 0.0), sumSq(n + 1, 0.0);
      std::vector<std::uint32_t> sortedTrades(n);
      for (std::size_t k = 0; k < n; ++k)
        {
          const double x = values[order[k]];
          sum[k + 1] = sum[k] + x;
          sumSq[k + 1] = sumSq[k] + x * x;
          sortedTrades[k] = trades[order[k]];
        }
      std::vector<double> out(n, 0.0);
      bool realTestable = false;
      for (std::size_t k = 0; k < n; ++k)
        {
          const std::size_t cell = order[k];
          const TradeCountMatchedAcceptance window(trades[cell], 0.25);
          auto lower = static_cast<std::uint32_t>(std::ceil(window.getLowerBound() - 1e-9));
          auto upper = static_cast<std::uint32_t>(std::floor(window.getUpperBound() + 1e-9));
          // A stratum never crosses the 9-trade minimum, below which the ratio statistics are fixed
          // at a neutral value.
          if (trades[cell] >= kMinTrades)
            lower = std::max(lower, kMinTrades);
          else
            upper = std::min(upper, kMinTrades - 1);
          const auto lo = std::lower_bound(sortedTrades.begin(), sortedTrades.end(), lower);
          const auto hi = std::upper_bound(sortedTrades.begin(), sortedTrades.end(), upper);
          const std::size_t a = static_cast<std::size_t>(lo - sortedTrades.begin());
          const std::size_t b = static_cast<std::size_t>(hi - sortedTrades.begin());
          const double m = static_cast<double>(b - a);
          double z = 0.0;
          if (m >= 2.0)
            {
              const double mean = (sum[b] - sum[a]) / m;
              const double var = std::max(0.0, (sumSq[b] - sumSq[a] - m * mean * mean) / (m - 1.0));
              const double sd = std::sqrt(var);
              if (sd > 1e-12 * std::max(1.0, std::fabs(mean)))
                {
                  z = (values[cell] - mean) / sd;
                  if (cell == realPosition)
                    realTestable = (b - a - 1) >= kMinStratum;
                }
            }
          out[cell] = z;
        }
      values = std::move(out);
      return realTestable;
    }
  };

  /**
   * @brief A family's values on one scale, ready for the step-down: patterns × columns, with one
   *        column playing the real series and the others the permutations.
   *
   * A NaN value leaves the pattern out of that column's maximum; a pattern whose real value is NaN
   * is not tested. Built once, then only read.
   *
   * @param values The values, column-major (column j, pattern i at j * patterns + i).
   * @param patterns The number of patterns.
   * @param columns The number of columns.
   * @param realColumn The column that plays the real series.
   */
  class StepDownValues
  {
  public:
    /**
     * @brief Holds the values.
     * @param values The values, column-major.
     * @param patterns The patterns.
     * @param columns The columns.
     * @param realColumn The real column.
     * @throws std::invalid_argument if the sizes disagree, there are fewer than 2 columns or the
     *         real column is out of range.
     */
    StepDownValues(std::vector<double> values, std::size_t patterns, std::size_t columns, std::size_t realColumn)
      : mValues(std::move(values)), mPatterns(patterns), mColumns(columns), mRealColumn(realColumn)
    {
      if (mValues.size() != patterns * columns)
        throw std::invalid_argument("StepDownValues: the values do not fill patterns x columns");
      if (columns < 2 || realColumn >= columns)
        throw std::invalid_argument("StepDownValues: need a real column and at least one permutation");
    }

    /** @brief The number of patterns. @return K. */
    std::size_t getPatternCount() const { return mPatterns; }
    /** @brief The number of columns. @return C. */
    std::size_t getColumnCount() const { return mColumns; }
    /** @brief The real column. @return Its index. */
    std::size_t getRealColumn() const { return mRealColumn; }

    /**
     * @brief One value.
     * @param pattern The pattern.
     * @param column The column.
     * @return The value, or NaN if left out.
     */
    double get(std::size_t pattern, std::size_t column) const { return mValues[column * mPatterns + pattern]; }

    /**
     * @brief Whether a pattern is tested.
     * @param pattern The pattern.
     * @return true if its real value is not NaN.
     */
    bool isTested(std::size_t pattern) const { return !std::isnan(get(pattern, mRealColumn)); }

  private:
    std::vector<double> mValues;
    std::size_t mPatterns;
    std::size_t mColumns;
    std::size_t mRealColumn;
  };

  /**
   * @brief Builds a family's step-down values from a joint permutation matrix.
   *
   * For each pattern: it is tested only if it has at least 9 trades in the real column, its real
   * statistic is defined, it has at least Acceptance::kMinCountedColumns counted permutations and
   * Scale::transform() accepts its values. Its counted values (the real one included) are put on
   * the scale; uncounted ones are left out (NaN) or, with LowestBelowMinimumAcceptance, set to
   * minus infinity.
   *
   * @tparam Acceptance LowestBelowMinimumAcceptance or MatchedTradeCountAcceptance.
   * @tparam Scale RawScale, StandardizedScale or MinPScale.
   * @tparam Matrix A JointPermutationMatrix.
   * @param matrix The matrix.
   * @param statistic The statistic.
   * @param realColumn The column that plays the real series.
   * @param realOverrides Replacement real values (pattern, value), for planted edges.
   * @return The values.
   * @throws std::invalid_argument if realColumn is out of range.
   */
  template <class Acceptance, class Scale, class Matrix>
  StepDownValues buildStepDownValues(const Matrix& matrix, JointStatistic statistic, std::size_t realColumn,
                                     const std::vector<std::pair<std::size_t, double>>& realOverrides = {})
  {
    const std::size_t K = matrix.getPatternCount();
    const std::size_t C = matrix.getColumnCount();
    if (realColumn >= C)
      throw std::invalid_argument("buildStepDownValues: the real column is out of range");
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    std::vector<double> out(K * C, kNaN);
    std::vector<double> overrides(K, kNaN);
    for (const auto& [pattern, value] : realOverrides)
      overrides.at(pattern) = value;

    std::vector<double> counted;
    std::vector<std::uint32_t> countedTrades;
    std::vector<std::size_t> countedColumns;
    for (std::size_t i = 0; i < K; ++i)
      {
        const std::uint32_t realTrades = matrix.getTrades(i, realColumn);
        if (realTrades < 9)
          continue;
        counted.clear();
        countedTrades.clear();
        countedColumns.clear();
        bool realCounted = false;
        std::size_t realPosition = 0;
        for (std::size_t j = 0; j < C; ++j)
          {
            double x = (j == realColumn && !std::isnan(overrides[i])) ? overrides[i]
                                                                      : matrix.getStatistic(i, j, statistic);
            if (std::isnan(x) && Acceptance::kCountsEveryCell)
              x = 0.0;
            if (std::isnan(x) || !Acceptance::isCounted(matrix.getTrades(i, j), realTrades))
              continue;
            if (j == realColumn)
              realPosition = counted.size();
            counted.push_back(x);
            countedTrades.push_back(matrix.getTrades(i, j));
            countedColumns.push_back(j);
            realCounted = realCounted || j == realColumn;
          }
        if (!realCounted || counted.size() - 1 < Acceptance::kMinCountedColumns)
          continue;
        if (!Scale::transform(counted, countedTrades, realPosition))
          continue;
        if constexpr (Acceptance::kScoresUncountedAsLowest)
          for (std::size_t j = 0; j < C; ++j)
            out[j * K + i] = -std::numeric_limits<double>::infinity();
        for (std::size_t k = 0; k < counted.size(); ++k)
          out[countedColumns[k] * K + i] = counted[k];
      }
    return StepDownValues(std::move(out), K, C, realColumn);
  }

  /**
   * @brief Romano–Wolf step-down adjusted p-values, in one pass over the permutations
   *        (Romano and Wolf 2016; Masters' stepwise algorithm).
   *
   * The tested patterns are ranked by their real value, best first. For each permutation column
   * and each pattern s, the maximum of the values of s and every pattern ranked below it is
   * compared with s's real value; count_s is the number of columns where it is at least as large.
   * The raw p-value is (1 + count_s) / (M + 1), M the permutation columns, and the adjusted
   * p-values are made non-decreasing down the ranking. Left-out (NaN) values do not enter a
   * maximum. Untested patterns get NaN.
   * @param values The family's values.
   * @return Each pattern's adjusted p-value, or NaN if untested.
   */
  inline std::vector<double> stepDownAdjustedPValues(const StepDownValues& values)
  {
    const std::size_t K = values.getPatternCount();
    const std::size_t C = values.getColumnCount();
    const std::size_t r = values.getRealColumn();
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < K; ++i)
      if (values.isTested(i))
        order.push_back(i);
    std::stable_sort(order.begin(), order.end(),
                     [&](std::size_t a, std::size_t b) { return values.get(a, r) > values.get(b, r); });

    std::vector<std::uint32_t> counts(order.size(), 0);
    for (std::size_t j = 0; j < C; ++j)
      {
        if (j == r)
          continue;
        double runningMax = -std::numeric_limits<double>::infinity();
        bool any = false;
        for (std::size_t s = order.size(); s-- > 0;)
          {
            const double x = values.get(order[s], j);
            if (!std::isnan(x) && (!any || x > runningMax))
              {
                runningMax = x;
                any = true;
              }
            if (any && runningMax >= values.get(order[s], r))
              ++counts[s];
          }
      }

    std::vector<double> adjusted(K, std::numeric_limits<double>::quiet_NaN());
    const double denominator = static_cast<double>(C - 1) + 1.0;
    double previous = 0.0;
    for (std::size_t s = 0; s < order.size(); ++s)
      {
        const double p = std::max(previous, (1.0 + static_cast<double>(counts[s])) / denominator);
        adjusted[order[s]] = p;
        previous = p;
      }
    return adjusted;
  }
}
