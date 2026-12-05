// FullCatalogTest.cpp - DESIGN.md 9 step 5: all four search modes, both sides.
//
//   Acceptance test 6 (exact): for DIA and UNG, both sides, 500-bar window, the C++ search produces
//     exactly the reference generator's patterns (as a set, DESIGN.md 8.8), the same tested and
//     eligible counts, and the same export text. The reference outputs are gzipped in
//     docs/pal-replacement/fixtures/reference_output/ (regenerate.sh).
//
//   Acceptance test 7 (tracked against PAL): recall of PAL's rankings and the same-delay rate (both
//     as a share of all exported patterns, excluding mirrored, DESIGN.md 3.8) must
//     stay at or above the reference generator's (DESIGN.md 3.10), and every PAL pattern found with
//     the same ranking and delay must have identical Trades, win % and CL. Extra patterns are
//     expected (DESIGN.md 8.2). UNG short: the 52 PAL patterns below palsetup's threshold are listed
//     separately as expected mismatches (DESIGN.md 8.8). The few of those whose ranking is found are
//     found at another delay, one that passes the threshold.

#include <catch2/catch_test_macros.hpp>

#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include <zlib.h>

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

  const std::string kRegenerateHint =
    "If template_catalog.json or the reference generator changed, the golden files are stale: run "
    "docs/pal-replacement/fixtures/reference_output/regenerate.sh and update the expected counts "
    "in kCases (regenerate.sh prints them).";

  struct Case
  {
    std::string market;          // DIA or UNG
    std::string dataFile, exportFile;
    Side side;
    std::string target, stop;
    double palsetupThreshold;    // printed in fixtures/<market>_palsetup.txt
    std::uint32_t minTrades;
    // test 6: reference generator (regenerate.sh)
    std::string referenceFile;
    std::uint64_t tested, eligible;
    std::size_t patterns;
    // test 7: the reference generator's figures against PAL (DESIGN.md 3.10)
    std::size_t palPatterns, rankingsRecovered, sameDelay, extra, belowThreshold;
  };

  const std::vector<Case> kCases = {
    {"DIA", "DIA_IS.txt", "DIA_IR_1_1_Delay5.txt", Side::Long, "1.08202", "1.394308", 72.04542098, 9,
     "DIA_All_L_w500.txt.gz", 944358, 148219, 8050, /*PAL*/ 6243, 6208, 5809, 1842, 0},
    {"DIA", "DIA_IS.txt", "DIA_IR_1_1_Delay5.txt", Side::Short, "1.197429", "1.211169", 66.91972159, 9,
     "DIA_All_S_w500.txt.gz", 944358, 148219, 4788, /*PAL*/ 4529, 4506, 4355, 282, 0},
    {"UNG", "UNG_IS.txt", "UNG_Patterns_1_1_Delay5.txt", Side::Long, "2.9257312", "3.323406", 69.43621842, 10,
     "UNG_All_L_w500.txt.gz", 683250, 83171, 3523, /*PAL*/ 1853, 1828, 1645, 1695, 0},
    {"UNG", "UNG_IS.txt", "UNG_Patterns_1_1_Delay5.txt", Side::Short, "2.9244484", "3.4026765", 69.94339072, 10,
     "UNG_All_S_w500.txt.gz", 683250, 83171, 5321, /*PAL*/ 4387, 4266, 3775, 1055, 52},
  };

  std::string readGzip(const std::string& path)
  {
    gzFile f = gzopen(path.c_str(), "rb");
    REQUIRE(f != nullptr);
    std::string out;
    char buf[1 << 16];
    int n;
    while ((n = gzread(f, buf, sizeof(buf))) > 0)
      out.append(buf, static_cast<std::size_t>(n));
    const bool ok = n == 0;
    gzclose(f);
    REQUIRE(ok);
    return out;
  }

  using Key = std::vector<std::tuple<int, std::uint32_t, int, std::uint32_t>>;

  Key keyOf(const std::vector<GreaterThanCondition>& conditions, std::uint32_t minus = 0)
  {
    Key k;
    for (const auto& c : conditions)
      k.emplace_back(static_cast<int>(c.lhs.field), c.lhs.offset - minus,
                     static_cast<int>(c.rhs.field), c.rhs.offset - minus);
    return k;
  }
  Key exactKey(const DiscoveredPattern& p) { return keyOf(p.conditions); }
  Key rankingKey(const DiscoveredPattern& p) { return keyOf(p.conditions, p.delay()); }

  std::string statsDifference(const DiscoveredPattern& a, const DiscoveredPattern& b)
  {
    if (a.trades != b.trades) return "Trades";
    if (a.winPercentHundredths != b.winPercentHundredths) return "win %";
    if (a.maxConsecutiveLosses != b.maxConsecutiveLosses) return "CL";
    return "";
  }

  /// Search results and parsed PAL exports, computed once per case and shared by tests 6 and 7.
  struct Fixture
  {
    std::map<std::string, PriceMatrix> data;
    std::map<std::string, std::vector<DiscoveredPattern>> palExports;
    std::map<std::size_t, SideSearchResult> results;
    TemplateCatalog catalog = TemplateCatalog::loadFromFile(kCatalogFile);

    const PriceMatrix& prices(const Case& c)
    {
      auto it = data.find(c.dataFile);
      if (it == data.end())
        {
          mkc_timeseries::PALFormatCsvReader<num::DefaultNumber> reader(kFixtureDir + "/" + c.dataFile);
          reader.readFile();
          it = data.emplace(c.dataFile, PriceMatrix::fromTimeSeries(*reader.getTimeSeries())).first;
        }
      return it->second;
    }

    SideParameters parameters(const Case& c) const
    {
      SideParameters p;
      p.targetPercent = num::DefaultNumber(c.target);
      p.stopPercent = num::DefaultNumber(c.stop);
      p.minProfitabilityPercent =
        profitabilityThreshold(num::to_double(p.targetPercent), num::to_double(p.stopPercent));
      return p;
    }

    const SideSearchResult& result(std::size_t i)
    {
      auto it = results.find(i);
      if (it == results.end())
        {
          const Case& c = kCases[i];
          SearchConfiguration config;
          config.sourceFile = c.dataFile;
          (c.side == Side::Long ? config.longSide : config.shortSide) = parameters(c);
          config.candidateWindowBars = 500;
          config.minTrades = c.minTrades;
          config.maxConsecutiveLosers = 4;
          config.maxDelay = 5;
          it = results.emplace(i, PatternSearchEngine(prices(c), catalog, config).searchSide(c.side)).first;
        }
      return it->second;
    }

    /// PAL's patterns for the case's side, target and stop (the DIA export also contains a short
    /// run made with the long target and stop, DESIGN.md 8.3, which is excluded as the reference does).
    std::vector<DiscoveredPattern> palPatterns(const Case& c)
    {
      auto it = palExports.find(c.exportFile);
      if (it == palExports.end())
        {
          auto system = palsearch_test::parsePalFile(kFixtureDir + "/" + c.exportFile);
          std::vector<DiscoveredPattern> all;
          for (auto p = system->allPatternsBegin(); p != system->allPatternsEnd(); ++p)
            all.push_back(palsearch_test::discoveredFromAst(**p));
          it = palExports.emplace(c.exportFile, std::move(all)).first;
        }
      const SideParameters params = parameters(c);
      std::vector<DiscoveredPattern> selected;
      for (const auto& p : it->second)
        {
          if (p.side == c.side && p.targetPercent == params.targetPercent && p.stopPercent == params.stopPercent)
            selected.push_back(p);
        }
      return selected;
    }
  };

  Fixture& fixture()
  {
    static Fixture f;
    return f;
  }

  std::string caseName(const Case& c)
  {
    return c.market + (c.side == Side::Long ? " long" : " short");
  }
}

TEST_CASE("Acceptance test 6: all modes equal the reference generator", "[fixture][generator][test6]")
{
  INFO(kRegenerateHint);
  for (std::size_t i = 0; i < kCases.size(); ++i)
    {
      const Case& c = kCases[i];
      DYNAMIC_SECTION(caseName(c))
      {
        const SideSearchResult& result = fixture().result(i);

        const std::string text = readGzip(kFixtureDir + "/reference_output/" + c.referenceFile);
        auto parsed = palsearch_test::parsePalText(text);
        std::map<Key, DiscoveredPattern> reference;
        for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p)
          {
            DiscoveredPattern d = palsearch_test::discoveredFromAst(**p);
            reference.emplace(exactKey(d), d);
          }
        REQUIRE(reference.size() == c.patterns);

        std::map<Key, const DiscoveredPattern*> engine;
        for (const auto& p : result.patterns)
          engine.emplace(exactKey(p), &p);
        REQUIRE(engine.size() == result.patterns.size());

        std::size_t matching = 0, missing = 0, extra = 0, different = 0;
        std::string diagnostics;
        auto note = [&](const std::string& what, const DiscoveredPattern& p) {
          if (diagnostics.size() < 2000)
            diagnostics += "\n  " + what + ": " + PalExportWriter::formatDescription(p);
        };
        for (const auto& [key, ref] : reference)
          {
            auto e = engine.find(key);
            if (e == engine.end())
              {
                ++missing;
                note("missing", ref);
              }
            else if (e->second->index != ref.index || e->second->indexDate != ref.indexDate ||
                     !statsDifference(*e->second, ref).empty())
              {
                ++different;
                note("different", ref);
              }
            else
              ++matching;
          }
        for (const auto& [key, p] : engine)
          {
            if (!reference.count(key))
              {
                ++extra;
                note("extra", *p);
              }
          }

        INFO("matching " << matching << ", missing " << missing << ", extra " << extra
                         << ", different " << different << diagnostics);
        REQUIRE(missing == 0);
        REQUIRE(extra == 0);
        REQUIRE(different == 0);
        REQUIRE(matching == c.patterns);
        REQUIRE(result.tested == c.tested);
        REQUIRE(result.eligible == c.eligible);

        std::ostringstream written;
        PalExportWriter::write(written, result.patterns);
        REQUIRE(written.str() == text);
      }
    }
}

TEST_CASE("Acceptance test 7: recall of PAL's patterns (tracked)", "[fixture][generator][test7]")
{
  for (std::size_t i = 0; i < kCases.size(); ++i)
    {
      const Case& c = kCases[i];
      DYNAMIC_SECTION(caseName(c))
      {
        const SideSearchResult& result = fixture().result(i);
        const std::vector<DiscoveredPattern> pal = fixture().palPatterns(c);
        REQUIRE(pal.size() == c.palPatterns);

        std::map<Key, const DiscoveredPattern*> byExact;
        std::set<Key> engineRankings;
        std::map<Key, const DiscoveredPattern*> byRanking;
        for (const auto& p : result.patterns)
          {
            byExact.emplace(exactKey(p), &p);
            engineRankings.insert(rankingKey(p));
            byRanking.emplace(rankingKey(p), &p);
          }

        std::size_t recovered = 0, sameDelay = 0, statsEqual = 0, indexDateEqual = 0;
        std::size_t below = 0, belowUnrecovered = 0, belowAtPassingDelay = 0;
        std::string statsMismatches, belowList, belowRecoveredList;
        std::set<Key> palRankings;
        for (const auto& p : pal)
          {
            palRankings.insert(rankingKey(p));
            const bool isRecovered = engineRankings.count(rankingKey(p)) > 0;
            if (isRecovered)
              ++recovered;

            // PAL patterns below palsetup's threshold (UNG short): expected mismatches.
            if (p.winPercentHundredths / 100.0 < c.palsetupThreshold)
              {
                ++below;
                if (!isRecovered)
                  ++belowUnrecovered;
                else
                  {
                    const DiscoveredPattern& e = *byRanking.at(rankingKey(p));
                    // Recovered only at another delay, one that passes the threshold; the delay PAL
                    // kept is below it, and the filter rejects that one.
                    if (e.delay() != p.delay() && e.winPercentHundredths / 100.0 >= c.palsetupThreshold)
                      ++belowAtPassingDelay;
                    belowRecoveredList += "\n    PAL delay " + std::to_string(p.delay()) + " " +
                      PalExportWriter::formatDescription(p) + "\n      ours: delay " +
                      std::to_string(e.delay()) + " " + PalExportWriter::formatDescription(e);
                  }
                if (belowList.size() < 400)
                  belowList += "\n    " + PalExportWriter::formatDescription(p);
              }

            auto e = byExact.find(exactKey(p));
            if (e == byExact.end())
              continue;
            ++sameDelay;
            if (statsDifference(*e->second, p).empty())
              ++statsEqual;
            else if (statsMismatches.size() < 1000)
              statsMismatches += "\n    " + PalExportWriter::formatDescription(p);
            if (e->second->indexDate == p.indexDate)
              ++indexDateEqual;
          }
        std::size_t extra = 0;
        for (const auto& k : engineRankings)
          extra += palRankings.count(k) ? 0 : 1;

        auto pct = [](std::size_t x, std::size_t y) {
          char buf[32];
          std::snprintf(buf, sizeof(buf), "%.1f%%", y ? 100.0 * x / y : 0.0);
          return std::string(buf);
        };
        std::ostringstream report;
        report << "Test 7 " << caseName(c) << ": PAL patterns " << pal.size()
               << " (all exported, excluding mirrored; percentages are of these)"
               << "; same ranking " << recovered << " (" << pct(recovered, pal.size()) << ")"
               << "; same ranking and delay " << sameDelay << " (" << pct(sameDelay, pal.size()) << ")"
               << " [stats equal " << statsEqual << ", Index Date equal " << indexDateEqual << "]"
               << "; generated but not in PAL " << extra << " (" << pct(extra, result.patterns.size())
               << " of generated)";
        if (below)
          report << "; PAL patterns below palsetup's threshold (expected mismatches): " << below
                 << ", of which not recovered " << belowUnrecovered << belowList
                 << "\n  The " << (below - belowUnrecovered) << " recovered ones are the same ranking at a "
                 << "different delay that passes the threshold (" << belowAtPassingDelay
                 << " of them); PAL kept a delay below the threshold, which our filter rejects:"
                 << belowRecoveredList;
        std::cout << report.str() << "\n";
        INFO(report.str());
        INFO("stats mismatches:" << statsMismatches);

        REQUIRE(recovered >= c.rankingsRecovered);
        REQUIRE(sameDelay >= c.sameDelay);
        REQUIRE(statsEqual == sameDelay);
        REQUIRE(extra == c.extra);
        REQUIRE(below == c.belowThreshold);
        REQUIRE(belowAtPassingDelay == below - belowUnrecovered);
      }
    }
}
