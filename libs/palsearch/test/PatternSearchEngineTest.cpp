// PatternSearchEngineTest.cpp - search behaviour on synthetic data: shared shapes, the candidate
// window, Index Dates, delays, export order and the field family.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

#include "ParallelExecutors.h"
#include "PatternSearchEngine.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using palsearch_test::Bar;
using palsearch_test::makePrices;

namespace
{
  PricePoint P(PriceField f, std::uint32_t o) { return PricePoint{f, o}; }
  constexpr PriceField O = PriceField::Open, H = PriceField::High, L = PriceField::Low, C = PriceField::Close;

  /// A deterministic, varied daily series.
  PriceMatrix series(std::size_t n)
  {
    std::vector<Bar> bars;
    for (std::size_t i = 0; i < n; ++i)
      {
        const double x = static_cast<double>(i);
        const double mid = 100 + 8 * std::sin(x * 0.21) + 3 * std::sin(x * 1.37) + 0.01 * x;
        const double open = mid + 0.7 * std::sin(x * 2.11);
        const double close = mid + 0.7 * std::sin(x * 3.07 + 1.0);
        bars.push_back(Bar{open, std::max(open, close) + 0.6, std::min(open, close) - 0.6, close});
      }
    return makePrices(bars);
  }

  SearchConfiguration looseConfig()
  {
    SearchConfiguration config;
    config.sourceFile = "TEST_IS.txt";
    SideParameters params;
    params.targetPercent = num::DefaultNumber(std::string("2"));
    params.stopPercent = num::DefaultNumber(std::string("2"));
    params.minProfitabilityPercent = 0.0;   // accept everything that trades enough
    config.longSide = params;
    config.shortSide = params;
    config.minTrades = 3;
    config.maxConsecutiveLosers = 100;
    config.delayBlockingRule = mkc_palsearch::DelayBlockingRule::PalFormationBar;   // the expected values follow PAL's rule
    config.maxDelay = 2;
    return config;
  }
}

TEST_CASE("A shape shared by two templates is evaluated once, under the lower Index", "[PatternSearchEngine]")
{
  const auto prices = series(400);
  const std::vector<PricePoint> shape{P(C, 0), P(C, 1), P(C, 2), P(C, 3)};
  const TemplateCatalog single({Template{SearchMode::Close, 5, shape, 0}});
  const TemplateCatalog shared({Template{SearchMode::Close, 24, shape, 0},
                                Template{SearchMode::Close, 5, shape, 0}});

  const auto a = PatternSearchEngine(prices, single, looseConfig()).searchSide(Side::Long);
  const auto b = PatternSearchEngine(prices, shared, looseConfig()).searchSide(Side::Long);

  REQUIRE_FALSE(a.patterns.empty());
  REQUIRE(b.patterns.size() == a.patterns.size());
  REQUIRE(b.tested == a.tested);
  REQUIRE(b.eligible == a.eligible);
  for (const auto& p : b.patterns)
    REQUIRE(p.index == 5);

  // With a thread pool, whichever template finishes first, the lower Index still wins.
  concurrency::ThreadPoolExecutor<2> pool;
  for (int run = 0; run < 20; ++run)
    {
      const auto c = PatternSearchEngine(prices, shared, looseConfig()).searchSide(Side::Long, &pool);
      REQUIRE(c.patterns.size() == a.patterns.size());
      REQUIRE(c.tested == a.tested);
      REQUIRE(c.eligible == a.eligible);
      for (const auto& p : c.patterns)
        REQUIRE(p.index == 5);
    }
}

TEST_CASE("The candidate window limits candidates, not evaluation", "[PatternSearchEngine]")
{
  const auto prices = series(400);
  const TemplateCatalog catalog({Template{SearchMode::Close, 3, {P(C, 0), P(C, 1), P(C, 2), P(C, 3)}, 0}});

  auto config = looseConfig();
  const auto full = PatternSearchEngine(prices, catalog, config).searchSide(Side::Long);
  config.candidateWindowBars = 60;
  const auto windowed = PatternSearchEngine(prices, catalog, config).searchSide(Side::Long);

  REQUIRE(windowed.patterns.size() < full.patterns.size());
  REQUIRE(windowed.tested < full.tested);

  // Every windowed pattern is in the full result with the same statistics and Index Date, and its
  // Index Date is in the last 60 bars.
  const auto firstWindowDate = prices.timestamp(prices.size() - 60).date();
  for (const auto& w : windowed.patterns)
    {
      auto f = std::find_if(full.patterns.begin(), full.patterns.end(),
                            [&](const DiscoveredPattern& p) { return p.conditions == w.conditions; });
      REQUIRE(f != full.patterns.end());
      REQUIRE(f->trades == w.trades);
      REQUIRE(f->winPercentHundredths == w.winPercentHundredths);
      REQUIRE(f->indexDate == w.indexDate);
      REQUIRE(w.indexDate.date() >= firstWindowDate);
    }
}

TEST_CASE("Patterns carry the configured values and a valid chain", "[PatternSearchEngine]")
{
  const auto prices = series(300);
  const TemplateCatalog catalog({Template{SearchMode::HighLow, 9, {P(H, 0), P(L, 0), P(H, 1), P(L, 1)}, 0}});
  const auto result = PatternSearchEngine(prices, catalog, looseConfig()).searchSide(Side::Short);

  REQUIRE_FALSE(result.patterns.empty());
  REQUIRE(result.tested == 3 * (result.tested / 3));   // three delays per ranking
  for (const auto& p : result.patterns)
    {
      REQUIRE_NOTHROW(p.validate());
      REQUIRE(p.side == Side::Short);
      REQUIRE(p.index == 9);
      REQUIRE(p.sourceFile == "TEST_IS.txt");
      REQUIRE(p.delay() <= 2);
      REQUIRE(p.trades >= 3);
      REQUIRE(p.searchMode() == SearchMode::HighLow);
      REQUIRE(p.fieldFamily() == "HL:HL");
      REQUIRE_FALSE(p.indexDate.isIntraday());
    }
  REQUIRE(std::is_sorted(result.patterns.begin(), result.patterns.end(), palExportOrder));
}

TEST_CASE("Intraday data gives intraday Index Dates", "[PatternSearchEngine]")
{
  const auto daily = series(200);
  std::vector<boost::posix_time::ptime> ts;
  std::vector<double> o, h, l, c;
  for (std::size_t i = 0; i < daily.size(); ++i)
    {
      ts.push_back(boost::posix_time::ptime(boost::gregorian::date(2021, 3, 1),
                                            boost::posix_time::minutes(static_cast<long>(30 * i))));
      o.push_back(daily.open(i));
      h.push_back(daily.high(i));
      l.push_back(daily.low(i));
      c.push_back(daily.close(i));
    }
  const PriceMatrix intraday(ts, o, h, l, c, /*intraday=*/true);
  const TemplateCatalog catalog({Template{SearchMode::Close, 3, {P(C, 0), P(C, 1), P(C, 2)}, 0}});

  const auto result = PatternSearchEngine(intraday, catalog, looseConfig()).searchSide(Side::Long);
  REQUIRE_FALSE(result.patterns.empty());
  for (const auto& p : result.patterns)
    {
      REQUIRE(p.indexDate.isIntraday());
      REQUIRE(intraday.findBar(p.indexDate.timestamp()).has_value());
    }
}

TEST_CASE("Searching an unconfigured side throws", "[PatternSearchEngine]")
{
  const auto prices = series(50);
  const TemplateCatalog catalog({Template{SearchMode::Close, 3, {P(C, 0), P(C, 1)}, 0}});
  auto config = looseConfig();
  config.shortSide.reset();
  REQUIRE_THROWS_AS(PatternSearchEngine(prices, catalog, config).searchSide(Side::Short), std::invalid_argument);
}

TEST_CASE("Field family as the reference computes it", "[DiscoveredPattern]")
{
  auto familyOf = [](std::vector<PricePoint> chain) {
    DiscoveredPattern p;
    for (std::size_t i = 1; i < chain.size(); ++i)
      p.conditions.push_back(GreaterThanCondition{chain[i - 1], chain[i]});
    return p.fieldFamily();
  };
  REQUIRE(familyOf({P(C, 3), P(C, 4), P(C, 5)}) == "C:C");
  REQUIRE(familyOf({P(L, 1), P(H, 0), P(H, 1), P(L, 0)}) == "HL:HL");
  REQUIRE(familyOf({P(C, 0), P(O, 0), P(O, 1), P(C, 1)}) == "OC:OC");
  REQUIRE(familyOf({P(H, 0), P(L, 0), P(C, 1)}) == "HLC:C/HL");
  REQUIRE(familyOf({P(O, 2), P(H, 2), P(L, 2), P(C, 2), P(C, 3)}) == "OHLC:C/OHLC");
}

TEST_CASE("search() runs every configured side", "[PatternSearchEngine]")
{
  const auto prices = series(300);
  const TemplateCatalog catalog({Template{SearchMode::Close, 3, {P(C, 0), P(C, 1), P(C, 2), P(C, 3)}, 0},
                                 Template{SearchMode::HighLow, 9, {P(H, 0), P(L, 0), P(H, 1), P(L, 1)}, 0}});
  auto config = looseConfig();
  const PatternSearchEngine engine(prices, catalog, config);
  const SearchResult both = engine.search();
  const auto longOnly = engine.searchSide(Side::Long);
  const auto shortOnly = engine.searchSide(Side::Short);

  REQUIRE(both.longResult.has_value());
  REQUIRE(both.shortResult.has_value());
  REQUIRE(both.longResult->patterns.size() == longOnly.patterns.size());
  REQUIRE(both.shortResult->patterns.size() == shortOnly.patterns.size());
  REQUIRE(both.tested() == longOnly.tested + shortOnly.tested);
  REQUIRE(both.eligible() == longOnly.eligible + shortOnly.eligible);
  REQUIRE(both.numPatterns() == longOnly.patterns.size() + shortOnly.patterns.size());

  const auto all = both.allPatterns();
  REQUIRE(all.size() == both.numPatterns());
  for (std::size_t i = 0; i < all.size(); ++i)
    REQUIRE(all[i].side == (i < longOnly.patterns.size() ? Side::Long : Side::Short));

  config.shortSide.reset();
  const SearchResult longSideOnly = PatternSearchEngine(prices, catalog, config).search();
  REQUIRE(longSideOnly.longResult.has_value());
  REQUIRE_FALSE(longSideOnly.shortResult.has_value());
  REQUIRE(longSideOnly.tested() == longOnly.tested);
}

TEST_CASE("A minimum profit factor removes patterns, never adds them", "[PatternSearchEngine]")
{
  const auto prices = series(300);
  const TemplateCatalog catalog({Template{SearchMode::Close, 3, {P(C, 0), P(C, 1), P(C, 2), P(C, 3)}, 0}});
  auto config = looseConfig();
  const auto base = PatternSearchEngine(prices, catalog, config).searchSide(Side::Long);
  config.minProfitFactor = 3.0;
  const auto strict = PatternSearchEngine(prices, catalog, config).searchSide(Side::Long);
  REQUIRE(strict.tested == base.tested);
  REQUIRE(strict.patterns.size() <= base.patterns.size());
  for (const auto& p : strict.patterns)
    REQUIRE(p.winPercentHundredths >= 7500);   // PF = w/(1-w) * T/S >= 3 with T/S = 1
}
