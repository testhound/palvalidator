// ExitPriceRoundingTest.cpp - targets and stops rounded as the backtester's broker rounds them
// (DESIGN.md 8.6). Acceptance test 10 checks the whole search against the backtester; these
// cases pin the pieces.

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "ExitPriceRounding.h"
#include "OutcomeTable.h"
#include "PriceMatrix.h"
#include "TimeSeriesCsvReader.h"

using namespace mkc_palsearch;
using Num = num::DefaultNumber;
using boost::gregorian::date;

TEST_CASE("Execution tick: the security's tick, widened before decimalization", "[ExitPriceRounding]")
{
  const ExitPriceRounding dia("DIA");
  const Num entry("105.085");
  CHECK(dia.executionTick(date(1997, 5, 30), entry).tick == Num("0.125"));    // 1/8
  CHECK(dia.executionTick(date(1997, 6, 1), entry).tick == Num("0.0625"));    // 1/16
  CHECK(dia.executionTick(date(2001, 4, 6), entry).tick == Num("0.0625"));
  CHECK(dia.executionTick(date(2001, 4, 9), entry).tick == Num("0.01"));      // decimals
  CHECK(dia.executionTick(date(2016, 1, 26), entry).tick == Num("0.01"));

  // The half tick: tick / 2 when a policy widened the tick, else the attributes' own.
  CHECK(dia.executionTick(date(1997, 5, 30), entry).tickDiv2 == Num("0.0625"));
  CHECK(dia.executionTick(date(2016, 1, 26), entry).tickDiv2 == Num("0.005"));

  CHECK_THROWS_AS(ExitPriceRounding("NOSUCH"), std::invalid_argument);
}

TEST_CASE("Target and stop: the broker's prices, then its rounding", "[ExitPriceRounding]")
{
  // DIA long, entry 2000-11-29 at 105.085 (T 1.08202%, S 1.394308%); the backtester's exits were
  // a limit at 106.25 and a stop at 103.625.
  const ExitPriceRounding dia("DIA");
  const Num entry("105.085");
  const Num target = ExitPriceRounding::unroundedTarget(Side::Long, entry, Num("1.08202"));
  const Num stop = ExitPriceRounding::unroundedStop(Side::Long, entry, Num("1.394308"));
  CHECK(target == Num("106.22204072"));
  CHECK(stop == Num("103.61979144"));
  const ExitPriceRounding::Tick tick = dia.executionTick(date(2000, 11, 29), entry);
  CHECK(ExitPriceRounding::round(target, tick) == Num("106.25"));
  CHECK(ExitPriceRounding::round(stop, tick) == Num("103.625"));

  // Short: target below the entry, stop above it.
  CHECK(ExitPriceRounding::unroundedTarget(Side::Short, Num("100"), Num("2")) == Num("98"));
  CHECK(ExitPriceRounding::unroundedStop(Side::Short, Num("100"), Num("3")) == Num("103"));
}

TEST_CASE("Rounded outcomes: the DIA trade that rounding turns from a win into a loss", "[ExitPriceRounding][fixture]")
{
  mkc_timeseries::PALFormatCsvReader<Num> reader(std::string(PALSEARCH_FIXTURE_DIR) + "/DIA_IS.txt");
  reader.readFile();
  const PriceMatrix prices = PriceMatrix::fromTimeSeries(*reader.getTimeSeries());
  const std::size_t signal = 224;   // 2000-11-28; entry 2000-11-29 at 105.085
  REQUIRE(prices.timestamp(signal + 1).date() == date(2000, 11, 29));

  // Unrounded (PAL): the high 106.237 reaches the target 106.222 on the entry bar.
  const OutcomeTable pal(prices, Side::Long, 1.08202, 1.394308);
  CHECK(pal.outcome(signal) == TradeOutcome::Win);
  CHECK(pal.exitBar(signal) == signal + 1);

  // Rounded: the target is 106.25 and is not reached; the stop 103.625 is hit the next day.
  const OutcomeTable rounded(prices, Side::Long, Num("1.08202"), Num("1.394308"), ExitPriceRounding("DIA"), ExitRules::pal());
  CHECK(rounded.outcome(signal) == TradeOutcome::Loss);
  CHECK(rounded.exitBar(signal) == signal + 2);
}

TEST_CASE("Rounded outcomes: an exit on a later bar uses the previous bar's tick", "[ExitPriceRounding]")
{
  // DIA long from 100 with T 1.08202%: raw target 101.08202, 101.0625 at 1/16, 101.08 at cents.
  // Decimalization starts 2001-04-09. The backtester places the order that can fill on 04-09
  // while processing 04-06, so it is rounded at 1/16 and the high 101.07 fills it.
  using boost::posix_time::ptime;
  const std::vector<ptime> ts{ptime(date(2001, 4, 5)), ptime(date(2001, 4, 6)), ptime(date(2001, 4, 9)),
                              ptime(date(2001, 4, 10))};
  const PriceMatrix prices(ts, {100, 100, 100, 100}, {100, 100, 101.07, 100}, {100, 100, 100, 90},
                           {100, 100, 100, 100});
  const OutcomeTable table(prices, Side::Long, Num("1.08202"), Num("5"), ExitPriceRounding("DIA"), ExitRules::pal());
  CHECK(table.outcome(0) == TradeOutcome::Win);
  CHECK(table.exitBar(0) == 2);
}
