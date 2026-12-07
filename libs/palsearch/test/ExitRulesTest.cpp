// ExitRulesTest.cpp - same-day exits, the maximum holding period, and the nominal profitability
// and profit factor of time exits (DESIGN.md 3.6, 3.7, 8.6). Acceptance test 10 checks all of it
// against the backtester; these cases pin the rules.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "AcceptanceFilter.h"
#include "ExitPriceRounding.h"
#include "OutcomeTable.h"
#include "PalTradeSimulator.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using namespace palsearch_test;
using Catch::Matchers::WithinAbs;

namespace
{
  constexpr ExitRules kNoSameDay{false, 0};
  ExitRules hold(std::uint32_t n, bool sameDay = false) { return ExitRules{sameDay, n}; }
}

TEST_CASE("Same-day exits: the entry bar counts only with them", "[ExitRules]")
{
  // Long, T 10% (target 110), S 10% (stop 90). Signal 0, entry Open[1] = 100; bar 1 reaches 115.
  std::vector<Bar> bars(8, flat(100));
  bars[1] = Bar{100, 115, 100, 100};
  bars[5] = Bar{100, 100, 85, 100};
  const auto prices = makePrices(bars);

  const OutcomeTable pal(prices, Side::Long, 10.0, 10.0);   // PAL: same-day exits
  CHECK(pal.exitRules() == ExitRules::pal());
  CHECK(pal.outcome(0) == TradeOutcome::Win);
  CHECK(pal.exitBar(0) == 1);
  CHECK(pal.exitKind(0) == ExitKind::Target);
  CHECK(pal.profitUnits(0) == 1.0);

  // Without them, checking starts on bar 2: the stop on bar 5.
  const OutcomeTable later(prices, Side::Long, 10.0, 10.0, kNoSameDay);
  CHECK(later.outcome(0) == TradeOutcome::Loss);
  CHECK(later.exitBar(0) == 5);
  CHECK(later.exitKind(0) == ExitKind::Stop);
  CHECK(later.profitUnits(0) == -1.0);
}

TEST_CASE("Maximum holding period: a time exit at the open after N bars", "[ExitRules]")
{
  // Long, T 10%, S 10%. Signal 0, entry Open[1] = 100. With N = 2 and no same-day exits the stop
  // and target are active on bars 2 and 3; a trade still open exits at Open[4].
  auto table = [](std::vector<Bar> bars, Side side, ExitRules rules) {
    return OutcomeTable(makePrices(bars), side, 10.0, 10.0, rules);
  };
  std::vector<Bar> base(8, flat(100));

  SECTION("a gain: a win, in units of T")
  {
    auto bars = base;
    bars[4] = Bar{104, 200, 104, 104};   // the target level on bar 4 is not active any more
    const auto t = table(bars, Side::Long, hold(2));
    CHECK(t.outcome(0) == TradeOutcome::Win);
    CHECK(t.exitKind(0) == ExitKind::Time);
    CHECK(t.exitBar(0) == 4);
    CHECK_THAT(t.profitUnits(0), WithinAbs(0.4, 1e-12));
  }
  SECTION("a loss, in units of S; the short side mirrored")
  {
    auto bars = base;
    bars[4] = flat(97);
    const auto l = table(bars, Side::Long, hold(2));
    CHECK(l.outcome(0) == TradeOutcome::Loss);
    CHECK(l.exitKind(0) == ExitKind::Time);
    CHECK_THAT(l.profitUnits(0), WithinAbs(-0.3, 1e-12));
    const auto s = table(bars, Side::Short, hold(2));
    CHECK(s.outcome(0) == TradeOutcome::Win);
    CHECK_THAT(s.profitUnits(0), WithinAbs(0.3, 1e-12));
  }
  SECTION("an exit at exactly the entry price is a loss (the backtester needs a return > 0)")
  {
    const auto t = table(base, Side::Long, hold(2));
    CHECK(t.outcome(0) == TradeOutcome::Loss);
    CHECK(t.exitKind(0) == ExitKind::Time);
    CHECK(t.profitUnits(0) == 0.0);
  }
  SECTION("the last bar of the holding period still has the stop and target")
  {
    auto bars = base;
    bars[3] = Bar{100, 111, 100, 100};
    const auto t = table(bars, Side::Long, hold(2));
    CHECK(t.exitKind(0) == ExitKind::Target);
    CHECK(t.exitBar(0) == 3);
  }
  SECTION("with same-day exits the entry bar is one of the N + 1 checked bars")
  {
    auto bars = base;
    bars[1] = Bar{100, 100, 89, 100};
    CHECK(table(bars, Side::Long, hold(2, true)).exitKind(0) == ExitKind::Stop);
    CHECK(table(bars, Side::Long, hold(2, false)).exitKind(0) == ExitKind::Time);
  }
  SECTION("no bar for the time exit: unresolved")
  {
    const std::vector<Bar> bars(4, flat(100));   // bars 0..3; the time exit would be on bar 4
    const auto t = table(bars, Side::Long, hold(2));
    CHECK(t.outcome(0) == TradeOutcome::Unresolved);
    CHECK(t.exitKind(0) == ExitKind::None);
    CHECK(t.exitBar(0) == 4);
  }
}

TEST_CASE("Rounded exits without same-day exits: the first order is placed on the entry bar", "[ExitRules]")
{
  // DIA long from 100, T 1.08202% (101.0625 at 1/16), S 5% (95). Entry 2001-04-06, the last
  // fractional day; its high 101.07 reaches the target, which counts only with same-day exits.
  // Without them the first orders, placed on the entry bar at 1/16, can fill on 04-09.
  using boost::posix_time::ptime;
  using boost::gregorian::date;
  const std::vector<ptime> ts{ptime(date(2001, 4, 5)), ptime(date(2001, 4, 6)), ptime(date(2001, 4, 9)),
                              ptime(date(2001, 4, 10))};
  const PriceMatrix prices(ts, {100, 100, 100, 100}, {100, 101.07, 101.07, 100}, {100, 100, 100, 90},
                           {100, 100, 100, 100});
  using Num = num::DefaultNumber;
  const ExitPriceRounding dia("DIA");
  const OutcomeTable sameDay(prices, Side::Long, Num("1.08202"), Num("5"), dia, ExitRules{true, 0});
  CHECK(sameDay.exitBar(0) == 1);
  const OutcomeTable later(prices, Side::Long, Num("1.08202"), Num("5"), dia, kNoSameDay);
  CHECK(later.outcome(0) == TradeOutcome::Win);
  CHECK(later.exitBar(0) == 2);   // 101.07 >= 101.0625: the 1/16 tick of the entry bar's order
}

TEST_CASE("Time exits in the statistics: nominal win % and profit factor", "[ExitRules]")
{
  // N = 2, no same-day exits. Signal 0: time exit at Open[4] = 104 (+4% = 0.4 T).
  // Signal 4 (taken on the exit bar): entry Open[5] = 100, time exit at Open[8] = 97 (-3% = 0.3 S).
  std::vector<Bar> bars(12, flat(100));
  bars[4] = flat(104);
  bars[5] = flat(100);
  bars[8] = flat(97);
  const OutcomeTable table(makePrices(bars), Side::Long, 10.0, 10.0, hold(2));
  const auto s = PalTradeSimulator::simulate({0, 4}, 0, table, DelayBlockingRule::SignalBar);
  CHECK(s.trades == 2);
  CHECK(s.wins == 1);
  CHECK(s.timeExitWins == 1);
  CHECK(s.timeExitLosses == 1);
  CHECK(s.timeExits() == 2);
  CHECK_THAT(s.gainUnits(), WithinAbs(0.4, 1e-12));
  CHECK_THAT(s.lossUnits(), WithinAbs(0.3, 1e-12));
  CHECK(s.winPercent() == 50.0);
  CHECK_THAT(s.nominalWinPercent(), WithinAbs(400.0 / 7.0, 1e-9));
  CHECK_THAT(s.profitFactor(1.0), WithinAbs(4.0 / 3.0, 1e-12));
  CHECK_THAT(s.profitFactor(2.0), WithinAbs(8.0 / 3.0, 1e-12));
}

TEST_CASE("The profitability threshold tests the nominal win %", "[ExitRules][AcceptanceFilter]")
{
  AcceptanceFilter filter{55.0, 2, 4};
  filter.payoffRatio = 1.0;

  SECTION("a small time-exit loss: win % 50 fails, the nominal profit factor passes")
  {
    TradeStatistics s;
    s.trades = 2;
    s.wins = 1;
    s.maxConsecutiveLosses = 1;
    s.timeExitLosses = 1;
    s.timeExitLossUnits = 0.3;   // -0.3 S, against one target at +1 T
    CHECK(s.winPercent() < 55.0);
    CHECK(filter.passes(s));
  }
  SECTION("small time-exit gains: win % 66.7 passes, the nominal profit factor fails")
  {
    TradeStatistics s;
    s.trades = 3;
    s.wins = 2;
    s.maxConsecutiveLosses = 1;
    s.timeExitWins = 2;
    s.timeExitGainUnits = 0.1;   // two time exits with +0.05 T each, one stop at -1 S
    CHECK(s.winPercent() > 55.0);
    CHECK_FALSE(filter.passes(s));
    CHECK_THAT(filter.profitFactor(s), WithinAbs(0.1, 1e-12));
  }
}

TEST_CASE("Without time exits the nominal measures are PAL's, bit for bit", "[ExitRules][AcceptanceFilter]")
{
  for (std::uint32_t trades = 0; trades <= 200; ++trades)
    for (std::uint32_t wins = 0; wins <= trades; ++wins)
      {
        TradeStatistics s;
        s.trades = trades;
        s.wins = wins;
        REQUIRE(s.nominalWinPercent() == s.winPercent());
        const double pal = s.losses() == 0 ? std::numeric_limits<double>::infinity()
                                           : static_cast<double>(wins) * 0.776 / static_cast<double>(s.losses());
        REQUIRE(s.profitFactor(0.776) == pal);
      }
}
