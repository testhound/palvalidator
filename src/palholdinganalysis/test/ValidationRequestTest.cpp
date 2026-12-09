// ValidationRequestTest.cpp - the OOS validation request carries the trade cost model the
// per-pattern returns are net of (DESIGN.md 9.7).

#include <catch2/catch_test_macros.hpp>

#include <memory>

#include "DateRange.h"
#include "TradeCostModel.h"
#include "ValidationOrchestrator.h"

using namespace palholdinganalysis;
using boost::gregorian::date;

namespace
{
  ValidationRequest::ConfigPtr emptyConfig()
  {
    const mkc_timeseries::DateRange inSample(date(2010, 1, 4), date(2019, 12, 31));
    const mkc_timeseries::DateRange oos(date(2020, 1, 2), date(2024, 12, 31));
    return std::make_shared<mkc_timeseries::ValidatorConfiguration<Decimal>>(nullptr, nullptr, inSample, oos);
  }
}

TEST_CASE("ValidationRequest keeps the trade cost model", "[ValidationRequest]")
{
  const auto model = std::make_shared<mkc_timeseries::TickAtrCostModel<Decimal>>(Decimal("0.01"), Decimal("0.0005"));
  const ValidationRequest request(emptyConfig(), 8, 5, 6, model);
  REQUIRE(request.getCostModel() == model);
  REQUIRE(request.getCandidateLongHoldingPeriod() == 5);
  REQUIRE(request.getCandidateShortHoldingPeriod() == 6);
  REQUIRE(request.getProgressReportEveryN() == 100);
}

TEST_CASE("ValidationRequest requires a trade cost model", "[ValidationRequest]")
{
  REQUIRE_THROWS_AS(ValidationRequest(emptyConfig(), 8, 5, 6, nullptr), std::invalid_argument);
}
