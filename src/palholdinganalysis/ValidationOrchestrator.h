// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file ValidationOrchestrator.h
 *
 * @brief Drives the OOS validation: runs per-pattern backtests at the
 *        baseline HP=8 and the recommended HP, composes per-direction
 *        daily metastrategy return series, and produces the paired
 *        series used downstream by the bootstrap.
 *
 * Bootstrap inference is not in this sub-phase — this orchestrator stops
 * at producing the paired daily series and writing them to CSV. The
 * paired series CSV is the inspectable checkpoint before the statistical
 * layer is added.
 *
 * Slippage handling: the daily metastrategy return series is built from
 * the per-bar mark-to-market returns produced by
 * BackTester::getAllHighResReturnsWithDates, which does not apply
 * slippage. This matches how the existing palvalidator pipeline builds
 * its bar-level bootstrap input (BacktestingStage extracts raw high-res
 * returns and applies slippage only to trade-level returns, which are
 * a separate input to a different bootstrap statistic). When sub-phase
 * 2.4 adds the trade-level mark-to-market profit factor cross-check,
 * that supplementary statistic will use the slippage-aware
 * getClosedTradeLevelReturns path with DefaultEquitySlippage and
 * exemptLimitOrders=true to match production semantics.
 */

#ifndef __VALIDATION_ORCHESTRATOR_H
#define __VALIDATION_ORCHESTRATOR_H 1

#include <memory>
#include <ostream>
#include <stdexcept>
#include <vector>

#include "MetastrategyComposer.h"
#include "PairedDailyReturn.h"
#include "ValidatorConfiguration.h"
#include "number.h"

namespace palholdinganalysis
{
  /**
   * @class ValidationRequest
   * @brief Inputs to a validation run.
   *
   * The validator runs the OOS pass for both directions (long and short)
   * in a single invocation, since they share the same pool of patterns
   * but use different recommended HPs.
   *
   * Construction validates:
   *   - config is non-null
   *   - baselineHoldingPeriod >= 1
   *   - candidateLongHoldingPeriod >= 1
   *   - candidateShortHoldingPeriod >= 1
   */
  class ValidationRequest
  {
  public:
    using ConfigPtr = std::shared_ptr<mkc_timeseries::ValidatorConfiguration<Decimal>>;

    ValidationRequest(ConfigPtr config,
                      unsigned int baselineHoldingPeriod,
                      unsigned int candidateLongHoldingPeriod,
                      unsigned int candidateShortHoldingPeriod,
                      unsigned int progressReportEveryN = 100)
      : mConfig(std::move(config)),
        mBaselineHoldingPeriod(baselineHoldingPeriod),
        mCandidateLongHoldingPeriod(candidateLongHoldingPeriod),
        mCandidateShortHoldingPeriod(candidateShortHoldingPeriod),
        mProgressReportEveryN(progressReportEveryN)
    {
      if (!mConfig)
        throw std::invalid_argument(
            "ValidationRequest: config must be non-null");
      if (mBaselineHoldingPeriod == 0)
        throw std::invalid_argument(
            "ValidationRequest: baselineHoldingPeriod must be >= 1");
      if (mCandidateLongHoldingPeriod == 0)
        throw std::invalid_argument(
            "ValidationRequest: candidateLongHoldingPeriod must be >= 1");
      if (mCandidateShortHoldingPeriod == 0)
        throw std::invalid_argument(
            "ValidationRequest: candidateShortHoldingPeriod must be >= 1");
    }

    ValidationRequest(const ValidationRequest&)            = default;
    ValidationRequest& operator=(const ValidationRequest&) = default;
    ValidationRequest(ValidationRequest&&)                 = default;
    ValidationRequest& operator=(ValidationRequest&&)      = default;

    const ConfigPtr& getConfig()                       const { return mConfig; }
    unsigned int     getBaselineHoldingPeriod()        const { return mBaselineHoldingPeriod; }
    unsigned int     getCandidateLongHoldingPeriod()   const { return mCandidateLongHoldingPeriod; }
    unsigned int     getCandidateShortHoldingPeriod()  const { return mCandidateShortHoldingPeriod; }
    unsigned int     getProgressReportEveryN()         const { return mProgressReportEveryN; }

  private:
    ConfigPtr    mConfig;
    unsigned int mBaselineHoldingPeriod;
    unsigned int mCandidateLongHoldingPeriod;
    unsigned int mCandidateShortHoldingPeriod;
    unsigned int mProgressReportEveryN;
  };

  /**
   * @class ValidationResult
   * @brief Output of a validation run.
   *
   * Per direction: the paired daily series (baseline vs candidate) and
   * counters describing how many patterns contributed to each side.
   *
   * The orchestrator is granted friend access to populate the result
   * during its run; external readers see immutable getters.
   */
  class ValidationResult
  {
  public:
    ValidationResult() = default;

    ValidationResult(const ValidationResult&)            = default;
    ValidationResult& operator=(const ValidationResult&) = default;
    ValidationResult(ValidationResult&&)                 = default;
    ValidationResult& operator=(ValidationResult&&)      = default;

    const std::vector<PairedDailyReturn>& getLongPairedSeries()  const { return mLongPairedSeries; }
    const std::vector<PairedDailyReturn>& getShortPairedSeries() const { return mShortPairedSeries; }

    unsigned long getLongPatternsProcessed()  const { return mLongPatternsProcessed; }
    unsigned long getShortPatternsProcessed() const { return mShortPatternsProcessed; }
    unsigned long getLongBacktestErrors()     const { return mLongBacktestErrors; }
    unsigned long getShortBacktestErrors()    const { return mShortBacktestErrors; }

  private:
    friend class ValidationOrchestrator;

    std::vector<PairedDailyReturn> mLongPairedSeries;
    std::vector<PairedDailyReturn> mShortPairedSeries;

    unsigned long mLongPatternsProcessed  = 0;
    unsigned long mShortPatternsProcessed = 0;
    unsigned long mLongBacktestErrors     = 0;
    unsigned long mShortBacktestErrors    = 0;
  };

  /**
   * @class ValidationOrchestrator
   * @brief Runs the OOS validation passes and produces the paired
   *        daily series for both directions.
   *
   * For each direction the orchestrator:
   *   1. Iterates the patterns in the configuration's PriceActionLabSystem
   *      (filtered to that direction).
   *   2. Runs two backtests per pattern over the OOS date range —
   *      baseline (HP=8) and candidate (recommended HP).
   *   3. Harvests each backtest's high-resolution dated returns via
   *      BackTester::getAllHighResReturnsWithDates, applying slippage
   *      via DefaultEquitySlippage and exemptLimitOrders=true.
   *   4. Hands the per-pattern returns to MetastrategyComposer to
   *      produce per-direction baseline and candidate daily series.
   *   5. Pairs the two series by date into the final PairedDailyReturn
   *      vector.
   *
   * Single-threaded. Parallelization is planned for a later sub-phase.
   */
  class ValidationOrchestrator
  {
  public:
    ValidationOrchestrator(const ValidationRequest& request,
                           std::ostream& outputStream)
      : mRequest(request),
        mOutputStream(outputStream)
    {}

    ValidationOrchestrator(const ValidationOrchestrator&)            = delete;
    ValidationOrchestrator& operator=(const ValidationOrchestrator&) = delete;

    ValidationResult run();

  private:
    /**
     * Run all per-pattern backtests for one direction at one HP, harvest
     * per-pattern dated returns, and return them as a vector of
     * PatternDatedReturns suitable for MetastrategyComposer input.
     *
     * @param isLong   Direction filter. True iterates patternLongs, false shorts.
     * @param hp       Holding period to apply for this run.
     * @param errorCounter Out-parameter; incremented per backtest exception.
     */
    std::vector<PatternDatedReturns>
    runPerPatternBacktests(bool isLong,
                           unsigned int hp,
                           unsigned long& patternCount,
                           unsigned long& errorCounter);

    const ValidationRequest& mRequest;
    std::ostream&            mOutputStream;
  };

} // namespace palholdinganalysis

#endif // __VALIDATION_ORCHESTRATOR_H