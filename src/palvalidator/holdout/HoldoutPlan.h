#pragma once

#include <cstddef>
#include <vector>

namespace palvalidator::holdout
{
  /**
   * @brief The holdout decision's power, stated before the holdout is read
   *        (pal-validation-pipeline-assessment.md, section 3.1).
   *
   * Taken from the level-0 meta-strategy's out-of-sample trades: their spread s of log returns,
   * their mean mu and their rate lambda (trades per year). Over a reserved period of Y years the
   * meta-strategy should make about m = lambda * Y trades, and the one-sided t-test at level alpha
   * then detects, with the given power, a mean trade log return of about
   *
   *   delta = (z(1 - alpha) + z(power)) * s / sqrt(m),
   *
   * an annualized return of expm1(delta * lambda). If the out-of-sample mean were the true edge,
   * the test would find it with probability about Phi(mu * sqrt(m) / s - z(1 - alpha)). The
   * out-of-sample mean is what survived selection, so this is an upper estimate. Normal
   * approximations throughout; the decision itself uses Student's t.
   *
   * Built once and then only read.
   *
   * @param oosTradeLogReturns The meta-strategy's out-of-sample trade log returns, net of costs.
   * @param tradesPerYear Its out-of-sample trades per year.
   * @param holdoutYears The reserved period's length in years.
   * @param alpha The decision's significance level.
   * @param power The power the detectable edge is computed at.
   */
  class HoldoutPlan
  {
  public:
    /**
     * @brief Computes the plan.
     * @param oosTradeLogReturns The out-of-sample trade log returns.
     * @param tradesPerYear Trades per year.
     * @param holdoutYears The reserved period in years.
     * @param alpha The significance level.
     * @param power The power.
     * @throws std::invalid_argument if alpha or power is outside (0, 1), or tradesPerYear or
     *         holdoutYears is negative.
     */
    HoldoutPlan(const std::vector<double>& oosTradeLogReturns, double tradesPerYear, double holdoutYears,
                double alpha, double power);

    /**
     * @brief Whether the plan can be computed: at least two out-of-sample trades with different
     *        returns, and at least two expected holdout trades.
     * @return true if the figures below can be read.
     */
    bool isDefined() const;

    /**
     * @brief The number of out-of-sample trades.
     * @return n.
     */
    std::size_t getOosTradeCount() const { return mOosTradeCount; }

    /**
     * @brief The out-of-sample mean trade log return.
     * @return mu, or 0 without trades.
     */
    double getOosMeanLogReturn() const { return mOosMean; }

    /**
     * @brief The out-of-sample spread of trade log returns (n - 1 denominator).
     * @return s, or 0 with fewer than two trades.
     */
    double getOosStdDev() const { return mOosStdDev; }

    /**
     * @brief The out-of-sample annualized return implied by mu and lambda.
     * @return expm1(mu * lambda).
     */
    double getOosAnnualizedReturn() const;

    /**
     * @brief The trades per year.
     * @return lambda.
     */
    double getTradesPerYear() const { return mTradesPerYear; }

    /**
     * @brief The trades expected in the reserved period.
     * @return lambda * Y.
     */
    double getExpectedTradeCount() const { return mTradesPerYear * mHoldoutYears; }

    /**
     * @brief The smallest mean trade log return the decision detects with the plan's power.
     * @return delta.
     * @throws std::logic_error if the plan is not defined.
     */
    double getDetectablePerTradeLogEdge() const;

    /**
     * @brief The detectable edge, annualized.
     * @return expm1(delta * lambda).
     * @throws std::logic_error if the plan is not defined.
     */
    double getDetectableAnnualizedReturn() const;

    /**
     * @brief The probability that the t-test finds the out-of-sample edge, if it is the true edge.
     * @return Phi(mu * sqrt(m) / s - z(1 - alpha)).
     * @throws std::logic_error if the plan is not defined.
     */
    double getPowerAtOosEdge() const;

    /**
     * @brief The significance level.
     * @return alpha.
     */
    double getAlpha() const { return mAlpha; }

    /**
     * @brief The power the detectable edge is computed at.
     * @return The power.
     */
    double getPower() const { return mPower; }

  private:
    void requireDefined() const;

    std::size_t mOosTradeCount;
    double mOosMean;
    double mOosStdDev;
    double mTradesPerYear;
    double mHoldoutYears;
    double mAlpha;
    double mPower;
  };
}
