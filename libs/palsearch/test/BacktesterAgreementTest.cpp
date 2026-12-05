// BacktesterAgreementTest.cpp - acceptance test 10 (DESIGN.md 6, 8.6, F11).
//
// Every pattern the search discovers is run through the existing libs/backtesting backtester
// (PalStrategy, unchanged) on the same in-sample data, target and stop. Trades, win % and CL must
// equal the search's values exactly.
//
// The search runs as in production: delay blocking SignalBar (the backtester's rule) and each
// trade's target and stop rounded to the security's execution tick (ExitPriceRounding, the
// backtester's rounding). The backtester is configured as the search simulates (DESIGN.md 3.6):
// one position at a time (no pyramiding), no maximum holding period, and stop and target active
// from the entry bar (same-day exits). Neither models commissions or slippage.
//
// PAL's rule (PalFormationBar, unrounded prices) is not part of this test: it is checked against
// PAL's exports and the Python reference (acceptance tests 2, 6, 7); the backtester does not
// implement it.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "AstBuilder.h"
#include "BackTester.h"
#include "ConditionPattern.h"
#include "DelayBlockingRule.h"
#include "PalPercent.h"
#include "PalStrategy.h"
#include "PatternSearchEngine.h"
#include "Portfolio.h"
#include "Security.h"
#include "TemplateCatalog.h"
#include "TimeSeriesCsvReader.h"

using namespace mkc_palsearch;
using Num = num::DefaultNumber;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;

  struct Market
  {
    std::string symbol, dataFile;
    std::string longTarget, longStop, shortTarget, shortStop;
    std::uint32_t minTrades;
  };

  const Market kDIA{"DIA", "DIA_IS.txt", "1.08202", "1.394308", "1.197429", "1.211169", 9};
  const Market kUNG{"UNG", "UNG_IS.txt", "2.9257312", "3.323406", "2.9244484", "3.4026765", 10};

  std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> loadSeries(const Market& m)
  {
    mkc_timeseries::PALFormatCsvReader<Num> reader(kFixtureDir + "/" + m.dataFile);
    reader.readFile();
    return reader.getTimeSeries();
  }

  SideParameters sideParameters(const Market& m, Side side)
  {
    SideParameters p;
    p.targetPercent = Num(side == Side::Long ? m.longTarget : m.shortTarget);
    p.stopPercent = Num(side == Side::Long ? m.longStop : m.shortStop);
    p.minProfitabilityPercent =
      100.0 * 2.0 / (2.0 + num::to_double(p.targetPercent) / num::to_double(p.stopPercent));
    return p;
  }

  /// The production search for one side of a market (window 500 keeps the run time down; the
  /// window does not change how a pattern is simulated).
  SideSearchResult search(const Market& m, Side side, const PriceMatrix& prices)
  {
    static const TemplateCatalog catalog = TemplateCatalog::loadFromFile(kCatalogFile);
    SearchConfiguration config;
    config.sourceFile = m.dataFile;
    (side == Side::Long ? config.longSide : config.shortSide) = sideParameters(m, side);
    config.minTrades = m.minTrades;
    config.maxDelay = 5;
    config.candidateWindowBars = 500;
    config.delayBlockingRule = DelayBlockingRule::SignalBar;
    config.exitTickSymbol = m.symbol;
    return PatternSearchEngine(prices, catalog, config).searchSide(side);
  }

  /// The backtester run for one pattern, configured as the search simulates.
  std::shared_ptr<mkc_timeseries::BackTester<Num>>
  backtest(const std::shared_ptr<PriceActionLabPattern>& pattern,
           const std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>>& series,
           const std::string& symbol)
  {
    using namespace mkc_timeseries;
    auto security = std::make_shared<EquitySecurity<Num>>(symbol, symbol, series);
    auto portfolio = std::make_shared<Portfolio<Num>>("Test 10");
    portfolio->addSecurity(security);
    const StrategyOptions options(false, 0, 0);   // one position, no maximum holding period
    auto strategy = makePalStrategy<Num>("Test 10", pattern, portfolio, options, /*sameDayExits*/ true);
    const DateRange range(series->getFirstDateTime(), series->getLastDateTime());
    return BackTesterFactory<Num>::backTestStrategy(strategy, TimeFrame::DAILY, range);
  }

  struct BacktestStatistics
  {
    std::uint32_t trades = 0, wins = 0, maxConsecutiveLosses = 0;
  };

  BacktestStatistics statistics(const mkc_timeseries::BackTester<Num>& backtester)
  {
    const auto& history = (*backtester.beginStrategies())->getStrategyBroker().getClosedPositionHistory();
    BacktestStatistics s;
    std::uint32_t lossRun = 0;
    for (auto it = history.beginTradingPositions(); it != history.endTradingPositions(); ++it)
      {
        ++s.trades;
        if (it->second->isWinningPosition())
          {
            ++s.wins;
            lossRun = 0;
          }
        else
          s.maxConsecutiveLosses = std::max(s.maxConsecutiveLosses, ++lossRun);
      }
    return s;
  }

  struct Mismatch
  {
    std::size_t patternNumber;
    std::uint32_t delay;
    std::uint32_t searchTrades, searchWinHundredths, searchCL;
    BacktestStatistics backtest;
  };

  void checkAgreement(const Market& m, Side side)
  {
    const auto series = loadSeries(m);
    const PriceMatrix prices = PriceMatrix::fromTimeSeries(*series);
    const SideSearchResult result = search(m, side, prices);

    const AstBuilder builder;
    std::vector<std::shared_ptr<PriceActionLabPattern>> asts;
    asts.reserve(result.patterns.size());
    for (const auto& p : result.patterns)
      asts.push_back(builder.build(p));

    // Each pattern has its own portfolio, strategy and backtester.
    std::vector<Mismatch> mismatches;
    std::mutex mutex;
    std::atomic<std::size_t> next{0};
    const unsigned numThreads = std::max(1u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> workers;
    for (unsigned w = 0; w < numThreads; ++w)
      workers.emplace_back([&] {
        for (std::size_t i = next++; i < asts.size(); i = next++)
          {
            const DiscoveredPattern& p = result.patterns[i];
            const BacktestStatistics b = statistics(*backtest(asts[i], series, m.symbol));
            if (b.trades != p.trades || palWinPercentHundredths(b.wins, b.trades) != p.winPercentHundredths ||
                b.maxConsecutiveLosses != p.maxConsecutiveLosses)
              {
                std::lock_guard<std::mutex> lock(mutex);
                mismatches.push_back({i, p.delay(), p.trades, p.winPercentHundredths,
                                      p.maxConsecutiveLosses, b});
              }
          }
      });
    for (auto& t : workers)
      t.join();
    std::sort(mismatches.begin(), mismatches.end(),
              [](const Mismatch& a, const Mismatch& b) { return a.patternNumber < b.patternNumber; });

    std::ostringstream report;
    report << m.symbol << (side == Side::Long ? " long" : " short") << ": " << result.patterns.size()
           << " patterns, " << mismatches.size() << " differ";
    for (const auto& x : mismatches)
      report << "\n  pattern " << x.patternNumber << " delay " << x.delay << ": search "
             << x.searchTrades << " trades, " << x.searchWinHundredths << "/100 %, CL " << x.searchCL
             << "; backtester " << x.backtest.trades << " trades, "
             << palWinPercentHundredths(x.backtest.wins, x.backtest.trades) << "/100 %, CL "
             << x.backtest.maxConsecutiveLosses;
    INFO(report.str());
    CHECK(result.patterns.size() > 0);
    CHECK(mismatches.empty());
  }
}

TEST_CASE("Acceptance test 10: the backtester agrees with the search", "[fixture][backtester][test10]")
{
  for (const Market* m : {&kDIA, &kUNG})
    for (const Side side : {Side::Long, Side::Short})
      {
        DYNAMIC_SECTION(m->symbol << (side == Side::Long ? " long" : " short"))
          {
            checkAgreement(*m, side);
          }
      }
}

// Diagnostic (hidden): one pattern's trades from the search and from the backtester.
// PALSEARCH_TEST10_PATTERN=<n> [PALSEARCH_TEST10_MARKET=UNG] [PALSEARCH_TEST10_SIDE=short]
TEST_CASE("Test 10 diagnostic: one pattern's trades", "[.][test10debug]")
{
  const char* env = std::getenv("PALSEARCH_TEST10_PATTERN");
  REQUIRE(env != nullptr);
  const char* market = std::getenv("PALSEARCH_TEST10_MARKET");
  const char* sideName = std::getenv("PALSEARCH_TEST10_SIDE");
  const Market& m = (market && std::string(market) == "UNG") ? kUNG : kDIA;
  const Side side = (sideName && std::string(sideName) == "short") ? Side::Short : Side::Long;

  const auto series = loadSeries(m);
  const PriceMatrix prices = PriceMatrix::fromTimeSeries(*series);
  const SideSearchResult result = search(m, side, prices);
  const DiscoveredPattern& p = result.patterns.at(std::stoul(env));
  const SideParameters params = sideParameters(m, side);

  const OutcomeTable table(prices, side, params.targetPercent, params.stopPercent, ExitPriceRounding(m.symbol));
  const auto ast = AstBuilder().build(p);
  std::size_t busy = 0;
  for (auto f : ConditionPattern::fromAst(*ast).formationBars(prices))
    {
      const std::size_t t = f + p.delay();
      if (t >= table.size() || t < busy)
        continue;
      if (table.outcome(t) == TradeOutcome::Unresolved)
        {
          WARN("search: signal " << prices.timestamp(t).date() << " UNRESOLVED");
          break;
        }
      WARN("search: " << (table.outcome(t) == TradeOutcome::Win ? "WIN  " : "LOSS ")
           << prices.timestamp(t).date() << " exit " << prices.timestamp(table.exitBar(t)).date());
      busy = table.exitBar(t);
    }

  const auto bt = backtest(ast, series, m.symbol);
  const auto& h = (*bt->beginStrategies())->getStrategyBroker().getClosedPositionHistory();
  for (auto it = h.beginTradingPositions(); it != h.endTradingPositions(); ++it)
    WARN("bt: " << (it->second->isWinningPosition() ? "WIN  " : "LOSS ") << it->second->getEntryPrice()
         << " -> " << it->second->getExitPrice() << " " << it->second->getExitDateTime().date());
}
