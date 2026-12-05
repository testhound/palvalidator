// DeterminismTest.cpp - DESIGN.md 9 step 6: parallelism and determinism.
//
//   Acceptance test 8 (determinism): identical output across runs and thread counts (N1).
//   Acceptance test 9 (performance): benchmark the full DIA search and record the runtime; the
//     single-threaded and inner-parallel modes give identical output.
//
// The search with both sides in one pass (one ranking pass per template, DESIGN.md 5.9) must also
// equal the per-side golden reference outputs of acceptance test 6.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "ParallelExecutors.h"

#include "AcceptanceFilter.h"
#include "PalExportWriter.h"
#include "PalTestSupport.h"
#include "PatternSearchEngine.h"
#include "PriceMatrix.h"
#include "TemplateCatalog.h"
#include "TimeSeriesCsvReader.h"

using namespace mkc_palsearch;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;

  struct Market
  {
    std::string name, dataFile;
    std::string longTarget, longStop, shortTarget, shortStop;
    std::uint32_t minTrades;
  };

  const Market kDIA{"DIA", "DIA_IS.txt", "1.08202", "1.394308", "1.197429", "1.211169", 9};
  const Market kUNG{"UNG", "UNG_IS.txt", "2.9257312", "3.323406", "2.9244484", "3.4026765", 10};

  PriceMatrix load(const Market& m)
  {
    mkc_timeseries::PALFormatCsvReader<num::DefaultNumber> reader(kFixtureDir + "/" + m.dataFile);
    reader.readFile();
    return PriceMatrix::fromTimeSeries(*reader.getTimeSeries());
  }

  SideParameters side(const std::string& target, const std::string& stop)
  {
    SideParameters p;
    p.targetPercent = num::DefaultNumber(target);
    p.stopPercent = num::DefaultNumber(stop);
    p.minProfitabilityPercent =
      profitabilityThreshold(num::to_double(p.targetPercent), num::to_double(p.stopPercent));
    return p;
  }

  SearchConfiguration configFor(const Market& m, std::uint32_t windowBars)
  {
    SearchConfiguration c;
    c.sourceFile = m.dataFile;
    c.longSide = side(m.longTarget, m.longStop);
    c.shortSide = side(m.shortTarget, m.shortStop);
    c.candidateWindowBars = windowBars;
    c.minTrades = m.minTrades;
    c.delayBlockingRule = mkc_palsearch::DelayBlockingRule::PalFormationBar;   // counts below are PAL's rule
    return c;
  }

  /// Everything the search produces, as one string: counts, then both exports.
  std::string fingerprint(const SearchResult& r)
  {
    std::ostringstream out;
    out << "long tested " << r.longResult->tested << " eligible " << r.longResult->eligible
        << " patterns " << r.longResult->patterns.size() << "\n"
        << "short tested " << r.shortResult->tested << " eligible " << r.shortResult->eligible
        << " patterns " << r.shortResult->patterns.size() << "\n";
    PalExportWriter::write(out, r.longResult->patterns);
    PalExportWriter::write(out, r.shortResult->patterns);
    return out.str();
  }

  std::string exportText(const std::vector<DiscoveredPattern>& patterns)
  {
    std::ostringstream out;
    PalExportWriter::write(out, patterns);
    return out.str();
  }

  template <class F>
  double seconds(F&& f)
  {
    const auto start = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  }

  /// A delay policy that fails on one ranking, to check errors from tasks reach the caller.
  class ThrowingDelayPolicy : public DelayPolicy
  {
  public:
    std::optional<std::uint32_t> choose(const std::vector<TradeStatistics>& perDelay,
                                        const AcceptanceFilter& filter) const override
    {
      if (perDelay[0].trades == 37)
        throw std::runtime_error("policy failure");
      return mInner.choose(perDelay, filter);
    }

  private:
    PalCompatibleDelayPolicy mInner;
  };
}

TEST_CASE("Acceptance test 8: identical output across runs and thread counts", "[fixture][determinism][test8]")
{
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile);
  for (const Market* m : {&kDIA, &kUNG})
    {
      DYNAMIC_SECTION(m->name)
      {
        const PriceMatrix prices = load(*m);
        const PatternSearchEngine engine(prices, catalog, configFor(*m, 500));

        const std::string expected = fingerprint(engine.search());

        // The both-sides search equals the per-side golden outputs (acceptance test 6).
        const SearchResult single = engine.search();
        REQUIRE(exportText(single.longResult->patterns) ==
                palsearch_test::readGzipFile(kFixtureDir + "/reference_output/" + m->name + "_All_L_w500.txt.gz"));
        REQUIRE(exportText(single.shortResult->patterns) ==
                palsearch_test::readGzipFile(kFixtureDir + "/reference_output/" + m->name + "_All_S_w500.txt.gz"));

        // ... and searchSide() gives the same as the matching half of search().
        REQUIRE(exportText(engine.searchSide(Side::Long).patterns) == exportText(single.longResult->patterns));

        concurrency::ThreadPoolExecutor<1> pool1;
        concurrency::ThreadPoolExecutor<2> pool2;
        concurrency::ThreadPoolExecutor<3> pool3;
        concurrency::ThreadPoolExecutor<8> pool8;
        concurrency::ThreadPoolExecutor<> poolAll;
        concurrency::StdAsyncExecutor async;
        concurrency::SingleThreadExecutor inlineExecutor;
        const std::vector<std::pair<std::string, IParallelExecutor*>> executors = {
          {"1 thread", &pool1}, {"2 threads", &pool2}, {"3 threads", &pool3}, {"8 threads", &pool8},
          {"all hardware threads", &poolAll}, {"std::async", &async}, {"inline executor", &inlineExecutor}};

        for (const auto& [name, executor] : executors)
          {
            INFO(name);
            REQUIRE(fingerprint(engine.search(executor)) == expected);
          }
        // Repeated runs on the same pool.
        for (int run = 0; run < 3; ++run)
          REQUIRE(fingerprint(engine.search(&poolAll)) == expected);
      }
    }
}

TEST_CASE("An error in a template task reaches the caller after all tasks finish", "[determinism]")
{
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile);
  const PriceMatrix prices = load(kDIA);
  const PatternSearchEngine engine(prices, catalog, configFor(kDIA, 500),
                                   std::make_shared<ThrowingDelayPolicy>());
  concurrency::ThreadPoolExecutor<4> pool;
  REQUIRE_THROWS_WITH(engine.search(&pool), Catch::Matchers::Equals("policy failure"));
  REQUIRE_THROWS_WITH(engine.search(), Catch::Matchers::Equals("policy failure"));
  // The pool is still usable afterwards.
  const PatternSearchEngine ok(prices, catalog, configFor(kDIA, 500));
  REQUIRE(ok.search(&pool).numPatterns() == 8050 + 4788);
}

TEST_CASE("Acceptance test 9: full DIA search runtime", "[fixture][determinism][test9]")
{
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile);
  const PriceMatrix prices = load(kDIA);
  concurrency::ThreadPoolExecutor<> pool;
  const unsigned threads = std::max(1u, std::thread::hardware_concurrency());

  for (std::uint32_t window : {500u, 0u})
    {
      DYNAMIC_SECTION((window ? "500-bar window" : "whole history"))
      {
        const PatternSearchEngine engine(prices, catalog, configFor(kDIA, window));
        SearchResult single, parallel;
        const double tSingle = seconds([&] { single = engine.search(); });
        const double tParallel = seconds([&] { parallel = engine.search(&pool); });

        std::cout << "Test 9 DIA, both sides, all modes, "
                  << (window ? "500-bar window" : "whole history") << ": "
                  << single.numPatterns() << " patterns, " << single.tested() << " hypotheses; "
                  << "single-threaded " << tSingle << " s, " << threads << " threads " << tParallel
                  << " s\n";
        REQUIRE(fingerprint(parallel) == fingerprint(single));
      }
    }
}

TEST_CASE("Per-mode and per-delay counts add up to the totals", "[fixture][PatternSearchEngine]")
{
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile);
  const PriceMatrix prices = load(kDIA);
  const SearchConfiguration config = configFor(kDIA, 500);
  const SearchResult r = PatternSearchEngine(prices, catalog, config).search();

  for (const SideSearchResult* s : {&*r.longResult, &*r.shortResult})
    {
      REQUIRE(s->rankings * (config.maxDelay + 1) == s->tested);
      REQUIRE(s->perMode.size() == 4);
      REQUIRE(s->perDelay.size() == config.maxDelay + 1);

      SideSearchResult::Counts modes, delays;
      for (const auto& [mode, c] : s->perMode)
        {
          REQUIRE(c.tested == c.rankings * (config.maxDelay + 1));
          modes.rankings += c.rankings;
          modes.tested += c.tested;
          modes.eligible += c.eligible;
          modes.patterns += c.patterns;
        }
      for (std::size_t d = 0; d < s->perDelay.size(); ++d)
        {
          const auto& c = s->perDelay[d];
          REQUIRE(c.rankings == s->rankings);
          if (d > 0)
            REQUIRE(c.eligible <= s->perDelay[d - 1].eligible);   // fewer signal bars inside the data
          delays.tested += c.tested;
          delays.eligible += c.eligible;
          delays.patterns += c.patterns;
        }
      REQUIRE(modes.rankings == s->rankings);
      REQUIRE(modes.tested == s->tested);
      REQUIRE(modes.eligible == s->eligible);
      REQUIRE(modes.patterns == s->patterns.size());
      REQUIRE(delays.tested == s->tested);
      REQUIRE(delays.eligible == s->eligible);
      REQUIRE(delays.patterns == s->patterns.size());

      // Per mode, patterns agree with the patterns' own search mode and delay.
      std::map<SearchMode, std::uint64_t> byMode;
      std::vector<std::uint64_t> byDelay(config.maxDelay + 1);
      for (const auto& p : s->patterns)
        {
          ++byMode[p.searchMode()];
          ++byDelay[p.delay()];
        }
      for (const auto& [mode, c] : s->perMode)
        REQUIRE(byMode[mode] == c.patterns);
      for (std::size_t d = 0; d < byDelay.size(); ++d)
        REQUIRE(byDelay[d] == s->perDelay[d].patterns);
    }
  // 944,358 tested = 157,393 rankings x 6 delays.
  REQUIRE(r.longResult->rankings == 157393);
}
