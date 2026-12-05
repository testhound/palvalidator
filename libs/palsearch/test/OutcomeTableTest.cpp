// OutcomeTableTest.cpp - DESIGN.md 3.6 rules 1-5.
//
// Target 25% and stop 12.5% keep every target/stop price exactly representable
// (entry 100: long target 125, long stop 87.5; short target 75, short stop 112.5),
// so boundary cases (Low == stop, High == target) are tested exactly.

#include <catch2/catch_test_macros.hpp>

#include "OutcomeTable.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using palsearch_test::Bar;
using palsearch_test::flat;
using palsearch_test::makePrices;

namespace
{
  constexpr double kTarget = 25.0;
  constexpr double kStop = 12.5;
}

TEST_CASE("OutcomeTable long: target hit after the entry bar is a win", "[OutcomeTable]")
{
  // signal bar 0, entry at Open[1] = 100, target 125 reached on bar 2
  auto prices = makePrices({flat(100), Bar{100, 110, 95, 105}, Bar{105, 125, 100, 120}, flat(120)});
  OutcomeTable table(prices, Side::Long, kTarget, kStop);

  REQUIRE(table.size() == 4);
  REQUIRE(table.outcome(0) == TradeOutcome::Win);
  REQUIRE(table.exitBar(0) == 2);   // High == target counts as hit
}

TEST_CASE("OutcomeTable long: stop hit is a loss; Low == stop counts", "[OutcomeTable]")
{
  auto prices = makePrices({flat(100), Bar{100, 110, 95, 105}, Bar{105, 106, 87.5, 90}, flat(90)});
  OutcomeTable table(prices, Side::Long, kTarget, kStop);

  REQUIRE(table.outcome(0) == TradeOutcome::Loss);
  REQUIRE(table.exitBar(0) == 2);
}

TEST_CASE("OutcomeTable: exits are checked on the entry bar itself", "[OutcomeTable]")
{
  // entry bar 1 opens at 100 and trades up to 126 on the same bar
  auto prices = makePrices({flat(100), Bar{100, 126, 99, 120}, flat(120)});
  OutcomeTable table(prices, Side::Long, kTarget, kStop);

  REQUIRE(table.outcome(0) == TradeOutcome::Win);
  REQUIRE(table.exitBar(0) == 1);
}

TEST_CASE("OutcomeTable: target and stop on the same bar is a loss", "[OutcomeTable]")
{
  auto prices = makePrices({flat(100), Bar{100, 110, 95, 105}, Bar{105, 130, 80, 100}, flat(100)});

  SECTION("long")
  {
    OutcomeTable table(prices, Side::Long, kTarget, kStop);
    REQUIRE(table.outcome(0) == TradeOutcome::Loss);
    REQUIRE(table.exitBar(0) == 2);
  }
  SECTION("short")
  {
    OutcomeTable table(prices, Side::Short, kTarget, kStop);
    REQUIRE(table.outcome(0) == TradeOutcome::Loss);
    REQUIRE(table.exitBar(0) == 2);
  }
}

TEST_CASE("OutcomeTable: trades without an exit are unresolved", "[OutcomeTable]")
{
  auto prices = makePrices({flat(100), Bar{100, 110, 95, 105}, Bar{105, 112, 100, 110}});
  OutcomeTable table(prices, Side::Long, kTarget, kStop);

  REQUIRE(table.outcome(0) == TradeOutcome::Unresolved);
  REQUIRE(table.exitBar(0) == table.size());
  // the last bar has no next bar to enter on
  REQUIRE(table.outcome(2) == TradeOutcome::Unresolved);
  REQUIRE(table.exitBar(2) == table.size());
}

TEST_CASE("OutcomeTable short: mirrored target and stop", "[OutcomeTable]")
{
  SECTION("target: Low == entry * (1 - T/100) is a win")
  {
    auto prices = makePrices({flat(100), Bar{100, 105, 90, 95}, Bar{95, 100, 75, 80}, flat(80)});
    OutcomeTable table(prices, Side::Short, kTarget, kStop);
    REQUIRE(table.outcome(0) == TradeOutcome::Win);
    REQUIRE(table.exitBar(0) == 2);
  }
  SECTION("stop: High == entry * (1 + S/100) is a loss")
  {
    auto prices = makePrices({flat(100), Bar{100, 105, 90, 95}, Bar{95, 112.5, 90, 110}, flat(110)});
    OutcomeTable table(prices, Side::Short, kTarget, kStop);
    REQUIRE(table.outcome(0) == TradeOutcome::Loss);
    REQUIRE(table.exitBar(0) == 2);
  }
}

TEST_CASE("OutcomeTable: entry is the next bar's open, not the signal bar's close", "[OutcomeTable]")
{
  // The signal bar closes at 80. An entry at that close would have its target (100) hit on
  // bar 1 (High 110). The real entry is Open[1] = 100 (target 125, stop 87.5): bar 1 does not
  // exit it, bar 2 reaches the target (its low of 88 stays above the stop).
  auto prices = makePrices({Bar{100, 100, 80, 80}, Bar{100, 110, 95, 105}, Bar{105, 125, 88, 120}});
  OutcomeTable table(prices, Side::Long, kTarget, kStop);
  REQUIRE(table.outcome(0) == TradeOutcome::Win);
  REQUIRE(table.exitBar(0) == 2);
}

TEST_CASE("OutcomeTable rejects non-positive percentages", "[OutcomeTable]")
{
  auto prices = makePrices({flat(100), flat(100)});
  REQUIRE_THROWS_AS(OutcomeTable(prices, Side::Long, 0.0, kStop), std::invalid_argument);
  REQUIRE_THROWS_AS(OutcomeTable(prices, Side::Long, kTarget, -1.0), std::invalid_argument);
}
