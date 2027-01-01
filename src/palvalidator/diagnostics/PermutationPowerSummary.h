#pragma once

#include <cstddef>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

namespace palvalidator::diagnostics
{
  /**
   * @brief One tested pattern's power figures: its trade count, the edge its test detects with the
   *        report's power (DetectableEdge), per trade and annualized, and its profit target.
   *
   * A trade's return cannot exceed the profit target (apart from gaps through it), so neither can
   * the mean trade return. A detectable per-trade edge at or above the target means that no
   * achievable edge is detected with the report's power.
   *
   * @param tradeCount The pattern's closed trades in the window.
   * @param perTradeEdge The detectable edge per trade as a simple return, or none if it is not
   *        defined (fewer than two trades, no spread or no trades per year).
   * @param annualizedEdge The detectable edge as an annualized return, or none if not defined.
   * @param profitTarget The pattern's profit target as a fraction of the entry price (0.01 = 1%), > 0.
   */
  class PatternPower
  {
  public:
    /**
     * @brief Records one pattern's figures.
     * @param tradeCount The closed trades.
     * @param perTradeEdge The per-trade detectable edge, or none.
     * @param annualizedEdge The annualized detectable edge, or none.
     * @param profitTarget The profit target as a fraction.
     * @throws std::invalid_argument if the profit target is not positive.
     */
    PatternPower(std::size_t tradeCount, std::optional<double> perTradeEdge, std::optional<double> annualizedEdge,
                 double profitTarget);

    /**
     * @brief The number of closed trades.
     * @return The count.
     */
    std::size_t getTradeCount() const { return mTradeCount; }

    /**
     * @brief The detectable edge per trade.
     * @return The edge as a simple return, or none if not defined.
     */
    const std::optional<double>& getPerTradeEdge() const { return mPerTradeEdge; }

    /**
     * @brief The annualized detectable edge.
     * @return The edge, or none if not defined.
     */
    const std::optional<double>& getAnnualizedEdge() const { return mAnnualizedEdge; }

    /**
     * @brief The profit target.
     * @return The target as a fraction of the entry price.
     */
    double getProfitTarget() const { return mProfitTarget; }

    /**
     * @brief The detectable per-trade edge as a share of the profit target.
     * @return perTradeEdge / profitTarget, or none if the edge is not defined.
     */
    std::optional<double> getEdgeToTarget() const;

    /**
     * @brief Whether no achievable edge is detected with the report's power: the detectable
     *        per-trade edge is at or above the profit target, or is not defined.
     * @return true if the pattern's test cannot be expected to detect it.
     */
    bool isBeyondTarget() const;

  private:
    std::size_t mTradeCount;
    std::optional<double> mPerTradeEdge;
    std::optional<double> mAnnualizedEdge;
    double mProfitTarget;
  };

  /**
   * @brief The tested patterns' power figures summarized by trade count
   *        (pal-validation-pipeline-assessment.md, section 3.6).
   *
   * For each range of trade counts: the number of tested patterns, the median detectable edge per
   * trade, the median profit target, the median ratio of the two, the median annualized detectable
   * edge, and how many patterns' detectable edge is at or beyond their profit target (their tests
   * cannot be expected to detect any achievable edge). A window whose tested patterns mostly need
   * an edge near their whole profit target is too short for the test to find anything but patterns
   * that win nearly every trade.
   *
   * Usage: construct from the tested patterns' figures, the untested patterns' count and the
   * test's settings, and write() the report.
   *
   * @param patterns The tested patterns' figures.
   * @param untestedCount Patterns not tested (below the minimum trade count, or untestable).
   * @param alpha The significance level the edges were computed at.
   * @param power The power the edges were computed at.
   */
  class PermutationPowerSummary
  {
  public:
    /**
     * @brief Summarizes the patterns' power figures.
     * @param patterns The tested patterns' figures.
     * @param untestedCount The untested patterns.
     * @param alpha The significance level.
     * @param power The power.
     */
    PermutationPowerSummary(std::vector<PatternPower> patterns, std::size_t untestedCount, double alpha, double power);

    /**
     * @brief The figures for one range of trade counts. Medians of the edges are over the patterns
     *        whose edge is defined.
     *
     * @param label The range, as printed (for example "12-15").
     * @param count The tested patterns in the range.
     * @param medianPerTradeEdge The median per-trade detectable edge, or none.
     * @param medianProfitTarget The median profit target, or none with no patterns.
     * @param medianEdgeToTarget The median ratio of the per-trade edge to the target, or none.
     * @param medianAnnualizedEdge The median annualized detectable edge, or none.
     * @param beyondTargetCount The patterns whose edge is at or beyond their target, or undefined.
     */
    class Row
    {
    public:
      Row(std::string label, std::size_t count, std::optional<double> medianPerTradeEdge,
          std::optional<double> medianProfitTarget, std::optional<double> medianEdgeToTarget,
          std::optional<double> medianAnnualizedEdge, std::size_t beyondTargetCount)
        : mLabel(std::move(label)), mCount(count), mMedianPerTradeEdge(medianPerTradeEdge),
          mMedianProfitTarget(medianProfitTarget), mMedianEdgeToTarget(medianEdgeToTarget),
          mMedianAnnualizedEdge(medianAnnualizedEdge), mBeyondTargetCount(beyondTargetCount)
      {}

      /**
       * @brief The range's label.
       * @return The label.
       */
      const std::string& getLabel() const { return mLabel; }

      /**
       * @brief The tested patterns in the range.
       * @return The count.
       */
      std::size_t getCount() const { return mCount; }

      /**
       * @brief The median per-trade detectable edge.
       * @return The median, or none.
       */
      const std::optional<double>& getMedianPerTradeEdge() const { return mMedianPerTradeEdge; }

      /**
       * @brief The median profit target.
       * @return The median, or none.
       */
      const std::optional<double>& getMedianProfitTarget() const { return mMedianProfitTarget; }

      /**
       * @brief The median ratio of the per-trade detectable edge to the profit target.
       * @return The median, or none.
       */
      const std::optional<double>& getMedianEdgeToTarget() const { return mMedianEdgeToTarget; }

      /**
       * @brief The median annualized detectable edge.
       * @return The median, or none.
       */
      const std::optional<double>& getMedianAnnualizedEdge() const { return mMedianAnnualizedEdge; }

      /**
       * @brief The patterns whose detectable edge is at or beyond their profit target.
       * @return The count.
       */
      std::size_t getBeyondTargetCount() const { return mBeyondTargetCount; }

    private:
      std::string mLabel;
      std::size_t mCount;
      std::optional<double> mMedianPerTradeEdge;
      std::optional<double> mMedianProfitTarget;
      std::optional<double> mMedianEdgeToTarget;
      std::optional<double> mMedianAnnualizedEdge;
      std::size_t mBeyondTargetCount;
    };

    /**
     * @brief The rows by trade count (below 9, 9-11, 12-15, 16-20, 21-30, 31-50, 51 or more),
     *        empty ranges left out, then "all".
     * @return The rows.
     */
    std::vector<Row> getRows() const;

    /**
     * @brief Writes the summary.
     * @param os The stream.
     */
    void write(std::ostream& os) const;

  private:
    Row makeRow(const std::string& label, std::size_t lowest, std::size_t highest) const;

    std::vector<PatternPower> mPatterns;
    std::size_t mUntestedCount;
    double mAlpha;
    double mPower;
  };
}
