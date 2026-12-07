// PalIndexDateTest.cpp - Index Date parsing: daily YYYYMMDD and intraday YYYYMMDDTHHMMSS.
//
// An intraday Index Date is written YYYYMMDDTHHMMSS in a PAL export and stored as the
// 64-bit integer YYYYMMDDHHMMSS (docs/pal-replacement, SURVEY.md 7).

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include "PalAst.h"
#include "PalParseDriver.h"

namespace
{
  std::shared_ptr<PriceActionLabSystem> parseText(const std::string& text)
  {
    const auto path = std::filesystem::temp_directory_path() /
                      ("pal_index_date_test_" + std::to_string(::getpid()) + ".txt");
    {
      std::ofstream out(path);
      out << text;
    }
    mkc_palast::PalParseDriver driver(path.string());
    const int rc = driver.Parse();
    std::filesystem::remove(path);
    REQUIRE(rc == 0);
    return driver.getPalStrategies();
  }

  std::string patternWithIndexDate(const std::string& indexDate)
  {
    return "{File:SPY_IS.txt  Index:12  Index Date:" + indexDate +
           "  PL:62.50%  PS:37.5%  Trades:16  CL:2}\n"
           "\n"
           "IF CLOSE OF 0 BARS AGO > CLOSE OF 1 BARS AGO\n"
           "AND CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"
           "THEN BUY NEXT BAR ON THE OPEN WITH\n"
           "PROFIT TARGET AT ENTRY PRICE + 0.25 %\n"
           "AND STOP LOSS AT ENTRY PRICE - 0.3 %\n"
           "--------------------------------------------------\n";
  }
}

TEST_CASE("Daily Index Date YYYYMMDD", "[PalParseDriver][IndexDate]")
{
  auto system = parseText(patternWithIndexDate("20170215"));
  REQUIRE(system->getNumPatterns() == 1);
  auto pattern = *system->allPatternsBegin();
  REQUIRE(pattern->getIndexDate() == 20170215ULL);
  REQUIRE(pattern->getPatternDescription()->getIndexDate() == 20170215ULL);
}

TEST_CASE("Intraday Index Date YYYYMMDDTHHMMSS", "[PalParseDriver][IndexDate]")
{
  auto system = parseText(patternWithIndexDate("20170215T093000") +
                          patternWithIndexDate("20231231T235959"));
  REQUIRE(system->getNumPatterns() == 2);

  auto it = system->allPatternsBegin();
  REQUIRE((*it)->getIndexDate() == 20170215093000ULL);
  ++it;
  REQUIRE((*it)->getIndexDate() == 20231231235959ULL);

  // the rest of the description is unaffected
  auto desc = (*system->allPatternsBegin())->getPatternDescription();
  REQUIRE(desc->getFileName() == "SPY_IS.txt");
  REQUIRE(desc->getpatternIndex() == 12);
  REQUIRE(desc->numTrades() == 16);
  REQUIRE(desc->numConsecutiveLosses() == 2);
}

TEST_CASE("Daily and intraday Index Dates give different pattern hashes", "[PalParseDriver][IndexDate]")
{
  auto daily = *parseText(patternWithIndexDate("20170215"))->allPatternsBegin();
  auto intraday = *parseText(patternWithIndexDate("20170215T093000"))->allPatternsBegin();
  REQUIRE(daily->hashCode() != intraday->hashCode());
}
