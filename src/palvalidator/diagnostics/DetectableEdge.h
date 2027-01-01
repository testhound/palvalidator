#pragma once

#include <cstddef>
#include <vector>

namespace palvalidator::diagnostics
{
  /**
   * @brief The smallest annualized edge a pattern's permutation test detects with a given power,
   *        by a normal approximation (pal-validation-pipeline-assessment.md, section 3.6).
   *
   * The permutation test's statistic is the total log return, the sum of the trades' log returns.
   * Approximated as a one-sided z-test on the mean trade log return, with the spread of the
   * pattern's own trades, the test detects a shift in the mean trade log return of
   *
   *   delta = (z(1 - alpha) + z(power)) × s / sqrt(n)
   *
   * with the given power, where n is the number of trades and s their standard deviation. At
   * lambda trades a year, that is an annual log return of delta × lambda, reported as the
   * annualized return exp(delta × lambda) - 1.
   *
   * The edge is relative to the permutation null (what the pattern earns with its timing
   * shuffled), not to zero. The approximation is rough for few trades with skewed returns; it is
   * meant for comparing patterns and window lengths, and for comparing the detectable edge with
   * the pattern's profit target.
   *
   * Usage: construct from one pattern's closed-trade log returns and check isDefined() before
   * reading the edge.
   *
   * @param tradeLogReturns The pattern's closed trades' log returns (the sum of log(1 + r) over
   *        each trade's bars), gross of costs.
   * @param tradesPerYear The pattern's trades per year over the window (lambda).
   * @param alpha The one-sided significance level, in (0, 1).
   * @param power The detection probability, in (0, 1).
   */
  class DetectableEdge
  {
  public:
    /**
     * @brief Computes the detectable edge.
     * @param tradeLogReturns The trades' log returns.
     * @param tradesPerYear Trades per year.
     * @param alpha The significance level.
     * @param power The power.
     * @throws std::invalid_argument if alpha or power is outside (0, 1) or tradesPerYear is negative.
     */
    DetectableEdge(const std::vector<double>& tradeLogReturns, double tradesPerYear, double alpha, double power);

    /**
     * @brief Whether the edge is defined: at least two trades, a positive spread and a positive
     *        trade rate.
     * @return true if the edge can be read.
     */
    bool isDefined() const;

    /**
     * @brief The number of trades.
     * @return n.
     */
    std::size_t getTradeCount() const { return mTradeCount; }

    /**
     * @brief The standard deviation of the trades' log returns (n - 1 denominator).
     * @return s, or 0 with fewer than two trades.
     */
    double getTradeLogReturnStdDev() const { return mStdDev; }

    /**
     * @brief The detectable shift in the mean trade log return.
     * @return delta.
     * @throws std::logic_error if the edge is not defined.
     */
    double getPerTradeLogEdge() const;

    /**
     * @brief The detectable shift in the mean trade return, as a simple return.
     * @return exp(delta) - 1.
     * @throws std::logic_error if the edge is not defined.
     */
    double getPerTradeEdge() const;

    /**
     * @brief The detectable edge as an annualized return.
     * @return exp(delta × lambda) - 1.
     * @throws std::logic_error if the edge is not defined.
     */
    double getAnnualizedEdge() const;

  private:
    std::size_t mTradeCount;
    double mStdDev;
    double mTradesPerYear;
    double mZ;
  };
}
