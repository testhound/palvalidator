// PalExportWriterTest.cpp - PAL export text (DESIGN.md 3.9) on synthetic patterns.

#include <catch2/catch_test_macros.hpp>

#include <sstream>
#include <stdexcept>
#include <string>

#include "PalExportFormat.h"
#include "PalExportWriter.h"

using namespace mkc_palsearch;

namespace
{
  num::DefaultNumber D(const std::string& text) { return num::DefaultNumber(text); }

  PricePoint C(std::uint32_t o) { return PricePoint{PriceField::Close, o}; }
  PricePoint H(std::uint32_t o) { return PricePoint{PriceField::High, o}; }
  PricePoint L(std::uint32_t o) { return PricePoint{PriceField::Low, o}; }
  PricePoint O(std::uint32_t o) { return PricePoint{PriceField::Open, o}; }

  DiscoveredPattern longPattern()
  {
    DiscoveredPattern p;
    p.sourceFile = "DIA_IS.txt";
    p.index = 5;
    p.indexDate = IndexDate::fromValue(20170215);
    p.side = Side::Long;
    p.targetPercent = D("1.08202");
    p.stopPercent = D("1.394308");
    p.conditions = {{C(3), C(4)}, {C(4), H(5)}, {H(5), L(3)}};
    p.trades = 42;
    p.winPercentHundredths = 7619;
    p.maxConsecutiveLosses = 4;
    return p;
  }

  const std::string kSeparator(130, '-');
}

TEST_CASE("Writer formats a long pattern block exactly", "[PalExportWriter]")
{
  const std::string expected =
    "{File:DIA_IS.txt  Index:5  Index Date:20170215  PL:76.19%  PS:23.81%  Trades:42  CL:4}\n"
    "\n"
    "IF CLOSE OF 3 BARS AGO > CLOSE OF 4 BARS AGO\n"
    "AND CLOSE OF 4 BARS AGO > HIGH OF 5 BARS AGO\n"
    "AND HIGH OF 5 BARS AGO > LOW OF 3 BARS AGO\n"
    "THEN BUY NEXT BAR ON THE OPEN WITH\n"
    "PROFIT TARGET AT ENTRY PRICE + 1.08202 %\n"
    "AND STOP LOSS AT ENTRY PRICE - 1.394308 %\n" +
    kSeparator + "\n \n";
  REQUIRE(PalExportWriter::formatPattern(longPattern()) == expected);
}

TEST_CASE("Writer formats a short pattern block exactly", "[PalExportWriter]")
{
  DiscoveredPattern p = longPattern();
  p.side = Side::Short;
  p.targetPercent = D("1.197429");
  p.stopPercent = D("1.211169");
  p.conditions = {{O(0), C(1)}, {C(1), O(1)}};
  p.winPercentHundredths = 8000;   // PS 80.00, PL 20

  const std::string expected =
    "{File:DIA_IS.txt  Index:5  Index Date:20170215  PL:20%  PS:80.00%  Trades:42  CL:4}\n"
    "\n"
    "IF OPEN OF 0 BARS AGO > CLOSE OF 1 BARS AGO\n"
    "AND CLOSE OF 1 BARS AGO > OPEN OF 1 BARS AGO\n"
    "THEN SELL NEXT BAR ON THE OPEN WITH\n"
    "PROFIT TARGET AT ENTRY PRICE - 1.197429 %\n"
    "AND STOP LOSS AT ENTRY PRICE + 1.211169 %\n" +
    kSeparator + "\n \n";
  REQUIRE(PalExportWriter::formatPattern(p) == expected);
}

TEST_CASE("PL/PS: traded side two decimals, other side 100 minus it, trimmed", "[PalExportWriter]")
{
  DiscoveredPattern p = longPattern();

  p.winPercentHundredths = 7600;
  REQUIRE(PalExportWriter::formatDescription(p).find("PL:76.00%  PS:24%") != std::string::npos);

  p.winPercentHundredths = 7620;
  REQUIRE(PalExportWriter::formatDescription(p).find("PL:76.20%  PS:23.8%") != std::string::npos);

  p.winPercentHundredths = 7813;   // 25/32, rounded half up
  REQUIRE(PalExportWriter::formatDescription(p).find("PL:78.13%  PS:21.87%") != std::string::npos);

  p.winPercentHundredths = 10000;
  REQUIRE(PalExportWriter::formatDescription(p).find("PL:100.00%  PS:0%") != std::string::npos);

  p.side = Side::Short;
  p.winPercentHundredths = 7813;
  REQUIRE(PalExportWriter::formatDescription(p).find("PL:21.87%  PS:78.13%") != std::string::npos);
}

TEST_CASE("Target and stop are printed exactly, without trailing zeros", "[PalExportFormat]")
{
  using pal_export::formatPercentValue;
  REQUIRE(formatPercentValue(D("1.08202")) == "1.08202");
  REQUIRE(formatPercentValue(D("2.9257312")) == "2.9257312");
  REQUIRE(formatPercentValue(D("0.00000001")) == "0.00000001");
  REQUIRE(formatPercentValue(D("2.50")) == "2.5");
  REQUIRE(formatPercentValue(D("3")) == "3");
  REQUIRE(formatPercentValue(D("12.25")) == "12.25");
  REQUIRE_THROWS_AS(formatPercentValue(D("0")), std::invalid_argument);
}

TEST_CASE("Intraday Index Date is written YYYYMMDDTHHMMSS", "[PalExportWriter]")
{
  DiscoveredPattern p = longPattern();
  p.indexDate = IndexDate::fromValue(20170215093000ULL);
  REQUIRE(PalExportWriter::formatDescription(p).find("Index Date:20170215T093000  ") != std::string::npos);
}

TEST_CASE("A complete export: title, separator, one-space line, then blocks", "[PalExportWriter]")
{
  std::ostringstream out;
  PalExportWriter::write(out, {longPattern(), longPattern()});
  const std::string header = "Code For Selected Patterns\n" + kSeparator + "\n \n";
  const std::string block = PalExportWriter::formatPattern(longPattern());
  REQUIRE(out.str() == header + block + block);

  std::ostringstream empty;
  PalExportWriter::write(empty, {});
  REQUIRE(empty.str() == header);
}

TEST_CASE("Writer rejects patterns the parser could not read back", "[PalExportWriter]")
{
  SECTION("file names")
  {
    for (const char* bad : {"", "DIA IS.txt", "DIA\tIS.txt", "DIA_IS.txt\r", "DIA\nIS.txt"})
      {
        INFO(bad);
        DiscoveredPattern p = longPattern();
        p.sourceFile = bad;
        REQUIRE_THROWS_AS(PalExportWriter::formatPattern(p), std::invalid_argument);
      }
    for (const char* good : {"DIA_IS.txt", "BRK-B_IS.txt", "^GSPC_IS.txt", "1QQQ_IS.txt", "DIA_IS",
                             "data/DIA_IS.txt", "ES#F_IS.txt"})
      {
        INFO(good);
        REQUIRE(pal_export::isParsableFileName(good));
      }
  }
  SECTION("not a chain")
  {
    DiscoveredPattern p = longPattern();
    p.conditions = {{C(0), C(1)}, {C(2), C(3)}};
    REQUIRE_THROWS_AS(PalExportWriter::formatPattern(p), std::invalid_argument);
  }
  SECTION("no conditions")
  {
    DiscoveredPattern p = longPattern();
    p.conditions.clear();
    REQUIRE_THROWS_AS(PalExportWriter::formatPattern(p), std::invalid_argument);
  }
  SECTION("win percentage above 100")
  {
    DiscoveredPattern p = longPattern();
    p.winPercentHundredths = 10001;
    REQUIRE_THROWS_AS(PalExportWriter::formatPattern(p), std::invalid_argument);
  }
}

TEST_CASE("DiscoveredPattern delay and PL/PS", "[DiscoveredPattern]")
{
  DiscoveredPattern p = longPattern();
  REQUIRE(p.delay() == 3);
  REQUIRE(p.percentLongHundredths() == 7619);
  REQUIRE(p.percentShortHundredths() == 2381);
  p.side = Side::Short;
  REQUIRE(p.percentLongHundredths() == 2381);
  REQUIRE(p.percentShortHundredths() == 7619);
}
