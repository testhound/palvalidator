// ConditionPatternTest.cpp - strict evaluation, delay handling, and reading parsed PAL patterns.

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include "ConditionPattern.h"
#include "PalAst.h"
#include "PalParseDriver.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using palsearch_test::Bar;
using palsearch_test::flat;
using palsearch_test::makePrices;

namespace
{
  PricePoint C(std::uint32_t offset) { return PricePoint{PriceField::Close, offset}; }
  PricePoint H(std::uint32_t offset) { return PricePoint{PriceField::High, offset}; }
  PricePoint L(std::uint32_t offset) { return PricePoint{PriceField::Low, offset}; }

  /// Writes `text` to a temporary file and parses it with the existing PAL parser.
  std::shared_ptr<PriceActionLabSystem> parsePal(const std::string& text)
  {
    const auto path = std::filesystem::temp_directory_path() /
                      ("palsearch_condition_pattern_test_" + std::to_string(::getpid()) + ".txt");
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

  const char* kLongPattern =
    "Code For Selected Patterns\n"
    "----------------------------------------------------------------------\n"
    " \n"
    "{File:TEST_IS.txt  Index:5  Index Date:20170215  PL:76.19%  PS:23.81%  Trades:42  CL:4}\n"
    "\n"
    "IF CLOSE OF 3 BARS AGO > CLOSE OF 4 DAYS AGO\n"
    "AND CLOSE OF 4 BARS AGO > HIGH OF 5 BARS AGO\n"
    "AND HIGH OF 5 BARS AGO > LOW OF 3 BARS AGO\n"
    "THEN BUY NEXT BAR ON THE OPEN WITH\n"
    "PROFIT TARGET AT ENTRY PRICE + 1.08202 %\n"
    "AND STOP LOSS AT ENTRY PRICE - 1.394308 %\n"
    "----------------------------------------------------------------------\n"
    " \n";

  const char* kShortPattern =
    "{File:TEST_IS.txt  Index:7  Index Date:20170214  PL:33%  PS:67.00%  Trades:12  CL:2}\n"
    "\n"
    "IF HIGH OF 0 BARS AGO > HIGH OF 1 BARS AGO\n"
    "AND HIGH OF 1 BARS AGO > LOW OF 0 BARS AGO\n"
    "THEN SELL NEXT BAR ON THE OPEN WITH\n"
    "PROFIT TARGET AT ENTRY PRICE - 1.197429 %\n"
    "AND STOP LOSS AT ENTRY PRICE + 1.211169 %\n"
    "----------------------------------------------------------------------\n";
}

TEST_CASE("ConditionPattern evaluates with strict '>'; equal prices do not fire", "[ConditionPattern]")
{
  // C0 > C1 > C2 (closes rising)
  ConditionPattern p(Side::Long, 1.0, 1.0, {{C(0), C(1)}, {C(1), C(2)}});
  auto prices = makePrices({flat(1), flat(2), flat(3), flat(3), flat(4), flat(5)});

  REQUIRE_FALSE(p.holdsAt(prices, 0));   // before maxOffset
  REQUIRE_FALSE(p.holdsAt(prices, 1));
  REQUIRE(p.holdsAt(prices, 2));         // 3 > 2 > 1
  REQUIRE_FALSE(p.holdsAt(prices, 3));   // 3 > 3 fails
  REQUIRE_FALSE(p.holdsAt(prices, 4));   // 4 > 3 > 3 fails
  REQUIRE(p.holdsAt(prices, 5));         // 5 > 4 > 3
  REQUIRE(p.firingBars(prices) == std::vector<std::uint32_t>{2, 5});
}

TEST_CASE("ConditionPattern delay, maxOffset, withoutDelay and formation bars", "[ConditionPattern]")
{
  // The ranking C0 > C1 > C2 delayed by 2: C2 > C3 > C4
  ConditionPattern delayed(Side::Long, 1.0, 1.0, {{C(2), C(3)}, {C(3), C(4)}});
  REQUIRE(delayed.delay() == 2);
  REQUIRE(delayed.maxOffset() == 4);
  REQUIRE(delayed.isChain());

  ConditionPattern undelayed = delayed.withoutDelay();
  REQUIRE(undelayed.delay() == 0);
  REQUIRE(undelayed.maxOffset() == 2);
  REQUIRE(undelayed.conditions()[0] == GreaterThanCondition{C(0), C(1)});
  REQUIRE(undelayed.conditions()[1] == GreaterThanCondition{C(1), C(2)});

  auto prices = makePrices({flat(1), flat(2), flat(3), flat(3), flat(4), flat(5), flat(5), flat(5)});
  // undelayed fires on 2 and 5; delayed fires two bars later
  REQUIRE(undelayed.firingBars(prices) == std::vector<std::uint32_t>{2, 5});
  REQUIRE(delayed.firingBars(prices) == std::vector<std::uint32_t>{4, 7});
  REQUIRE(delayed.formationBars(prices) == std::vector<std::uint32_t>{2, 5});
}

TEST_CASE("ConditionPattern::isChain", "[ConditionPattern]")
{
  REQUIRE(ConditionPattern(Side::Long, 1, 1, {{H(0), L(1)}, {L(1), C(2)}}).isChain());
  REQUIRE_FALSE(ConditionPattern(Side::Long, 1, 1, {{H(0), L(1)}, {C(1), C(2)}}).isChain());
}

TEST_CASE("ConditionPattern rejects empty patterns and non-positive percentages", "[ConditionPattern]")
{
  REQUIRE_THROWS_AS(ConditionPattern(Side::Long, 1, 1, {}), std::invalid_argument);
  REQUIRE_THROWS_AS(ConditionPattern(Side::Long, 0, 1, {{C(0), C(1)}}), std::invalid_argument);
  REQUIRE_THROWS_AS(ConditionPattern(Side::Long, 1, 0, {{C(0), C(1)}}), std::invalid_argument);
}

TEST_CASE("ConditionPattern::fromAst reads a parsed long pattern (BARS and DAYS AGO)", "[ConditionPattern]")
{
  auto system = parsePal(kLongPattern);
  REQUIRE(system->getNumPatterns() == 1);

  auto p = ConditionPattern::fromAst(**system->allPatternsBegin());
  REQUIRE(p.side() == Side::Long);
  REQUIRE(p.targetPercent() == 1.08202);
  REQUIRE(p.stopPercent() == 1.394308);
  REQUIRE(p.conditions().size() == 3);
  REQUIRE(p.conditions()[0] == GreaterThanCondition{C(3), C(4)});
  REQUIRE(p.conditions()[1] == GreaterThanCondition{C(4), H(5)});
  REQUIRE(p.conditions()[2] == GreaterThanCondition{H(5), L(3)});
  REQUIRE(p.isChain());
  REQUIRE(p.delay() == 3);
  REQUIRE(p.maxOffset() == 5);
}

TEST_CASE("ConditionPattern::fromAst reads a parsed short pattern", "[ConditionPattern]")
{
  auto system = parsePal(kShortPattern);
  REQUIRE(system->getNumPatterns() == 1);

  auto p = ConditionPattern::fromAst(**system->allPatternsBegin());
  REQUIRE(p.side() == Side::Short);
  REQUIRE(p.targetPercent() == 1.197429);
  REQUIRE(p.stopPercent() == 1.211169);
  REQUIRE(p.conditions().size() == 2);
  REQUIRE(p.conditions()[0] == GreaterThanCondition{H(0), H(1)});
  REQUIRE(p.conditions()[1] == GreaterThanCondition{H(1), L(0)});
  REQUIRE(p.delay() == 0);
}
