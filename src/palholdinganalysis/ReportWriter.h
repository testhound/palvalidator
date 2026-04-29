// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file ReportWriter.h
 *
 * @brief Writes the final markdown report (report.md) summarizing the
 *        full holding period optimization run.
 *
 * The report has one section per direction containing:
 *   - The Phase B recommendation and boundary status
 *   - The Phase C bootstrap outputs at L_auto / L/2 / 2L
 *   - The supplementary statistics (PF ratio, arithmetic mean)
 *   - The decision criteria evaluation (5 conjunctive conditions)
 *   - The adoption decision (adopt or do not adopt)
 *   - Any caveats from BCa stability flags
 *
 * Decision criteria per design document Section 6.5, with the BCa
 * tournament's "trade-level cross-check" replaced by the profit factor
 * ratio test (since this implementation does not run a separate
 * trade-level bootstrap):
 *
 *   1. Primary one-sided upper BCa CI at L_auto excludes zero.
 *   2. Same conclusion at L/2 and 2L (block-length robustness).
 *   3. Profit factor ratio CI excludes 1.0 (cross-statistic robustness).
 *   4. Annualized compound-growth differential >= 0.5% (effect size).
 *   5. Phase B recommendation is not at the --max-hp boundary.
 *
 * If all five hold, the recommendation is adopted. Otherwise the report
 * lists which criteria failed and explains the implication.
 */

#ifndef __REPORT_WRITER_H
#define __REPORT_WRITER_H 1

#include <string>

#include "DecayAnalyzer.h"
#include "ValidationBootstrap.h"
#include "ValidationOrchestrator.h"

namespace palholdinganalysis
{

/**
 * @class ReportInputs
 * @brief Aggregates all the inputs needed to produce the report.
 *
 * Bundling them into a single object keeps the writer's signature small
 * and makes the data flow easy to follow.
 */
class ReportInputs
{
public:
  ReportInputs(const std::string& configPath,
               const std::string& outputDir,
               const std::string& tickerSymbol,
               unsigned int maxHoldingPeriod,
               unsigned int baselineHoldingPeriod,
               const DecayAnalysisResult& longDecay,
               const DecayAnalysisResult& shortDecay,
               const ValidationResult& validation,
               const ValidationBootstrapResult& longBootstrap,
               const ValidationBootstrapResult& shortBootstrap,
               unsigned int numResamples,
               double confidenceLevel,
               uint64_t seed)
    : mConfigPath(configPath),
      mOutputDir(outputDir),
      mTickerSymbol(tickerSymbol),
      mMaxHoldingPeriod(maxHoldingPeriod),
      mBaselineHoldingPeriod(baselineHoldingPeriod),
      mLongDecay(longDecay),
      mShortDecay(shortDecay),
      mValidation(validation),
      mLongBootstrap(longBootstrap),
      mShortBootstrap(shortBootstrap),
      mNumResamples(numResamples),
      mConfidenceLevel(confidenceLevel),
      mSeed(seed)
  {}

  const std::string& getConfigPath()         const { return mConfigPath; }
  const std::string& getOutputDir()          const { return mOutputDir; }
  const std::string& getTickerSymbol()       const { return mTickerSymbol; }
  unsigned int getMaxHoldingPeriod()         const { return mMaxHoldingPeriod; }
  unsigned int getBaselineHoldingPeriod()    const { return mBaselineHoldingPeriod; }
  const DecayAnalysisResult& getLongDecay()  const { return mLongDecay; }
  const DecayAnalysisResult& getShortDecay() const { return mShortDecay; }
  const ValidationResult& getValidation()    const { return mValidation; }
  const ValidationBootstrapResult& getLongBootstrap()  const { return mLongBootstrap; }
  const ValidationBootstrapResult& getShortBootstrap() const { return mShortBootstrap; }
  unsigned int getNumResamples()             const { return mNumResamples; }
  double       getConfidenceLevel()          const { return mConfidenceLevel; }
  uint64_t     getSeed()                     const { return mSeed; }

private:
  std::string mConfigPath;
  std::string mOutputDir;
  std::string mTickerSymbol;
  unsigned int mMaxHoldingPeriod;
  unsigned int mBaselineHoldingPeriod;
  const DecayAnalysisResult&       mLongDecay;
  const DecayAnalysisResult&       mShortDecay;
  const ValidationResult&          mValidation;
  const ValidationBootstrapResult& mLongBootstrap;
  const ValidationBootstrapResult& mShortBootstrap;
  unsigned int mNumResamples;
  double       mConfidenceLevel;
  uint64_t     mSeed;
};

/**
 * @class DecisionCriteria
 * @brief The five conjunctive conditions and their evaluation result.
 *
 * Constructed for one direction; carries each individual criterion's
 * pass/fail and a synthesized adoption decision.
 */
class DecisionCriteria
{
public:
  DecisionCriteria(bool primaryExcludesZero,
                   bool sensitivityRobust,
                   bool pfRatioExcludesOne,
                   bool effectSizeMet,
                   bool notAtBoundary)
    : mPrimaryExcludesZero(primaryExcludesZero),
      mSensitivityRobust(sensitivityRobust),
      mPfRatioExcludesOne(pfRatioExcludesOne),
      mEffectSizeMet(effectSizeMet),
      mNotAtBoundary(notAtBoundary)
  {}

  bool getPrimaryExcludesZero() const { return mPrimaryExcludesZero; }
  bool getSensitivityRobust()   const { return mSensitivityRobust; }
  bool getPfRatioExcludesOne()  const { return mPfRatioExcludesOne; }
  bool getEffectSizeMet()       const { return mEffectSizeMet; }
  bool getNotAtBoundary()       const { return mNotAtBoundary; }

  /// All five criteria hold.
  bool isAdopted() const
  {
    return mPrimaryExcludesZero
        && mSensitivityRobust
        && mPfRatioExcludesOne
        && mEffectSizeMet
        && mNotAtBoundary;
  }

private:
  bool mPrimaryExcludesZero;
  bool mSensitivityRobust;
  bool mPfRatioExcludesOne;
  bool mEffectSizeMet;
  bool mNotAtBoundary;
};

/**
 * @brief Evaluate decision criteria for one direction.
 *
 * @param decay     The decay analysis result for this direction.
 * @param boot      The bootstrap result for this direction.
 * @param effectSizeThreshold  Annualized differential threshold (e.g., 0.005 = 0.5%).
 *                             Per design Section 6.5, set to 0.005 by default.
 */
DecisionCriteria evaluateDecisionCriteria(
    const DecayAnalysisResult& decay,
    const ValidationBootstrapResult& boot,
    const Decimal& effectSizeThreshold);

/**
 * @brief Write the markdown report.
 *
 * @throws std::runtime_error if the file cannot be opened for writing.
 */
void writeReport(const ReportInputs& inputs, const std::string& reportPath);

/**
 * @brief Write the per-direction validation CSV (one row per BCa pass).
 *
 * Columns:
 *   statistic,blockLength,pointEstimate,lowerBound,upperBound,
 *   z0,acceleration,transformStable,transformMonotone
 *
 * Statistics: "geomean_diff_L_auto", "geomean_diff_L_half",
 *             "geomean_diff_L_double", "pf_ratio", "arithmetic_mean".
 *
 * @throws std::runtime_error if the file cannot be opened for writing.
 */
void writeValidationCsv(const ValidationBootstrapResult& bootstrap,
                        const std::string& csvPath);

/**
 * @brief Write run_metadata.json with inputs and seed information.
 *
 * @throws std::runtime_error if the file cannot be opened for writing.
 */
void writeRunMetadata(const ReportInputs& inputs, const std::string& jsonPath);

} // namespace palholdinganalysis

#endif // __REPORT_WRITER_H
