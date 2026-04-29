// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file TrajectoryExtractor.h
 *
 * @brief Replays every candidate pattern over the in-sample period at HP=max,
 *        harvests per-trade MFE/MAE trajectories using the ExcursionTrajectory
 *        capability from the backtesting library, and returns per-direction
 *        trajectory pools.
 *
 * Why per-pattern backtests rather than aggregating into PalMetaStrategy:
 * MetaStrategy's no-pyramiding gate would suppress the vast majority of
 * signals at 7000+ patterns. The trajectory analysis needs every signal,
 * so per-pattern backtests are the only viable extraction path.
 *
 * The extraction is single-threaded. Parallelization across patterns is
 * planned for a later sub-phase.
 */

#ifndef __TRAJECTORY_EXTRACTOR_H
#define __TRAJECTORY_EXTRACTOR_H 1

#include <memory>
#include <ostream>
#include <string>
#include <stdexcept>

#include "TradeTrajectoryRecord.h"
#include "ValidatorConfiguration.h"

namespace palholdinganalysis
{
  /**
   * @class TrajectoryExtractionRequest
   * @brief Inputs to a trajectory extraction run.
   *
   * Constructed once by the caller and passed by const reference to
   * TrajectoryExtractor::extract. Bundling inputs into a single object
   * keeps the extract() signature stable as we add options.
   *
   * Construction validates:
   *   - config is non-null
   *   - maxHoldingPeriod is at least 1
   */
  class TrajectoryExtractionRequest
  {
  public:
    using ConfigPtr = std::shared_ptr<mkc_timeseries::ValidatorConfiguration<Decimal>>;

    TrajectoryExtractionRequest(ConfigPtr config,
                                unsigned int maxHoldingPeriod = 20,
                                unsigned int progressReportEveryN = 100)
      : mConfig(std::move(config)),
        mMaxHoldingPeriod(maxHoldingPeriod),
        mProgressReportEveryN(progressReportEveryN)
    {
      if (!mConfig)
        throw std::invalid_argument(
            "TrajectoryExtractionRequest: config must be non-null");
      if (mMaxHoldingPeriod == 0)
        throw std::invalid_argument(
            "TrajectoryExtractionRequest: maxHoldingPeriod must be >= 1");
    }

    TrajectoryExtractionRequest(const TrajectoryExtractionRequest&)            = default;
    TrajectoryExtractionRequest& operator=(const TrajectoryExtractionRequest&) = default;
    TrajectoryExtractionRequest(TrajectoryExtractionRequest&&)                 = default;
    TrajectoryExtractionRequest& operator=(TrajectoryExtractionRequest&&)      = default;

    const ConfigPtr& getConfig()               const { return mConfig; }
    unsigned int     getMaxHoldingPeriod()     const { return mMaxHoldingPeriod; }
    unsigned int     getProgressReportEveryN() const { return mProgressReportEveryN; }

  private:
    ConfigPtr    mConfig;
    unsigned int mMaxHoldingPeriod;
    unsigned int mProgressReportEveryN;  // 0 to suppress
  };

  /**
   * @class TrajectoryExtractionResult
   * @brief Output of a trajectory extraction run.
   *
   * Two pools (one per direction) plus counters describing the run.
   * Construction is privileged: the result is built up incrementally by
   * the TrajectoryExtractor during processing. External readers see a
   * fully-populated, immutable view.
   *
   * Friend access to TrajectoryExtractor allows the extractor to mutate
   * fields during extraction without exposing setters in the public API.
   */
  class TrajectoryExtractionResult
  {
  public:
    TrajectoryExtractionResult() = default;

    TrajectoryExtractionResult(const TrajectoryExtractionResult&)            = default;
    TrajectoryExtractionResult& operator=(const TrajectoryExtractionResult&) = default;
    TrajectoryExtractionResult(TrajectoryExtractionResult&&)                 = default;
    TrajectoryExtractionResult& operator=(TrajectoryExtractionResult&&)      = default;

    const TrajectoryPool& getLongPool()  const { return mLongPool; }
    const TrajectoryPool& getShortPool() const { return mShortPool; }

    unsigned long getPatternsProcessedLong()  const { return mPatternsProcessedLong; }
    unsigned long getPatternsProcessedShort() const { return mPatternsProcessedShort; }
    unsigned long getPatternsSkippedLong()    const { return mPatternsSkippedLong; }
    unsigned long getPatternsSkippedShort()   const { return mPatternsSkippedShort; }
    unsigned long getBacktestErrorsLong()     const { return mBacktestErrorsLong; }
    unsigned long getBacktestErrorsShort()    const { return mBacktestErrorsShort; }

  private:
    friend class TrajectoryExtractor;

    TrajectoryPool mLongPool;
    TrajectoryPool mShortPool;

    unsigned long mPatternsProcessedLong  = 0;
    unsigned long mPatternsProcessedShort = 0;
    unsigned long mPatternsSkippedLong    = 0;
    unsigned long mPatternsSkippedShort   = 0;
    unsigned long mBacktestErrorsLong     = 0;
    unsigned long mBacktestErrorsShort    = 0;
  };

  /**
   * @class TrajectoryExtractor
   * @brief Runs the extraction loop, producing per-direction trajectory pools.
   *
   * The extractor is constructed with a request and a reference to a
   * progress/warning output stream. The extract() method runs the full
   * loop and returns the populated result. The extractor object itself
   * holds no state between calls; constructing one and immediately calling
   * extract() is the expected usage.
   */
  class TrajectoryExtractor
  {
  public:
    TrajectoryExtractor(const TrajectoryExtractionRequest& request,
                        std::ostream& outputStream)
      : mRequest(request),
        mOutputStream(outputStream)
    {}

    TrajectoryExtractor(const TrajectoryExtractor&)            = delete;
    TrajectoryExtractor& operator=(const TrajectoryExtractor&) = delete;

    /**
     * Run the extraction loop and return the populated result.
     */
    TrajectoryExtractionResult extract();

  private:
    /**
     * Process a single long pattern: build strategy, run backtest,
     * harvest closed positions into the result's long pool. Increments
     * the result's long counters as appropriate.
     */
    void processLongPattern(
        const std::shared_ptr<PriceActionLabPattern>& pattern,
        TrajectoryExtractionResult& result);

    /**
     * Process a single short pattern. Same contract as processLongPattern,
     * but builds a PalShortStrategy and updates the short pool/counters.
     */
    void processShortPattern(
        const std::shared_ptr<PriceActionLabPattern>& pattern,
        TrajectoryExtractionResult& result);

    const TrajectoryExtractionRequest& mRequest;
    std::ostream&                      mOutputStream;
  };

  /**
   * @brief Write a TrajectoryPool to CSV.
   *
   * One row per (pattern, trade, bar) tuple. Columns:
   *   patternHash, isLong, tradeIndex, barNumber, barDateTime,
   *   mfe, mae, terminalPnLPercent, exitBar, exitReason
   *
   * The terminalPnLPercent and exitBar are repeated on every row of a
   * given trade for ease of downstream consumption (a row carries
   * everything needed to identify both the bar's MFE/MAE and the trade's
   * eventual fate).
   *
   * @throws std::runtime_error if csvPath cannot be opened for writing.
   */
  void writeTrajectoryPoolCsv(const TrajectoryPool& pool,
                              const std::string& csvPath);

} // namespace palholdinganalysis

#endif // __TRAJECTORY_EXTRACTOR_H
