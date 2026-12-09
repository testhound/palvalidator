#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include "filtering/stages/HurdleAnalysisStage.h"
#include "filtering/FilteringTypes.h"
#include "filtering/TradingHurdleCalculator.h"

#include <boost/date_time/gregorian/gregorian.hpp>
#include <sstream>

using namespace palvalidator::filtering;
using namespace palvalidator::filtering::stages;
using Catch::Matchers::ContainsSubstring;

TEST_CASE("TradingHurdleCalculator: trades per year times the mean round trip", "[HurdleAnalysis]")
{
  const TradingHurdleCalculator calc;
  REQUIRE(calc.calculateTradingCostHurdle(Num("40"), Num("0.0015")) == Num("0.06"));
  REQUIRE(calc.calculateTradingCostHurdle(Num("0"), Num("0.0015")) == Num("0"));
}

TEST_CASE("HurdleAnalysisStage: without a backtest the hurdle is zero, and the log names the components",
          "[HurdleAnalysis]")
{
  HurdleAnalysisStage stage{TradingHurdleCalculator()};

  const boost::gregorian::date d1(2020, 1, 1);
  const boost::gregorian::date d2(2020, 12, 31);
  mkc_timeseries::DateRange isRange(d1, d2);
  mkc_timeseries::DateRange oosRange(d1, d2);

  StrategyAnalysisContext ctx(nullptr, nullptr, isRange, oosRange, mkc_timeseries::TimeFrame::DAILY);

  std::ostringstream os;
  const auto result = stage.execute(ctx, os);

  REQUIRE(result.annualizedTrades == Num(0));
  REQUIRE(result.meanRoundTripCost == Num(0));
  REQUIRE(result.finalRequiredReturn == Num(0));
  REQUIRE_THAT(os.str(), ContainsSubstring("[HurdleAnalysis] Components: tradesPerYear(λ)="));
  REQUIRE_THAT(os.str(), ContainsSubstring("meanRoundTrip="));
}
