#include <catch2/catch_test_macros.hpp>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <vector>
#include "filtering/PositionSizingCalculator.h"
#include "filtering/MetaVerdict.h"
#include "Security.h"
#include "TimeSeries.h"
#include "DecimalConstants.h"

using namespace palvalidator::filtering;
using namespace mkc_timeseries;

namespace
{
  PyramidResults makeLevelZeroResult(const Num& drawdownUpperBound)
  {
    const meta::LevelVerdict verdict(
      std::vector<meta::GateOutcome>{ meta::GateOutcome::passOrFail("Regular", true) });
    const DrawdownResults drawdown(true, drawdownUpperBound, drawdownUpperBound, drawdownUpperBound);
    return PyramidResults(0, "No pyramiding", Num("0.20"), Num("0.08"), verdict, Num("50"), 100,
                          nullptr, drawdown, Num("0.10"), 3, 5);
  }
}

TEST_CASE("recommendSizing restores the caller's number formatting", "[PositionSizingCalculator][format]")
{
  auto series = std::make_shared<OHLCTimeSeries<Num>>(TimeFrame::DAILY, TradingVolume::SHARES);
  auto security = std::make_shared<EquitySecurity<Num>>("SPY", "SPDR S&P 500 ETF", series);
  const PyramidResults result = makeLevelZeroResult(Num("0.10"));

  std::ostringstream os;
  os << std::setprecision(6);
  PositionSizingCalculator<Num>::recommendSizing(security, result, os, 0.20);

  // The report itself is still written with 2 decimals.
  REQUIRE(os.str().find("Strategy Max Drawdown (95% Conf): 10.00%") != std::string::npos);

  // The caller's formatting is back.
  REQUIRE_FALSE(os.flags() & std::ios::fixed);
  REQUIRE(os.precision() == 6);
  std::ostringstream tail;
  tail.copyfmt(os);
  tail << 9.21218;
  REQUIRE(tail.str() == "9.21218");
}
