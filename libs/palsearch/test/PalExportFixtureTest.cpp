// PalExportFixtureTest.cpp - DESIGN.md 6, acceptance tests 2 and 3 on the golden PAL exports.
//
// Every pattern in each export is parsed with the existing priceactionlab parser, evaluated on
// the in-sample data, and simulated with the engine's OutcomeTable and PalTradeSimulator.
//
//   Test 2 (simulation, exact): Trades, CL, the traded side's win % (rounded half up, see
//          PalPercent.h) and the other side's (100 minus it) must equal PAL's for every pattern.
//   Test 3 (Index Date): with the delay removed, the ranking holds on its Index Date for every
//          pattern except those whose prices were tied on that date.
//
// Expected counts are from DESIGN.md 3.10 and reference/verify_export.py.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "ConditionPattern.h"
#include "IndexDate.h"
#include "OutcomeTable.h"
#include "PalAst.h"
#include "PalParseDriver.h"
#include "PalPercent.h"
#include "PalTradeSimulator.h"
#include "PriceMatrix.h"
#include "TimeSeriesCsvReader.h"

using namespace mkc_palsearch;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;

  /// A PL/PS value from the export, in hundredths of a percent (exact: at most two decimals).
  std::uint32_t hundredths(const decimal7& v)
  {
    return static_cast<std::uint32_t>(std::lround(num::to_double(v) * 100.0));
  }

  PriceMatrix loadPalData(const std::string& path)
  {
    mkc_timeseries::PALFormatCsvReader<num::DefaultNumber> reader(path);
    reader.readFile();
    return PriceMatrix::fromTimeSeries(*reader.getTimeSeries());
  }

  struct ExportCheck
  {
    std::size_t patterns = 0;
    std::size_t simulationMatches = 0;
    std::size_t holdsOnIndexDate = 0;
    std::size_t outcomeTables = 0;
    std::vector<std::string> mismatches;   // first few, for diagnostics
  };

  ExportCheck checkExport(const std::string& dataFile, const std::string& exportFile)
  {
    const PriceMatrix prices = loadPalData(kFixtureDir + "/" + dataFile);

    mkc_palast::PalParseDriver driver(kFixtureDir + "/" + exportFile);
    REQUIRE(driver.Parse() == 0);
    auto system = driver.getPalStrategies();

    // One OutcomeTable per (side, target, stop); the DIA export uses three combinations.
    std::map<std::tuple<Side, double, double>, std::unique_ptr<OutcomeTable>> tables;

    ExportCheck result;
    for (auto it = system->allPatternsBegin(); it != system->allPatternsEnd(); ++it)
      {
        const PriceActionLabPattern& ast = **it;
        const ConditionPattern pattern = ConditionPattern::fromAst(ast);
        ++result.patterns;

        auto key = std::make_tuple(pattern.side(), pattern.targetPercent(), pattern.stopPercent());
        auto& table = tables[key];
        if (!table)
          table = std::make_unique<OutcomeTable>(prices, pattern.side(), pattern.targetPercent(),
                                                 pattern.stopPercent());

        // Test 2: simulation
        const TradeStatistics stats =
          PalTradeSimulator::simulate(pattern.formationBars(prices), pattern.delay(), *table,
                                      mkc_palsearch::DelayBlockingRule::PalFormationBar);

        auto desc = ast.getPatternDescription();
        // PAL prints the traded side rounded half up, and the other side as 100 minus that.
        const std::uint32_t engineWin = palWinPercentHundredths(stats.wins, stats.trades);
        const bool isLong = pattern.side() == Side::Long;
        const std::uint32_t palTraded = hundredths(isLong ? *desc->getPercentLong() : *desc->getPercentShort());
        const std::uint32_t palOther = hundredths(isLong ? *desc->getPercentShort() : *desc->getPercentLong());
        const bool simulationOk = stats.trades == desc->numTrades() &&
                                  stats.maxConsecutiveLosses == desc->numConsecutiveLosses() &&
                                  engineWin == palTraded && 10000 - engineWin == palOther;
        if (simulationOk)
          ++result.simulationMatches;
        else if (result.mismatches.size() < 10)
          {
            std::ostringstream msg;
            msg << "Index " << desc->getpatternIndex() << " Index Date " << desc->getIndexDate()
                << ": PAL (Trades " << desc->numTrades() << ", win " << formatPalPercent(palTraded, false)
                << "/" << formatPalPercent(palOther, false)
                << ", CL " << desc->numConsecutiveLosses() << ") engine (Trades " << stats.trades
                << ", win " << formatPalPercent(engineWin, false) << ", CL "
                << stats.maxConsecutiveLosses << ")";
            result.mismatches.push_back(msg.str());
          }

        // Test 3: the undelayed ranking on the Index Date
        const IndexDate indexDate = IndexDate::fromValue(desc->getIndexDate());
        auto bar = indexDate.isIntraday() ? prices.findBar(indexDate.timestamp())
                                          : prices.findFirstBarOnDate(indexDate.date());
        REQUIRE(bar.has_value());
        if (pattern.withoutDelay().holdsAt(prices, *bar))
          ++result.holdsOnIndexDate;
      }

    result.outcomeTables = tables.size();
    return result;
  }

  std::string mismatchReport(const ExportCheck& r)
  {
    std::string out;
    for (const auto& m : r.mismatches)
      out += "\n  MISMATCH " + m;
    return out;
  }
}

TEST_CASE("PAL export DIA: simulation and Index Date (acceptance tests 2 and 3)", "[fixture][DIA]")
{
  const ExportCheck r = checkExport("DIA_IS.txt", "DIA_IR_1_1_Delay5.txt");

  REQUIRE(r.patterns == 12060);
  REQUIRE(r.outcomeTables == 3);            // long, short, and the short run with the long T/S
  INFO("first mismatches:" << mismatchReport(r));
  REQUIRE(r.simulationMatches == 12060);    // test 2
  REQUIRE(r.holdsOnIndexDate == 11817);     // test 3: the other 243 have tied prices
}

TEST_CASE("PAL export UNG: simulation and Index Date (acceptance tests 2 and 3)", "[fixture][UNG]")
{
  const ExportCheck r = checkExport("UNG_IS.txt", "UNG_Patterns_1_1_Delay5.txt");

  REQUIRE(r.patterns == 6240);
  REQUIRE(r.outcomeTables == 2);
  INFO("first mismatches:" << mismatchReport(r));
  REQUIRE(r.simulationMatches == 6240);     // test 2
  REQUIRE(r.holdsOnIndexDate == 5750);      // test 3: the other 490 have tied prices
}
