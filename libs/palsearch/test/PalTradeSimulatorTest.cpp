// PalTradeSimulatorTest.cpp - DESIGN.md 3.6 rules 5-7 (one position at a time, delay-aware).

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "PalTradeSimulator.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using palsearch_test::Bar;
using palsearch_test::flat;
using palsearch_test::makePrices;

namespace
{
  constexpr auto kPal = mkc_palsearch::DelayBlockingRule::PalFormationBar;
}

namespace
{
  // 20 flat bars at 100 with three events (long, target 25% -> 125, stop 12.5% -> 87.5):
  //   bar 5:  High 130 -> every open trade wins on bar 5
  //   bar 10: Low 80   -> every open trade loses on bar 10
  //   bar 15: Low 80   -> every open trade loses on bar 15
  // Resulting outcome of a signal on bar t (entry Open[t+1] = 100):
  //   t = 0..4   win,  exit 5
  //   t = 5..9   loss, exit 10
  //   t = 10..14 loss, exit 15
  //   t = 15..19 unresolved
  PriceMatrix eventSeries()
  {
    std::vector<Bar> bars(20, flat(100));
    bars[5] = Bar{100, 130, 100, 100};
    bars[10] = Bar{100, 100, 80, 100};
    bars[15] = Bar{100, 100, 80, 100};
    return makePrices(bars);
  }
}

TEST_CASE("Event series outcomes are as documented", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);
  for (std::size_t t = 0; t < 20; ++t)
    {
      INFO("signal bar " << t);
      if (t <= 4)
        { REQUIRE(table.outcome(t) == TradeOutcome::Win);  REQUIRE(table.exitBar(t) == 5); }
      else if (t <= 9)
        { REQUIRE(table.outcome(t) == TradeOutcome::Loss); REQUIRE(table.exitBar(t) == 10); }
      else if (t <= 14)
        { REQUIRE(table.outcome(t) == TradeOutcome::Loss); REQUIRE(table.exitBar(t) == 15); }
      else
        REQUIRE(table.outcome(t) == TradeOutcome::Unresolved);
    }
}

TEST_CASE("Delay 0: one position at a time; a signal on the exit bar is taken", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);

  // 0 -> win, exit 5.  2 blocked.  5 (= exit bar) taken -> loss, exit 10.
  // 10 (= exit bar) taken -> loss, exit 15.  12 blocked.  16 unresolved (not counted).
  auto stats = PalTradeSimulator::simulate({0, 2, 5, 10, 12, 16}, 0, table, kPal);
  REQUIRE(stats.trades == 3);
  REQUIRE(stats.wins == 1);
  REQUIRE(stats.losses() == 2);
  REQUIRE(stats.maxConsecutiveLosses == 2);
  REQUIRE(stats.winPercent() == 100.0 * 1.0 / 3.0);
}

TEST_CASE("Delay d: blocking uses the formation bar, not the signal bar", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);

  SECTION("formation bar before the previous exit is blocked even when the signal bar is not")
  {
    // d = 2. f=0 -> signal 2 -> win, exit 5.
    // f=3 -> signal 5: the position is flat on bar 5, but the formation bar 3 < exit 5: blocked.
    // f=4 -> blocked likewise.  f=9 -> signal 11 -> loss, exit 15.
    auto stats = PalTradeSimulator::simulate({0, 3, 4, 9}, 2, table, kPal);
    REQUIRE(stats.trades == 2);
    REQUIRE(stats.wins == 1);
    REQUIRE(stats.maxConsecutiveLosses == 1);
  }
  SECTION("formation bar equal to the previous exit bar is allowed")
  {
    // f=0 -> win, exit 5.  f=5 -> signal 7 -> loss, exit 10.
    auto stats = PalTradeSimulator::simulate({0, 5}, 2, table, kPal);
    REQUIRE(stats.trades == 2);
    REQUIRE(stats.wins == 1);
  }
}

TEST_CASE("Signals past the end of the data are ignored", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);

  // f=17, d=3 -> signal 20, beyond the last bar (19)
  auto stats = PalTradeSimulator::simulate({0, 17}, 3, table, kPal);
  REQUIRE(stats.trades == 1);   // only f=0 (signal 3 -> win)
  REQUIRE(stats.wins == 1);
}

TEST_CASE("An unresolved trade is not counted and does not block later signals", "[PalTradeSimulator]")
{
  // Signal 0: entry 100 (bar 1), target 125, stop 87.5 -> never exits (unresolved).
  // Signal 1: entry 120 (bar 2), target 150, stop 105 -> bar 3 low 104 -> loss.
  auto prices = makePrices({flat(100), flat(100), Bar{120, 121, 119, 120}, Bar{110, 112, 104, 110}});
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);
  REQUIRE(table.outcome(0) == TradeOutcome::Unresolved);
  REQUIRE(table.outcome(1) == TradeOutcome::Loss);

  auto stats = PalTradeSimulator::simulate({0, 1}, 0, table, kPal);
  REQUIRE(stats.trades == 1);
  REQUIRE(stats.wins == 0);
  REQUIRE(stats.maxConsecutiveLosses == 1);
}

TEST_CASE("Maximum consecutive losses is the longest losing run", "[PalTradeSimulator]")
{
  // Alternate win/loss events so each trade's outcome is chosen by the next event bar.
  // Pattern of trade results: L W L L L W L  -> longest run 3.
  std::vector<Bar> bars;
  const std::string results = "LWLLLWL";
  for (char r : results)
    {
      bars.push_back(flat(100));                         // signal bar
      bars.push_back(flat(100));                         // entry bar (open 100)
      bars.push_back(r == 'W' ? Bar{100, 130, 100, 100}  // exit bar
                              : Bar{100, 100, 80, 100});
    }
  bars.push_back(flat(100));
  auto prices = makePrices(bars);
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);

  std::vector<std::uint32_t> formation;
  for (std::size_t i = 0; i < results.size(); ++i)
    formation.push_back(static_cast<std::uint32_t>(3 * i));   // signal on each triple's first bar

  auto stats = PalTradeSimulator::simulate(formation, 0, table, kPal);
  REQUIRE(stats.trades == 7);
  REQUIRE(stats.wins == 2);
  REQUIRE(stats.maxConsecutiveLosses == 3);
}

TEST_CASE("No firing bars gives empty statistics", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);
  auto stats = PalTradeSimulator::simulate(std::vector<std::uint32_t>{}, 0, table, kPal);
  REQUIRE(stats.trades == 0);
  REQUIRE(stats.winPercent() == 0.0);
}

TEST_CASE("SignalBar: a delayed signal is taken once flat on the signal bar", "[PalTradeSimulator]")
{
  auto prices = eventSeries();
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);

  // Delay 2. Formation 0 -> signal 2: win, exit 5. Formation 3 -> signal 5 = the exit bar.
  // PalFormationBar blocks it (formation 3 < exit 5); SignalBar takes it (loss, exit 10).
  const std::vector<std::uint32_t> formation{0, 3};
  const auto pal = PalTradeSimulator::simulate(formation, 2, table, kPal);
  REQUIRE(pal.trades == 1);
  REQUIRE(pal.wins == 1);

  const auto signal = PalTradeSimulator::simulate(formation, 2, table, DelayBlockingRule::SignalBar);
  REQUIRE(signal.trades == 2);
  REQUIRE(signal.wins == 1);
  REQUIRE(signal.maxConsecutiveLosses == 1);

  // Delay 0: the two rules are the same.
  const std::vector<std::uint32_t> undelayed{0, 2, 5, 10, 12, 16};
  REQUIRE(PalTradeSimulator::simulate(undelayed, 0, table, kPal) ==
          PalTradeSimulator::simulate(undelayed, 0, table, DelayBlockingRule::SignalBar));
}

TEST_CASE("SignalBar: a trade open at the end of the data blocks later signals", "[PalTradeSimulator]")
{
  // Long, target 25%, stop 12.5%.
  //   Signal 1: entry Open[2] = 100, target 125, stop 87.5: never reached (unresolved).
  //   Signal 4: entry Open[5] = 110, stop 96.25: Low 95 on bar 7 -> loss, exit 7.
  std::vector<Bar> bars(10, flat(100));
  bars[5] = flat(110);
  bars[6] = flat(110);
  bars[7] = Bar{110, 110, 95, 100};
  auto prices = makePrices(bars);
  OutcomeTable table(prices, Side::Long, 25.0, 12.5);
  REQUIRE(table.outcome(1) == TradeOutcome::Unresolved);
  REQUIRE(table.outcome(4) == TradeOutcome::Loss);

  // PAL (rule 5): the unresolved trade is not counted and does not block.
  const auto pal = PalTradeSimulator::simulate({1, 4}, 0, table, kPal);
  REQUIRE(pal.trades == 1);
  REQUIRE(pal.wins == 0);

  // SignalBar: the position stays open to the end of the data, as in the backtester.
  const auto signal = PalTradeSimulator::simulate({1, 4}, 0, table, DelayBlockingRule::SignalBar);
  REQUIRE(signal.trades == 0);
}
