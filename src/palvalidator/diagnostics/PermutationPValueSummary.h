#pragma once

#include <cstddef>
#include <ostream>
#include <vector>

#include "SequentialNullDistribution.h"

namespace palvalidator::diagnostics
{
  /**
   * @brief One bin of a p-value histogram: the p-values in (lower, upper], or [0, upper] for the
   *        first bin, with the count a test on data with no edge would give.
   *
   * @param lower The bin's lower edge (exclusive, except 0).
   * @param upper The bin's upper edge (inclusive).
   * @param count The p-values in the bin.
   * @param expectedUnderNull The count expected if every pattern had no edge: the sum over the tested
   *        patterns of their null probabilities of a p-value in the bin.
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
     * @return The sum of the tested patterns' null probabilities for the bin.
     */
    double getExpectedUnderNull() const { return mExpectedUnderNull; }

  private:
    double mLower;
    double mUpper;
    std::size_t mCount;
    double mExpectedUnderNull;
  };

  /**
   * @brief One tested pattern's p-value and the distribution its p-value has if the pattern has no
   *        edge.
   *
   * @param pValue The p-value, in [0, 1].
   * @param null The sequential test's null distribution for the pattern.
   */
  class TestedPValue
  {
  public:
    TestedPValue(double pValue, SequentialNullDistribution null) : mPValue(pValue), mNull(null) {}

    /**
     * @brief The p-value.
     * @return The p-value.
     */
    double getPValue() const { return mPValue; }

    /**
     * @brief The p-value's distribution if the pattern has no edge.
     * @return The distribution.
     */
    const SequentialNullDistribution& getNull() const { return mNull; }

  private:
    double mPValue;
    SequentialNullDistribution mNull;
  };

  /**
   * @brief How the tested patterns' permutation p-values compare with what data with no edge gives
   *        (pal-validation-pipeline-assessment.md, section 3.7).
   *
   * If no pattern has an edge, the survivors, the counts in each histogram bin and the share above
   * 0.5 have known expectations; π0 (the estimated share of patterns with no edge) is about 1. An
   * excess of small p-values and π0 well below 1 are the signs of patterns with an edge. The
   * summary is a diagnostic for the whole family; it does not select patterns.
   *
   * The expectations are exact for the sequential test (SequentialNullDistribution), summed over
   * the tested patterns: its p-values are not uniform under no edge (about 9% of them are 1 with
   * 10 extremes, where a uniform p-value puts 5% above 0.95).
   *
   * Usage: construct from the tested patterns' p-values and null distributions (patterns below
   * the minimum trade count and untestable ones have no p-value and are left out) and write() the
   * report.
   *
   * @param testedPValues The tested patterns' p-values and null distributions, in any order.
   * @param threshold The p-value threshold patterns are selected at (p <= threshold), in (0, 1).
   */
  class PermutationPValueSummary
  {
  public:
    /**
     * @brief Summarizes the tested patterns' p-values.
     * @param testedPValues The tested patterns' p-values and null distributions.
     * @param threshold The selection threshold.
     * @throws std::invalid_argument if a p-value is outside [0, 1] or the threshold outside (0, 1).
     */
    PermutationPValueSummary(std::vector<TestedPValue> testedPValues, double threshold);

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
     * @return expectedAtOrBelowUnderNull(threshold).
     */
    double getExpectedSurvivorsUnderNull() const { return expectedAtOrBelowUnderNull(mThreshold); }

    /**
     * @brief The number of p-values at or below x expected if no pattern had an edge.
     * @param x The level.
     * @return The sum of the tested patterns' null probabilities P(p <= x).
     */
    double expectedAtOrBelowUnderNull(double x) const;

    /**
     * @brief The number of p-values at or below x.
     * @param x The level.
     * @return The count.
     */
    std::size_t countAtOrBelow(double x) const;

    /**
     * @brief Storey's estimate of the share of patterns with no edge, at lambda = 0.5.
     *
     * The count of p-values above 0.5, divided by the count expected above 0.5 with no edge (half
     * the tested patterns for the sequential test). It is not capped at 1: values above 1 mean
     * fewer small p-values than chance gives.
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
    std::vector<TestedPValue> mPValues;
    double mThreshold;
  };
}
