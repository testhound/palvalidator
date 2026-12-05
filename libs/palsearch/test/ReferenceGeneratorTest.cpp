// ReferenceGeneratorTest.cpp - DESIGN.md 9 step 4: the C++ search against the Python reference
// generator (reference/regen.py) for one search mode, Close.
//
// The reference outputs are in docs/pal-replacement/fixtures/reference_output/, made by
// regenerate.sh there (which also prints the tested/eligible counts checked below).
//
// Per DESIGN.md 8.8 the patterns are compared as a set (same rankings, delays, Index Dates and
// statistics). The output order is deterministic and the C++ uses the reference's order, so the
// whole export text is compared as well.

#include <catch2/catch_test_macros.hpp>

#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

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

  struct GoldenCase
  {
    std::string referenceFile;   // in fixtures/reference_output
    std::string dataFile;        // in fixtures
    Side side;
    std::string target, stop;    // as given to regen.py
    std::uint32_t minTrades;
    std::uint32_t windowBars;    // 0 = entire history
    std::uint64_t tested, eligible;
    std::size_t patterns;
  };

  // Counts printed by regenerate.sh (reference generator, Close mode).
  const std::vector<GoldenCase> kCases = {
    {"DIA_Close_L_w500.txt", "DIA_IS.txt", Side::Long,  "1.08202",   "1.394308",  9,  500, 92334,  21773, 1278},
    {"DIA_Close_S_w500.txt", "DIA_IS.txt", Side::Short, "1.197429",  "1.211169",  9,  500, 92334,  21773, 786},
    {"DIA_Close_L_full.txt", "DIA_IS.txt", Side::Long,  "1.08202",   "1.394308",  9,  0,   365046, 26285, 1657},
    {"DIA_Close_S_full.txt", "DIA_IS.txt", Side::Short, "1.197429",  "1.211169",  9,  0,   365046, 26285, 1003},
    {"UNG_Close_L_w500.txt", "UNG_IS.txt", Side::Long,  "2.9257312", "3.323406",  10, 500, 70128,  11779, 527},
    {"UNG_Close_S_w500.txt", "UNG_IS.txt", Side::Short, "2.9244484", "3.4026765", 10, 500, 70128,  11779, 820},
    {"UNG_Close_L_full.txt", "UNG_IS.txt", Side::Long,  "2.9257312", "3.323406",  10, 0,   253698, 12469, 574},
    {"UNG_Close_S_full.txt", "UNG_IS.txt", Side::Short, "2.9244484", "3.4026765", 10, 0,   253698, 12469, 897},
  };

  PriceMatrix loadPalData(const std::string& path)
  {
    mkc_timeseries::PALFormatCsvReader<num::DefaultNumber> reader(path);
    reader.readFile();
    return PriceMatrix::fromTimeSeries(*reader.getTimeSeries());
  }

  std::string readFile(const std::string& path)
  {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  /// FNV-1a 64 of a file's bytes, as regenerate.sh computes it, in 16 hex digits.
  std::string fingerprint(const std::string& path)
  {
    std::uint64_t h = 0xcbf29ce484222325ULL;
    for (unsigned char b : readFile(path))
      h = (h ^ b) * 0x100000001b3ULL;
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(h));
    return buf;
  }

  std::string trimmed(std::string s)
  {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back())))
      s.pop_back();
    return s;
  }

  const std::string kRegenerateHint =
    "If template_catalog.json or the reference generator (reference/pal_ref.py, regen.py) changed, "
    "the golden files are stale: run docs/pal-replacement/fixtures/reference_output/regenerate.sh "
    "and update the expected counts in kCases (regenerate.sh prints them).";

  using ConditionsKey = std::vector<std::tuple<int, std::uint32_t, int, std::uint32_t>>;

  ConditionsKey keyOf(const DiscoveredPattern& p)
  {
    ConditionsKey k;
    for (const auto& c : p.conditions)
      k.emplace_back(static_cast<int>(c.lhs.field), c.lhs.offset, static_cast<int>(c.rhs.field), c.rhs.offset);
    return k;
  }

  /// Everything but the conditions (the key), for comparing a matched pair.
  std::string difference(const DiscoveredPattern& a, const DiscoveredPattern& b)
  {
    if (a.sourceFile != b.sourceFile) return "File";
    if (a.index != b.index) return "Index " + std::to_string(a.index) + " vs " + std::to_string(b.index);
    if (a.indexDate != b.indexDate) return "Index Date " + a.indexDate.toString() + " vs " + b.indexDate.toString();
    if (a.side != b.side) return "side";
    if (a.targetPercent != b.targetPercent || a.stopPercent != b.stopPercent) return "target/stop";
    if (a.trades != b.trades) return "Trades";
    if (a.winPercentHundredths != b.winPercentHundredths) return "win %";
    if (a.maxConsecutiveLosses != b.maxConsecutiveLosses) return "CL";
    return "";
  }
}

TEST_CASE("The reference outputs were generated from the current catalog", "[fixture][generator]")
{
  const std::string recorded =
    trimmed(readFile(kFixtureDir + "/reference_output/catalog_fingerprint.txt"));
  const std::string current = fingerprint(kCatalogFile);
  INFO("template_catalog.json fingerprint " << current << ", reference outputs made from "
                                            << recorded << ". " << kRegenerateHint);
  REQUIRE(current == recorded);
}

TEST_CASE("Close-mode search equals the reference generator (DESIGN.md 9 step 4)", "[fixture][generator]")
{
  INFO(kRegenerateHint);
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile).restrictedTo({SearchMode::Close});
  std::map<std::string, PriceMatrix> data;

  for (const GoldenCase& gc : kCases)
    {
      DYNAMIC_SECTION(gc.referenceFile)
      {
        auto it = data.find(gc.dataFile);
        if (it == data.end())
          it = data.emplace(gc.dataFile, loadPalData(kFixtureDir + "/" + gc.dataFile)).first;
        const PriceMatrix& prices = it->second;

        SideParameters params;
        params.targetPercent = num::DefaultNumber(gc.target);
        params.stopPercent = num::DefaultNumber(gc.stop);
        params.minProfitabilityPercent =
          profitabilityThreshold(num::to_double(params.targetPercent), num::to_double(params.stopPercent));

        SearchConfiguration config;
        config.sourceFile = gc.dataFile;
        (gc.side == Side::Long ? config.longSide : config.shortSide) = params;
        config.candidateWindowBars = gc.windowBars;
        config.minTrades = gc.minTrades;
        config.maxConsecutiveLosers = 4;
        config.delayBlockingRule = mkc_palsearch::DelayBlockingRule::PalFormationBar;   // the reference implements PAL's rule
        config.maxDelay = 5;
        config.searchModes = {SearchMode::Close};

        const SideSearchResult result = PatternSearchEngine(prices, catalog, config).searchSide(gc.side);

        // The reference's patterns, read with the existing parser.
        const std::string referencePath = kFixtureDir + "/reference_output/" + gc.referenceFile;
        auto parsed = palsearch_test::parsePalFile(referencePath);
        std::map<ConditionsKey, DiscoveredPattern> reference;
        for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p)
          {
            DiscoveredPattern d = palsearch_test::discoveredFromAst(**p);
            reference.emplace(keyOf(d), d);
          }
        REQUIRE(reference.size() == gc.patterns);

        // Set comparison
        std::size_t matching = 0, missing = 0, extra = 0, different = 0;
        std::string diagnostics;
        std::map<ConditionsKey, const DiscoveredPattern*> engine;
        for (const auto& p : result.patterns)
          engine.emplace(keyOf(p), &p);
        for (const auto& [key, ref] : reference)
          {
            auto e = engine.find(key);
            if (e == engine.end())
              {
                ++missing;
                if (diagnostics.size() < 2000)
                  diagnostics += "\n  missing: " + PalExportWriter::formatDescription(ref);
              }
            else if (const std::string diff = difference(*e->second, ref); !diff.empty())
              {
                ++different;
                if (diagnostics.size() < 2000)
                  diagnostics += "\n  different (" + diff + "): " + PalExportWriter::formatDescription(ref);
              }
            else
              ++matching;
          }
        for (const auto& [key, p] : engine)
          {
            if (!reference.count(key))
              {
                ++extra;
                if (diagnostics.size() < 2000)
                  diagnostics += "\n  extra: " + PalExportWriter::formatDescription(*p);
              }
          }

        INFO("matching " << matching << ", missing " << missing << ", extra " << extra
                         << ", different " << different << diagnostics);
        REQUIRE(engine.size() == result.patterns.size());   // one pattern per ranking
        REQUIRE(missing == 0);
        REQUIRE(extra == 0);
        REQUIRE(different == 0);
        REQUIRE(matching == gc.patterns);

        // Hypothesis counts
        REQUIRE(result.tested == gc.tested);
        REQUIRE(result.eligible == gc.eligible);

        // Deterministic order, identical to the reference: the whole export text
        std::ostringstream text;
        PalExportWriter::write(text, result.patterns);
        REQUIRE(text.str() == readFile(referencePath));
      }
    }
}
