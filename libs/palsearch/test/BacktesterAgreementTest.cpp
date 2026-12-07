// BacktesterAgreementTest.cpp - acceptance test 10 (DESIGN.md 6, 8.6, F11).
//
// Every pattern the search discovers is run through the existing libs/backtesting backtester
// (PalStrategy, unchanged) on the same in-sample data, target and stop. Trades, win % and CL must
// equal the search's values exactly.
//
// The search runs with the production trading rules: delay blocking SignalBar (the backtester's
// rule) and each trade's target and stop rounded to the security's execution tick
// (ExitPriceRounding, the backtester's rounding). The exit rules are a grid, each configured the
// same way in both (palvalidator's "same day exits" and "max holding period" answers):
//   same-day exits yes / no  x  maximum holding period none / 8 and 8 / 5 long and 12 short
// for DIA and UNG, long and short. The default run checks PAL's exit rules and the production
// defaults; the other four combinations are hidden (tag [test10grid]), and "[test10]" runs all six.
// The backtester trades one position at a time (no pyramiding).
// Neither models commissions or slippage.
//
// PAL's rules (PalFormationBar, unrounded prices) are not part of this test: they are checked
// against PAL's exports and the Python reference (acceptance tests 2, 6, 7); the backtester does
// not implement them.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <initializer_list>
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
#include "ParallelExecutors.h"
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

  /// Threads for the search and for the backtests (more only adds contention).
  constexpr unsigned kThreads = 8;

  struct Market
  {
    std::string symbol, dataFile;
    std::string longTarget, longStop, shortTarget, shortStop;
    std::uint32_t minTrades;
  };

  const Market kDIA{"DIA", "DIA_IS.txt", "1.08202", "1.394308", "1.197429", "1.211169", 9};
  const Market kUNG{"UNG", "UNG_IS.txt", "2.9257312", "3.323406", "2.9244484", "3.4026765", 10};

  /// One exit configuration of the grid.
  struct Exits
  {
    bool sameDayExits;
    std::uint32_t holdLong, holdShort;   // 0 = none

    std::string name() const
    {
      std::ostringstream s;
      s << "same-day exits " << (sameDayExits ? "yes" : "no") << ", max hold ";
      if (holdLong == 0 && holdShort == 0)
        s << "none";
      else
        s << holdLong << "/" << holdShort;
      return s.str();
    }
  };

  const Exits kGrid[] = {{true, 0, 0}, {true, 8, 8}, {true, 5, 12},
                         {false, 0, 0}, {false, 8, 8}, {false, 5, 12}};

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

  SearchConfiguration searchConfiguration(const Market& m, Side side, const Exits& exits)
  {
    SearchConfiguration config;
    config.sourceFile = m.dataFile;
    (side == Side::Long ? config.longSide : config.shortSide) = sideParameters(m, side);
    config.minTrades = m.minTrades;
    config.maxDelay = 5;
    config.candidateWindowBars = 500;   // keeps the run time down; does not change a simulation
    config.delayBlockingRule = DelayBlockingRule::SignalBar;
    config.exitTickSymbol = m.symbol;
    config.sameDayExits = exits.sameDayExits;
    config.maxHoldingPeriodLong = exits.holdLong;
    config.maxHoldingPeriodShort = exits.holdShort;
    return config;
  }

  /// The production search for one side of a market.
  SideSearchResult search(const Market& m, Side side, const Exits& exits, const PriceMatrix& prices)
  {
    static const TemplateCatalog catalog = TemplateCatalog::loadFromFile(kCatalogFile);
    concurrency::ThreadPoolExecutor<kThreads> pool;
    return PatternSearchEngine(prices, catalog, searchConfiguration(m, side, exits)).searchSide(side, &pool);
  }

  /// The backtester run for one pattern, configured as the search simulates.
  std::shared_ptr<mkc_timeseries::BackTester<Num>>
  backtest(const std::shared_ptr<PriceActionLabPattern>& pattern,
           const std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>>& series,
           const std::string& symbol, const Exits& exits)
  {
    using namespace mkc_timeseries;
    auto security = std::make_shared<EquitySecurity<Num>>(symbol, symbol, series);
    auto portfolio = std::make_shared<Portfolio<Num>>("Test 10");
    portfolio->addSecurity(security);
    const StrategyOptions options(false, 0, exits.holdLong, exits.holdShort);   // one position
    auto strategy = makePalStrategy<Num>("Test 10", pattern, portfolio, options, exits.sameDayExits);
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

  struct AgreementResult
  {
    std::size_t patterns = 0, timeExits = 0;
    std::vector<Mismatch> mismatches;
  };

  AgreementResult agreement(const Market& m, Side side, const Exits& exits)
  {
    const auto series = loadSeries(m);
    const PriceMatrix prices = PriceMatrix::fromTimeSeries(*series);
    const SideSearchResult result = search(m, side, exits, prices);

    const AstBuilder builder;
    std::vector<std::shared_ptr<PriceActionLabPattern>> asts;
    asts.reserve(result.patterns.size());
    for (const auto& p : result.patterns)
      asts.push_back(builder.build(p));

    // Each pattern has its own portfolio, strategy and backtester.
    AgreementResult out;
    out.patterns = result.patterns.size();
    for (const auto& p : result.patterns)
      out.timeExits += p.timeExits;
    std::mutex mutex;
    std::atomic<std::size_t> next{0};
    std::vector<std::thread> workers;
    for (unsigned w = 0; w < kThreads; ++w)
      workers.emplace_back([&] {
        for (std::size_t i = next++; i < asts.size(); i = next++)
          {
            const DiscoveredPattern& p = result.patterns[i];
            const BacktestStatistics b = statistics(*backtest(asts[i], series, m.symbol, exits));
            if (b.trades != p.trades || palWinPercentHundredths(b.wins, b.trades) != p.winPercentHundredths ||
                b.maxConsecutiveLosses != p.maxConsecutiveLosses)
              {
                std::lock_guard<std::mutex> lock(mutex);
                out.mismatches.push_back({i, p.delay(), p.trades, p.winPercentHundredths,
                                          p.maxConsecutiveLosses, b});
              }
          }
      });
    for (auto& t : workers)
      t.join();
    std::sort(out.mismatches.begin(), out.mismatches.end(),
              [](const Mismatch& a, const Mismatch& b) { return a.patternNumber < b.patternNumber; });
    return out;
  }

  void checkAgreement(const Market& m, Side side, const Exits& exits)
  {
    const AgreementResult r = agreement(m, side, exits);
    std::ostringstream report;
    report << m.symbol << (side == Side::Long ? " long" : " short") << ", " << exits.name() << ": "
           << r.patterns << " patterns (" << r.timeExits << " time exits), " << r.mismatches.size()
           << " differ";
    for (const auto& x : r.mismatches)
      report << "\n  pattern " << x.patternNumber << " delay " << x.delay << ": search "
             << x.searchTrades << " trades, " << x.searchWinHundredths << "/100 %, CL " << x.searchCL
             << "; backtester " << x.backtest.trades << " trades, "
             << palWinPercentHundredths(x.backtest.wins, x.backtest.trades) << "/100 %, CL "
             << x.backtest.maxConsecutiveLosses;
    INFO(report.str());
    CHECK(r.patterns > 0);
    CHECK(r.mismatches.empty());
    if (std::getenv("PALSEARCH_TEST10_VERBOSE"))
      WARN(report.str());
  }
}

namespace
{
  void checkGridEntries(std::initializer_list<std::size_t> entries)
  {
    for (const std::size_t e : entries)
      for (const Market* m : {&kDIA, &kUNG})
        for (const Side side : {Side::Long, Side::Short})
          {
            DYNAMIC_SECTION(m->symbol << (side == Side::Long ? " long, " : " short, ") << kGrid[e].name())
              {
                checkAgreement(*m, side, kGrid[e]);
              }
          }
  }
}

// The default run: PAL's exit rules (grid entry 0: same-day exits, no limit) and the production defaults (entry 4: no
// same-day exits, 8/8).
TEST_CASE("Acceptance test 10: the backtester agrees with the search", "[fixture][backtester][test10]")
{
  checkGridEntries({0, 4});
}

// The rest of the grid (hidden; about three minutes). Run the full grid with
//   palsearch_unit_tests "[test10]"
// before committing any change to the search's exit or simulation code (CLAUDE.md).
TEST_CASE("Acceptance test 10, the rest of the grid", "[.][fixture][backtester][test10][test10grid]")
{
  checkGridEntries({1, 2, 3, 5});
}

// Diagnostic (hidden): one pattern's trades from the search and from the backtester.
// PALSEARCH_TEST10_PATTERN=<n> [PALSEARCH_TEST10_MARKET=UNG] [PALSEARCH_TEST10_SIDE=short]
// [PALSEARCH_TEST10_EXITS=<0..5>, the grid entry; default 4: no same-day exits, 8/8]
TEST_CASE("Test 10 diagnostic: one pattern's trades", "[.][test10debug]")
{
  const char* env = std::getenv("PALSEARCH_TEST10_PATTERN");
  REQUIRE(env != nullptr);
  const char* market = std::getenv("PALSEARCH_TEST10_MARKET");
  const char* sideName = std::getenv("PALSEARCH_TEST10_SIDE");
  const char* exitsIndex = std::getenv("PALSEARCH_TEST10_EXITS");
  const Market& m = (market && std::string(market) == "UNG") ? kUNG : kDIA;
  const Side side = (sideName && std::string(sideName) == "short") ? Side::Short : Side::Long;
  const Exits& exits = kGrid[exitsIndex ? std::stoul(exitsIndex) : 4];

  const auto series = loadSeries(m);
  const PriceMatrix prices = PriceMatrix::fromTimeSeries(*series);
  const SideSearchResult result = search(m, side, exits, prices);
  const DiscoveredPattern& p = result.patterns.at(std::stoul(env));
  const SideParameters params = sideParameters(m, side);
  const SearchConfiguration config = searchConfiguration(m, side, exits);

  const OutcomeTable table(prices, side, params.targetPercent, params.stopPercent, ExitPriceRounding(m.symbol),
                           config.exitRules(side));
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
           << prices.timestamp(t).date() << " exit " << prices.timestamp(table.exitBar(t)).date()
           << (table.exitKind(t) == ExitKind::Time ? " (time)" : ""));
      busy = table.exitBar(t);
    }

  const auto bt = backtest(ast, series, m.symbol, exits);
  const auto& h = (*bt->beginStrategies())->getStrategyBroker().getClosedPositionHistory();
  for (auto it = h.beginTradingPositions(); it != h.endTradingPositions(); ++it)
    WARN("bt: " << (it->second->isWinningPosition() ? "WIN  " : "LOSS ") << it->second->getEntryPrice()
         << " -> " << it->second->getExitPrice() << " " << it->second->getExitDateTime().date());
}
