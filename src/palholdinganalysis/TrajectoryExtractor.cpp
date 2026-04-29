// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "TrajectoryExtractor.h"
#include "TradeClassification.h"

#include <fstream>
#include <stdexcept>
#include <iomanip>
#include <sstream>
#include <utility>

#include "PalStrategy.h"
#include "Portfolio.h"
#include "BackTester.h"
#include "BacktesterStrategy.h"
#include "TradingPosition.h"
#include "ExcursionTrajectory.h"
#include "ClosedPositionHistory.h"
#include "PalAst.h"
#include "DecimalConstants.h"
#include "number.h"
#include "TimeFrame.h"

namespace palholdinganalysis
{
  using mkc_timeseries::PalLongStrategy;
  using mkc_timeseries::PalShortStrategy;
  using mkc_timeseries::PalStrategy;
  using mkc_timeseries::Portfolio;
  using mkc_timeseries::Security;
  using mkc_timeseries::BackTester;
  using mkc_timeseries::BackTesterFactory;
  using mkc_timeseries::TradingPosition;
  using mkc_timeseries::ExcursionTrajectory;
  using mkc_timeseries::ExcursionTrajectoryPoint;
  using mkc_timeseries::ClosedPositionHistory;
  using mkc_timeseries::StrategyOptions;
  using mkc_timeseries::DecimalConstants;
  using mkc_timeseries::DateRange;

  namespace
  {
    // ----------------------------------------------------------------------
    // Internal helpers (file-local, not testable as pure functions —
    // the testable pure helpers live in TradeClassification.h)
    // ----------------------------------------------------------------------

    /**
     * Build a StrategyOptions configured for the unconstrained-replay HP.
     *
     * StrategyOptions constructor signature (from BacktesterStrategy.h):
     *   StrategyOptions(bool pyramidingEnabled,
     *                   unsigned int maxPyramidPositions,
     *                   unsigned int maxHoldingPeriod)
     *
     * Pyramiding is disabled so maxPyramidPositions is functionally
     * irrelevant; we pass 1 as a placeholder.
     */
    StrategyOptions makeStrategyOptionsWithHp(unsigned int maxHp)
    {
      return StrategyOptions(/* pyramidingEnabled */    false,
                             /* maxPyramidPositions */  1,
                             /* maxHoldingPeriod */     maxHp);
    }

    /**
     * Build a fresh portfolio for a single per-pattern backtest, per the
     * BacktestingStage convention: name it after the strategy, add the
     * single base security to it.
     */
    std::shared_ptr<Portfolio<Decimal>>
    makeFreshPortfolio(const std::string& strategyName,
                       const std::shared_ptr<Security<Decimal>>& security)
    {
      auto portfolio = std::make_shared<Portfolio<Decimal>>(strategyName + " Portfolio");
      portfolio->addSecurity(security);
      return portfolio;
    }

    /**
     * Build a stable strategy name from a pattern hash and direction.
     */
    std::string makeStrategyName(unsigned long long patternHash, bool isLong)
    {
      std::ostringstream nameBuilder;
      nameBuilder << (isLong ? "Long_" : "Short_") << patternHash;
      return nameBuilder.str();
    }

    /**
     * Run a per-pattern backtest and return the resulting backtester.
     * The returned backtester holds the cloned strategy and its closed
     * position history; lifetime ends with the returned shared_ptr.
     */
    std::shared_ptr<BackTester<Decimal>>
    runOnePatternBacktest(const std::shared_ptr<PriceActionLabPattern>& pattern,
                          const std::shared_ptr<Security<Decimal>>& security,
                          const DateRange& isDates,
                          mkc_timeseries::TimeFrame::Duration timeFrame,
                          unsigned int maxHp,
                          bool isLong)
    {
      const std::string strategyName = makeStrategyName(pattern->hashCode(), isLong);

      auto portfolio = makeFreshPortfolio(strategyName, security);
      StrategyOptions opts = makeStrategyOptionsWithHp(maxHp);

      std::shared_ptr<PalStrategy<Decimal>> strategy;
      if (isLong)
        strategy = std::make_shared<PalLongStrategy<Decimal>>(
            strategyName, pattern, portfolio, opts);
      else
        strategy = std::make_shared<PalShortStrategy<Decimal>>(
            strategyName, pattern, portfolio, opts);

      // The clone2(portfolio) convention from BacktestingStage. The cloned
      // strategy is what runs in the backtest.
      auto clonedStrategy = strategy->clone2(portfolio);

      // BackTesterFactory always returns a fresh BackTester. This is the
      // only valid usage pattern (a BackTester cannot be reused).
      return BackTesterFactory<Decimal>::backTestStrategy(
          clonedStrategy, timeFrame, isDates);
    }

    /**
     * Build a single TradeTrajectoryRecord from a closed TradingPosition.
     *
     * Constructs the trajectory eagerly via Phase 1's ExcursionTrajectory,
     * computes terminal P&L via the pure helper from TradeClassification.h,
     * and classifies exit reason similarly. Returns a fully-populated
     * record; throws if the position has no bar history (which should
     * not occur for a closed position constructed via the normal API).
     */
    TradeTrajectoryRecord buildRecordFromPosition(
        const TradingPosition<Decimal>& position,
        const std::string& patternHashStr,
        bool isLong,
        const Decimal& profitTargetFraction,
        const Decimal& stopLossFraction)
    {
      ExcursionTrajectory<Decimal> trajectory(position);

      // Copy the trajectory's points into a vector for the record. The
      // trajectory class itself doesn't expose its internal vector; we
      // rebuild via iteration. Trajectories are short (typically <= 20
      // entries), so the copy is trivial.
      std::vector<ExcursionTrajectoryPoint<Decimal>> points;
      points.reserve(trajectory.size());
      for (const auto& point : trajectory)
        points.push_back(point);

      const Decimal terminalPnL = computeTerminalPnLPercentFromPrices(
          position.getEntryPrice(),
          position.getExitPrice(),
          isLong);

      const ExitReason exitReason = classifyExitReasonFromPrices(
          position.getEntryPrice(),
          position.getExitPrice(),
          profitTargetFraction,
          stopLossFraction,
          isLong);

      return TradeTrajectoryRecord(
          patternHashStr,
          isLong,
          std::move(points),
          terminalPnL,
          static_cast<unsigned int>(trajectory.size()),
          exitReason);
    }

  } // anonymous namespace


  // ----------------------------------------------------------------------
  // TrajectoryExtractor
  // ----------------------------------------------------------------------

  void TrajectoryExtractor::processLongPattern(
      const std::shared_ptr<PriceActionLabPattern>& pattern,
      TrajectoryExtractionResult& result)
  {
    if (!pattern) return;

    auto security  = mRequest.getConfig()->getSecurity();
    auto isDates   = mRequest.getConfig()->getInsampleDateRange();
    auto timeFrame = security->getTimeSeries()->getTimeFrame();
    const std::string patternHashStr = std::to_string(pattern->hashCode());

    const size_t poolSizeBefore = result.mLongPool.size();

    try
    {
      auto backtester = runOnePatternBacktest(
          pattern, security, isDates, timeFrame,
          mRequest.getMaxHoldingPeriod(), /* isLong */ true);

      const ClosedPositionHistory<Decimal>& history = backtester->getClosedPositionHistory();

      for (auto it = history.beginTradingPositions();
           it != history.endTradingPositions(); ++it)
      {
        const auto& positionPtr = it->second;
        if (!positionPtr) continue;
        if (positionPtr->getNumBarsInPosition() == 0) continue;

        result.mLongPool.appendRecord(
            buildRecordFromPosition(*positionPtr, patternHashStr,
                                    /* isLong */ true,
                                    pattern->getProfitTargetAsDecimal(),
                                    pattern->getStopLossAsDecimal()));
      }

      ++result.mPatternsProcessedLong;
      if (result.mLongPool.size() == poolSizeBefore)
        ++result.mPatternsSkippedLong;
    }
    catch (const std::exception& e)
    {
      ++result.mBacktestErrorsLong;
      mOutputStream << "Warning: backtest failed for long pattern "
                    << pattern->hashCode() << ": " << e.what() << "\n";
    }
  }

  void TrajectoryExtractor::processShortPattern(
      const std::shared_ptr<PriceActionLabPattern>& pattern,
      TrajectoryExtractionResult& result)
  {
    if (!pattern) return;

    auto security  = mRequest.getConfig()->getSecurity();
    auto isDates   = mRequest.getConfig()->getInsampleDateRange();
    auto timeFrame = security->getTimeSeries()->getTimeFrame();
    const std::string patternHashStr = std::to_string(pattern->hashCode());

    const size_t poolSizeBefore = result.mShortPool.size();

    try
    {
      auto backtester = runOnePatternBacktest(
          pattern, security, isDates, timeFrame,
          mRequest.getMaxHoldingPeriod(), /* isLong */ false);

      const ClosedPositionHistory<Decimal>& history = backtester->getClosedPositionHistory();

      for (auto it = history.beginTradingPositions();
           it != history.endTradingPositions(); ++it)
      {
        const auto& positionPtr = it->second;
        if (!positionPtr) continue;
        if (positionPtr->getNumBarsInPosition() == 0) continue;

        result.mShortPool.appendRecord(
            buildRecordFromPosition(*positionPtr, patternHashStr,
                                    /* isLong */ false,
                                    pattern->getProfitTargetAsDecimal(),
                                    pattern->getStopLossAsDecimal()));
      }

      ++result.mPatternsProcessedShort;
      if (result.mShortPool.size() == poolSizeBefore)
        ++result.mPatternsSkippedShort;
    }
    catch (const std::exception& e)
    {
      ++result.mBacktestErrorsShort;
      mOutputStream << "Warning: backtest failed for short pattern "
                    << pattern->hashCode() << ": " << e.what() << "\n";
    }
  }

  TrajectoryExtractionResult TrajectoryExtractor::extract()
  {
    TrajectoryExtractionResult result;

    auto config        = mRequest.getConfig();
    auto patternSystem = config->getPricePatterns();
    auto isDates       = config->getInsampleDateRange();

    const unsigned long numLong  = patternSystem->getNumLongPatterns();
    const unsigned long numShort = patternSystem->getNumShortPatterns();

    mOutputStream << "Trajectory extraction\n";
    mOutputStream << "  Patterns: " << numLong << " long, " << numShort << " short\n";
    mOutputStream << "  IS period: " << isDates.getFirstDateTime()
                  << " to " << isDates.getLastDateTime() << "\n";
    mOutputStream << "  Max holding period: " << mRequest.getMaxHoldingPeriod() << " bars\n";

    // Conservatively reserve based on a typical trades-per-pattern estimate.
    // ~30 trades/pattern on IS is typical; this avoids a rapid-growth
    // realloc storm during the loop.
    result.mLongPool.reserveCapacity(numLong * 30);
    result.mShortPool.reserveCapacity(numShort * 30);

    // Long patterns
    mOutputStream << "\n  Processing long patterns...\n";
    unsigned long longCount = 0;
    for (auto it = patternSystem->patternLongsBegin();
         it != patternSystem->patternLongsEnd(); ++it)
    {
      processLongPattern(it->second, result);
      ++longCount;

      const unsigned int reportEvery = mRequest.getProgressReportEveryN();
      if (reportEvery > 0 && longCount % reportEvery == 0)
      {
        mOutputStream << "    [" << longCount << "/" << numLong << "] long patterns processed, "
                      << result.mLongPool.size() << " trajectories\n";
      }
    }

    // Short patterns
    mOutputStream << "\n  Processing short patterns...\n";
    unsigned long shortCount = 0;
    for (auto it = patternSystem->patternShortsBegin();
         it != patternSystem->patternShortsEnd(); ++it)
    {
      processShortPattern(it->second, result);
      ++shortCount;

      const unsigned int reportEvery = mRequest.getProgressReportEveryN();
      if (reportEvery > 0 && shortCount % reportEvery == 0)
      {
        mOutputStream << "    [" << shortCount << "/" << numShort << "] short patterns processed, "
                      << result.mShortPool.size() << " trajectories\n";
      }
    }

    mOutputStream << "\n  Extraction complete:\n";
    mOutputStream << "    Long  — " << result.mPatternsProcessedLong << " processed, "
                  << result.mPatternsSkippedLong << " produced no trades, "
                  << result.mBacktestErrorsLong << " errors, "
                  << result.mLongPool.size() << " trajectory records\n";
    mOutputStream << "    Short — " << result.mPatternsProcessedShort << " processed, "
                  << result.mPatternsSkippedShort << " produced no trades, "
                  << result.mBacktestErrorsShort << " errors, "
                  << result.mShortPool.size() << " trajectory records\n";

    return result;
  }


  // ----------------------------------------------------------------------
  // CSV writer
  // ----------------------------------------------------------------------

  void writeTrajectoryPoolCsv(const TrajectoryPool& pool, const std::string& csvPath)
  {
    std::ofstream out(csvPath);
    if (!out)
      throw std::runtime_error("writeTrajectoryPoolCsv: cannot open " + csvPath);

    // Header
    out << "patternHash,isLong,tradeIndex,barNumber,barDateTime,"
           "mfe,mae,terminalPnLPercent,exitBar,exitReason\n";

    out << std::fixed << std::setprecision(8);

    unsigned long tradeIndex = 0;
    for (const auto& record : pool)
    {
      ++tradeIndex;  // 1-based for human readability
      const std::string exitReasonStr = toString(record.getExitReason());

      for (const auto& point : record.getTrajectory())
      {
        out << record.getPatternHash() << ','
            << (record.isLong() ? 1 : 0) << ','
            << tradeIndex << ','
            << point.getBarNumber() << ','
            << boost::posix_time::to_iso_string(point.getBarDateTime()) << ','
            << num::to_double(point.getMfe()) << ','
            << num::to_double(point.getMae()) << ','
            << num::to_double(record.getTerminalPnLPercent()) << ','
            << record.getExitBar() << ','
            << exitReasonStr << '\n';
      }
    }
  }

} // namespace palholdinganalysis
