#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace palvalidator::holdout
{
  /// The holdout's verdict.
  enum class HoldoutVerdict
  {
    Pass,
    Fail,
    InsufficientData
  };

  /**
   * @brief The verdict as the reports print it.
   * @param verdict The verdict.
   * @return "PASS", "FAIL" or "INSUFFICIENT DATA".
   */
  std::string verdictText(HoldoutVerdict verdict);

  /**
   * @brief The holdout's go/no-go decision on the level-0 meta-strategy
   *        (pal-validation-pipeline-assessment.md, section 3.1).
   *
   * The meta-strategy is backtested once over the reserved period, net of the run's cost model.
   * It passes if both hold:
   * - **Edge present:** a one-sided t-test finds the mean trade log return above 0 at level
   *   alpha (p = P(T > t), T Student's t with n - 1 degrees of freedom, t = mean / (s / sqrt(n))).
   * - **Edge large enough:** the observed annualized return, expm1(sum of log returns / years),
   *   is above the hurdle (the larger of the base and the stress hurdle, as the meta gates use).
   *
   * With fewer than kMinimumTrades trades, or trades that all have the same log return, the test
   * cannot run and the verdict is INSUFFICIENT DATA, which is not a pass.
   *
   * Built once from the trades and then only read.
   *
   * @param tradeLogReturns Each closed trade's log return, net of costs.
   * @param years The length of the reserved period in years.
   * @param hurdle The annualized return the meta-strategy must beat, a fraction.
   * @param alpha The t-test's one-sided significance level.
   */
  class HoldoutDecision
  {
  public:
    /// The fewest trades the t-test runs on (as the meta-strategy's verdict, DESIGN.md 9.10).
    static constexpr std::size_t kMinimumTrades = 2;

    /**
     * @brief Decides.
     * @param tradeLogReturns Each trade's log return, net of costs.
     * @param years The reserved period's length in years.
     * @param hurdle The annualized hurdle, a fraction.
     * @param alpha The significance level.
     * @throws std::invalid_argument if years is not positive or alpha is outside (0, 1).
     */
    HoldoutDecision(const std::vector<double>& tradeLogReturns, double years, double hurdle, double alpha);

    /**
     * @brief The number of trades.
     * @return n.
     */
    std::size_t getTradeCount() const { return mTradeCount; }

    /**
     * @brief The mean trade log return.
     * @return The mean, or 0 without trades.
     */
    double getMeanLogReturn() const { return mMean; }

    /**
     * @brief The standard deviation of the trade log returns (n - 1 denominator).
     * @return s, or 0 with fewer than two trades.
     */
    double getStdDev() const { return mStdDev; }

    /**
     * @brief The t statistic.
     * @return mean / (s / sqrt(n)), or nothing if the test cannot run.
     */
    const std::optional<double>& getTStatistic() const { return mTStatistic; }

    /**
     * @brief The one-sided p-value.
     * @return P(T > t), or nothing if the test cannot run.
     */
    const std::optional<double>& getPValue() const { return mPValue; }

    /**
     * @brief The observed annualized return.
     * @return expm1(sum of log returns / years).
     */
    double getAnnualizedReturn() const { return mAnnualizedReturn; }

    /**
     * @brief The reserved period's length.
     * @return Years.
     */
    double getYears() const { return mYears; }

    /**
     * @brief The hurdle.
     * @return The annualized hurdle, a fraction.
     */
    double getHurdle() const { return mHurdle; }

    /**
     * @brief The significance level.
     * @return alpha.
     */
    double getAlpha() const { return mAlpha; }

    /**
     * @brief Whether the t-test found the mean above 0.
     * @return true if p <= alpha.
     */
    bool isSignificant() const;

    /**
     * @brief Whether the annualized return beats the hurdle.
     * @return true if the annualized return is above the hurdle.
     */
    bool clearsHurdle() const { return mAnnualizedReturn > mHurdle; }

    /**
     * @brief The verdict.
     * @return PASS, FAIL or INSUFFICIENT DATA.
     */
    HoldoutVerdict getVerdict() const { return mVerdict; }

    /**
     * @brief Why: the figures behind the verdict.
     * @return One line.
     */
    const std::string& getReason() const { return mReason; }

  private:
    std::size_t mTradeCount;
    double mMean;
    double mStdDev;
    double mSumLog;
    double mYears;
    double mHurdle;
    double mAlpha;
    double mAnnualizedReturn;
    std::optional<double> mTStatistic;
    std::optional<double> mPValue;
    HoldoutVerdict mVerdict;
    std::string mReason;
  };
}
