#pragma once

#include <cstddef>
#include <ostream>
#include <vector>

namespace palvalidator::diagnostics
{
  /**
   * @brief One bin of a p-value histogram: the p-values in (lower, upper], or [0, upper] for the
   *        first bin, with the count a test on data with no edge would give.
   *
   * @param lower The bin's lower edge (exclusive, except 0).
   * @param upper The bin's upper edge (inclusive).
   * @param count The p-values in the bin.
   * @param expectedUnderNull The count expected if every pattern had no edge: (upper - lower) × tested.
   */
  class PValueBin
  {
  public:
    PValueBin(double lower, double upper, std::size_t count, double expectedUnderNull)
      : mLower(lower), mUpper(upper), mCount(count), mExpectedUnderNull(expectedUnderNull)
    {}

    /**
     * @brief The lower edge.
     * @return The lower edge, exclusive except for 0.
     */
    double getLower() const { return mLower; }

    /**
     * @brief The upper edge.
     * @return The upper edge, inclusive.
     */
    double getUpper() const { return mUpper; }

    /**
     * @brief The number of p-values in the bin.
     * @return The count.
     */
    std::size_t getCount() const { return mCount; }

    /**
     * @brief The count expected if no pattern had an edge.
     * @return (upper - lower) × the number of tested patterns.
     */
    double getExpectedUnderNull() const { return mExpectedUnderNull; }

  private:
    double mLower;
    double mUpper;
    std::size_t mCount;
    double mExpectedUnderNull;
  };

  /**
   * @brief How the tested patterns' permutation p-values compare with what data with no edge gives
   *        (pal-validation-pipeline-assessment.md, section 3.7).
   *
   * If no pattern has an edge, calibrated p-values are uniform: about threshold × tested patterns
   * survive by chance, the histogram is flat and π0 (the estimated share of patterns with no edge)
   * is about 1. An excess of small p-values, a histogram falling from left to right and π0 well
   * below 1 are the signs of patterns with an edge. The summary is a diagnostic for the whole
   * family; it does not select patterns.
   *
   * The sequential test's p-values are discrete, so the uniform counts are approximate (the
   * exact null share at or below 0.05 is slightly under 0.05).
   *
   * Usage: construct from the tested patterns' p-values (patterns below the minimum trade count
   * and untestable ones have no p-value and are left out) and write() the report.
   *
   * @param testedPValues The p-values of the tested patterns, in any order, each in [0, 1].
   * @param threshold The p-value threshold patterns are selected at (p <= threshold), in (0, 1).
   */
  class PermutationPValueSummary
  {
  public:
    /**
     * @brief Summarizes the tested patterns' p-values.
     * @param testedPValues The tested patterns' p-values.
     * @param threshold The selection threshold.
     * @throws std::invalid_argument if a p-value is outside [0, 1] or the threshold outside (0, 1).
     */
    PermutationPValueSummary(std::vector<double> testedPValues, double threshold);

    /**
     * @brief The number of tested patterns.
     * @return The count.
     */
    std::size_t getTestedCount() const { return mPValues.size(); }

    /**
     * @brief The selection threshold.
     * @return The threshold.
     */
    double getThreshold() const { return mThreshold; }

    /**
     * @brief The number of patterns at or below the threshold (the survivors).
     * @return The count.
     */
    std::size_t getSurvivorCount() const { return countAtOrBelow(mThreshold); }

    /**
     * @brief The number of survivors expected if no pattern had an edge.
     * @return threshold × tested.
     */
    double getExpectedSurvivorsUnderNull() const;

    /**
     * @brief The number of p-values at or below x.
     * @param x The level.
     * @return The count.
     */
    std::size_t countAtOrBelow(double x) const;

    /**
     * @brief Storey's estimate of the share of patterns with no edge, at lambda = 0.5.
     *
     * The share of p-values above 0.5, divided by 0.5. It is not capped at 1: values above 1 mean
     * fewer small p-values than chance gives, as on data with no edge.
     *
     * @return π0, or 1 with no tested patterns.
     */
    double getPi0() const;

    /**
     * @brief The histogram of the p-values with the counts expected under no edge.
     *
     * Bins: [0, 0.001], (0.001, 0.01], (0.01, 0.05], (0.05, 0.1], then tenths to 0.9, then
     * (0.9, 0.95] and (0.95, 1].
     *
     * @return The bins, in order.
     */
    std::vector<PValueBin> getHistogram() const;

    /**
     * @brief Writes the summary and the histogram.
     * @param os The stream.
     */
    void write(std::ostream& os) const;

  private:
    std::vector<double> mPValues;
    double mThreshold;
  };
}
