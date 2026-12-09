// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "ValidationOrchestrator.h"

#include <sstream>
#include <stdexcept>

#include "PalStrategy.h"
#include "Portfolio.h"
#include "BackTester.h"
#include "BacktesterStrategy.h"
#include "PalAst.h"
#include "TimeFrame.h"
#include "DecimalConstants.h"
#include "number.h"

namespace palholdinganalysis
{
  using mkc_timeseries::PalLongStrategy;
  using mkc_timeseries::PalShortStrategy;
  using mkc_timeseries::PalStrategy;
  using mkc_timeseries::Portfolio;
  using mkc_timeseries::Security;
  using mkc_timeseries::BackTester;
  using mkc_timeseries::BackTesterFactory;
  using mkc_timeseries::StrategyOptions;
  using mkc_timeseries::DateRange;

  namespace
  {
    // ----------------------------------------------------------------
    // Internal helpers (file-local). The same per-pattern backtest
    // pattern as TrajectoryExtractor: fresh portfolio per pattern,
    // strategy clone via clone2(portfolio), backtest via the factory.
    // ----------------------------------------------------------------

    StrategyOptions makeStrategyOptionsWithHp(unsigned int maxHp)
    {
      // (pyramidingEnabled, maxPyramidPositions, maxHoldingPeriod)
      return StrategyOptions(/*pyramiding*/   false,
                             /*maxPyramid*/   1,
                             /*maxHp*/        maxHp);
    }

    std::shared_ptr<Portfolio<Decimal>>
    makeFreshPortfolio(const std::string& strategyName,
                       const std::shared_ptr<Security<Decimal>>& security)
    {
      auto portfolio = std::make_shared<Portfolio<Decimal>>(strategyName + " Portfolio");
      portfolio->addSecurity(security);
      return portfolio;
    }

    std::string makeStrategyName(unsigned long long patternHash, bool isLong)
    {
      std::ostringstream oss;
      oss << (isLong ? "Long_" : "Short_") << patternHash;
      return oss.str();
    }

    /**
     * Run a per-pattern backtest at the given HP and return the
     * resulting backtester. The backtester holds the cloned strategy
     * and its full closed-position history; the caller harvests the
     * dated returns and lets the shared_ptr go out of scope when done.
     */
    std::shared_ptr<BackTester<Decimal>>
    runOnePatternBacktest(const std::shared_ptr<PriceActionLabPattern>& pattern,
                          const std::shared_ptr<Security<Decimal>>& security,
                          const DateRange& oosDates,
                          mkc_timeseries::TimeFrame::Duration timeFrame,
                          unsigned int hp,
                          bool isLong)
    {
      const std::string strategyName = makeStrategyName(pattern->hashCode(), isLong);

      auto portfolio = makeFreshPortfolio(strategyName, security);
      StrategyOptions opts = makeStrategyOptionsWithHp(hp);

      std::shared_ptr<PalStrategy<Decimal>> strategy;
      if (isLong)
        strategy = std::make_shared<PalLongStrategy<Decimal>>(
            strategyName, pattern, portfolio, opts);
      else
        strategy = std::make_shared<PalShortStrategy<Decimal>>(
            strategyName, pattern, portfolio, opts);

      auto clonedStrategy = strategy->clone2(portfolio);

      // We need the cloned strategy alive as long as the backtester is
      // referenced (the backtester's internal strategy list holds it).
      // BackTesterFactory::backTestStrategy preserves this lifetime.
      return BackTesterFactory<Decimal>::backTestStrategy(
          clonedStrategy, timeFrame, oosDates);
    }

    /**
     * Harvest the per-pattern dated returns from a completed backtest, net
     * of the cost model. This delegates to
     * BackTester::getAllHighResNetReturnsWithDates which returns one
     * (date, return) pair per in-position bar.
     *
     * The returned vector may be empty for patterns that produced no
     * trades over the OOS period.
     */
    PatternDatedReturns harvestDatedReturns(
        const std::shared_ptr<BackTester<Decimal>>& backtester,
        const mkc_timeseries::TradeCostModel<Decimal>& costModel)
    {
      // BackTester exposes the cloned strategy via its strategy list.
      // We use the first (and only) strategy because we built the
      // backtester with exactly one PalLongStrategy or PalShortStrategy.
      // getAllHighResNetReturnsWithDates takes a raw BacktesterStrategy*
      // (the StrategyPtr typedef), so we extract via .get().
      if (backtester->getNumStrategies() == 0)
        return {};

      auto stratIt = backtester->beginStrategies();
      const auto& strategyShared = *stratIt;
      return backtester->getAllHighResNetReturnsWithDates(strategyShared.get(), costModel);
    }

  } // anonymous namespace


  // ------------------------------------------------------------------
  // ValidationOrchestrator
  // ------------------------------------------------------------------

  std::vector<PatternDatedReturns>
  ValidationOrchestrator::runPerPatternBacktests(
      bool isLong,
      unsigned int hp,
      unsigned long& patternCount,
      unsigned long& errorCounter)
  {
    auto config       = mRequest.getConfig();
    auto security     = config->getSecurity();
    auto patternSystem = config->getPricePatterns();
    auto oosDates     = config->getOosDateRange();
    auto timeFrame    = security->getTimeSeries()->getTimeFrame();

    std::vector<PatternDatedReturns> result;

    auto begin = isLong ? patternSystem->patternLongsBegin()
                        : patternSystem->patternShortsBegin();
    auto end   = isLong ? patternSystem->patternLongsEnd()
                        : patternSystem->patternShortsEnd();

    const unsigned long total =
        isLong ? patternSystem->getNumLongPatterns()
               : patternSystem->getNumShortPatterns();
    result.reserve(total);

    unsigned long processed = 0;
    for (auto it = begin; it != end; ++it)
    {
      const auto& pattern = it->second;
      if (!pattern) continue;

      try
      {
        auto backtester = runOnePatternBacktest(
            pattern, security, oosDates, timeFrame, hp, isLong);
        result.push_back(harvestDatedReturns(backtester, *mRequest.getCostModel()));
        ++patternCount;
      }
      catch (const std::exception& e)
      {
        ++errorCounter;
        mOutputStream << "Warning: backtest failed for "
                      << (isLong ? "long" : "short") << " pattern "
                      << pattern->hashCode() << " (HP=" << hp << "): "
                      << e.what() << "\n";
      }

      ++processed;
      const unsigned int reportEvery = mRequest.getProgressReportEveryN();
      if (reportEvery > 0 && processed % reportEvery == 0)
      {
        mOutputStream << "    [" << processed << "/" << total << "] "
                      << (isLong ? "long" : "short")
                      << " patterns processed at HP=" << hp << "\n";
      }
    }

    return result;
  }

  ValidationResult ValidationOrchestrator::run()
  {
    ValidationResult result;

    auto config       = mRequest.getConfig();
    auto patternSystem = config->getPricePatterns();
    auto oosDates     = config->getOosDateRange();

    const unsigned long numLong  = patternSystem->getNumLongPatterns();
    const unsigned long numShort = patternSystem->getNumShortPatterns();

    mOutputStream << "OOS validation\n";
    mOutputStream << "  Patterns: " << numLong << " long, " << numShort << " short\n";
    mOutputStream << "  OOS period: " << oosDates.getFirstDateTime()
                  << " to " << oosDates.getLastDateTime() << "\n";
    mOutputStream << "  Baseline HP: " << mRequest.getBaselineHoldingPeriod() << "\n";
    mOutputStream << "  Candidate HP (long):  " << mRequest.getCandidateLongHoldingPeriod()  << "\n";
    mOutputStream << "  Candidate HP (short): " << mRequest.getCandidateShortHoldingPeriod() << "\n";

    // ---- Long direction ----
    mOutputStream << "\n  Long: baseline backtests (HP=" << mRequest.getBaselineHoldingPeriod() << ")...\n";
    unsigned long longBaselineCount = 0;
    auto longBaselineReturns = runPerPatternBacktests(
        /*isLong*/ true,
        mRequest.getBaselineHoldingPeriod(),
        longBaselineCount,
        result.mLongBacktestErrors);

    mOutputStream << "  Long: candidate backtests (HP=" << mRequest.getCandidateLongHoldingPeriod() << ")...\n";
    unsigned long longCandidateCount = 0;
    auto longCandidateReturns = runPerPatternBacktests(
        /*isLong*/ true,
        mRequest.getCandidateLongHoldingPeriod(),
        longCandidateCount,
        result.mLongBacktestErrors);

    // patternsProcessed is the larger of the two (they should be equal
    // unless backtests failed for some patterns at one HP only).
    result.mLongPatternsProcessed = std::max(longBaselineCount, longCandidateCount);

    mOutputStream << "  Long: composing daily metastrategy series...\n";
    DailyMetastrategySeries longBaselineSeries =
        MetastrategyComposer(std::move(longBaselineReturns)).compose();
    DailyMetastrategySeries longCandidateSeries =
        MetastrategyComposer(std::move(longCandidateReturns)).compose();
    result.mLongPairedSeries = pairSeries(longBaselineSeries, longCandidateSeries);
    mOutputStream << "    Long paired series: " << result.mLongPairedSeries.size() << " days\n";

    // ---- Short direction ----
    mOutputStream << "\n  Short: baseline backtests (HP=" << mRequest.getBaselineHoldingPeriod() << ")...\n";
    unsigned long shortBaselineCount = 0;
    auto shortBaselineReturns = runPerPatternBacktests(
        /*isLong*/ false,
        mRequest.getBaselineHoldingPeriod(),
        shortBaselineCount,
        result.mShortBacktestErrors);

    mOutputStream << "  Short: candidate backtests (HP=" << mRequest.getCandidateShortHoldingPeriod() << ")...\n";
    unsigned long shortCandidateCount = 0;
    auto shortCandidateReturns = runPerPatternBacktests(
        /*isLong*/ false,
        mRequest.getCandidateShortHoldingPeriod(),
        shortCandidateCount,
        result.mShortBacktestErrors);

    result.mShortPatternsProcessed = std::max(shortBaselineCount, shortCandidateCount);

    mOutputStream << "  Short: composing daily metastrategy series...\n";
    DailyMetastrategySeries shortBaselineSeries =
        MetastrategyComposer(std::move(shortBaselineReturns)).compose();
    DailyMetastrategySeries shortCandidateSeries =
        MetastrategyComposer(std::move(shortCandidateReturns)).compose();
    result.mShortPairedSeries = pairSeries(shortBaselineSeries, shortCandidateSeries);
    mOutputStream << "    Short paired series: " << result.mShortPairedSeries.size() << " days\n";

    mOutputStream << "\n  OOS validation complete.\n";
    return result;
  }

} // namespace palholdinganalysis
