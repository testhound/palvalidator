// TradeCostModelTest.cpp - the trade cost models: costs per side by exit type, the net entry and
// exit prices, and the in-sample average true range the stop allowance is estimated from.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <memory>

#include "TestUtils.h"
#include "TradeCostModel.h"
#include "TradingPosition.h"

using namespace mkc_timeseries;
using boost::gregorian::date;
using boost::posix_time::ptime;
using D = DecimalType;

namespace
{
  // A closed one-share daily position entered on 2024-01-15 and closed on the 16th.
  std::shared_ptr<TradingPosition<D>> closedPosition(bool isShort, const D& entry, const D& exit, OrderType exitType)
  {
    const OHLCTimeSeriesEntry<D> bar(date(2024, 1, 15), entry, entry, entry, entry, D(100), TimeFrame::DAILY);
    std::shared_ptr<TradingPosition<D>> pos;
    if (isShort)
      pos = std::make_shared<TradingPositionShort<D>>("SPY", entry, bar, TradingVolume(1, TradingVolume::SHARES));
    else
      pos = std::make_shared<TradingPositionLong<D>>("SPY", entry, bar, TradingVolume(1, TradingVolume::SHARES));
    pos->ClosePosition(ptime(date(2024, 1, 16), getDefaultBarTime()), exit, exitType);
    return pos;
  }

  double d(const D& x) { return num::to_double(x); }
}

TEST_CASE("classifyExitOrder sorts exit orders into targets, stops, time exits and others", "[TradeCostModel]")
{
  REQUIRE(classifyExitOrder(OrderType::SELL_AT_LIMIT) == TradeExitKind::kProfitTarget);
  REQUIRE(classifyExitOrder(OrderType::COVER_AT_LIMIT) == TradeExitKind::kProfitTarget);
  REQUIRE(classifyExitOrder(OrderType::SELL_AT_STOP) == TradeExitKind::kStop);
  REQUIRE(classifyExitOrder(OrderType::COVER_AT_STOP) == TradeExitKind::kStop);
  REQUIRE(classifyExitOrder(OrderType::MARKET_ON_OPEN_SELL) == TradeExitKind::kTime);
  REQUIRE(classifyExitOrder(OrderType::MARKET_ON_OPEN_COVER) == TradeExitKind::kTime);
  REQUIRE(classifyExitOrder(OrderType::UNKNOWN) == TradeExitKind::kOther);
}

TEST_CASE("FixedPerSideCostModel charges the same fraction on every side", "[TradeCostModel]")
{
  const FixedPerSideCostModel<D> model(D("0.001"));
  const auto stop = closedPosition(false, D("100"), D("98"), OrderType::SELL_AT_STOP);
  const auto target = closedPosition(false, D("100"), D("102"), OrderType::SELL_AT_LIMIT);

  REQUIRE(model.entryCost(*stop) == D("0.001"));
  REQUIRE(model.exitCost(*stop) == D("0.001"));
  REQUIRE(model.roundTripCost(*stop) == D("0.002"));

  SECTION("profit targets are exempt by default")
  {
    REQUIRE(model.exitCost(*target) == D("0"));
  }
  SECTION("and charged when not exempt")
  {
    const FixedPerSideCostModel<D> charged(D("0.001"), false);
    REQUIRE(charged.exitCost(*target) == D("0.001"));
  }
  SECTION("the net prices move against the trade, for a long and a short")
  {
    REQUIRE(model.effectiveEntryPrice(*stop) == D("100.1"));
    REQUIRE(model.effectiveExitPrice(*stop) == D("97.902"));
    const auto shortStop = closedPosition(true, D("100"), D("102"), OrderType::COVER_AT_STOP);
    REQUIRE(model.effectiveEntryPrice(*shortStop) == D("99.9"));
    REQUIRE(model.effectiveExitPrice(*shortStop) == D("102.102"));
  }
  SECTION("the description names the fraction")
  {
    REQUIRE(model.describe() == "fixed 0.1% per side (profit targets exempt)");
  }
  SECTION("a cost outside [0, 1) is refused")
  {
    REQUIRE_THROWS_AS(FixedPerSideCostModel<D>(D("-0.001")), std::domain_error);
    REQUIRE_THROWS_AS(FixedPerSideCostModel<D>(D("1")), std::domain_error);
  }
}

TEST_CASE("TickAtrCostModel charges by exit type", "[TradeCostModel]")
{
  const TickAtrCostModel<D> model(D("0.01"), D("0.00075"));

  SECTION("entries pay one tick at the entry price")
  {
    const auto pos = closedPosition(false, D("200"), D("201"), OrderType::SELL_AT_LIMIT);
    REQUIRE(d(model.entryCost(*pos)) == Catch::Approx(0.01 / 200).margin(1e-8));
  }
  SECTION("profit targets pay nothing")
  {
    const auto longTarget = closedPosition(false, D("200"), D("204"), OrderType::SELL_AT_LIMIT);
    const auto shortTarget = closedPosition(true, D("200"), D("196"), OrderType::COVER_AT_LIMIT);
    REQUIRE(model.exitCost(*longTarget) == D("0"));
    REQUIRE(model.exitCost(*shortTarget) == D("0"));
    REQUIRE(model.effectiveExitPrice(*longTarget) == D("204"));
  }
  SECTION("stops pay the stop allowance")
  {
    const auto longStop = closedPosition(false, D("200"), D("196"), OrderType::SELL_AT_STOP);
    const auto shortStop = closedPosition(true, D("200"), D("204"), OrderType::COVER_AT_STOP);
    REQUIRE(model.exitCost(*longStop) == D("0.00075"));
    REQUIRE(model.exitCost(*shortStop) == D("0.00075"));
    REQUIRE(d(model.effectiveExitPrice(*longStop)) == Catch::Approx(196 * (1 - 0.00075)).margin(1e-6));
    REQUIRE(d(model.effectiveExitPrice(*shortStop)) == Catch::Approx(204 * (1 + 0.00075)).margin(1e-6));
  }
  SECTION("time exits and unknown exits pay one tick at the exit price")
  {
    const auto timeExit = closedPosition(false, D("200"), D("250"), OrderType::MARKET_ON_OPEN_SELL);
    const auto other = closedPosition(true, D("200"), D("250"), OrderType::UNKNOWN);
    REQUIRE(d(model.exitCost(*timeExit)) == Catch::Approx(0.01 / 250).margin(1e-8));
    REQUIRE(d(model.exitCost(*other)) == Catch::Approx(0.01 / 250).margin(1e-8));
  }
  SECTION("the round trip of a stopped trade is a tick plus the allowance")
  {
    const auto longStop = closedPosition(false, D("100"), D("98"), OrderType::SELL_AT_STOP);
    REQUIRE(d(model.roundTripCost(*longStop)) == Catch::Approx(0.0001 + 0.00075).margin(1e-8));
  }
  SECTION("bad parameters are refused")
  {
    REQUIRE_THROWS_AS(TickAtrCostModel<D>(D("0"), D("0.001")), std::domain_error);
    REQUIRE_THROWS_AS(TickAtrCostModel<D>(D("0.01"), D("-0.001")), std::domain_error);
  }
}

TEST_CASE("TickAtrCostModel estimates the stop allowance from the in-sample average true range", "[TradeCostModel]")
{
  // Five bars; the true ranges over the previous close, from the second bar on:
  //   bar 2: max(102, 100) - min(99, 100) = 3 over 100        = 0.03
  //   bar 3: max(104, 101) - min(100, 101) = 4 over 101       = 0.039604
  //   bar 4 (gap up): max(110, 103) - min(107, 103) = 7 / 103 = 0.067961
  //   bar 5: max(109, 108) - min(105, 108) = 4 over 108       = 0.037037
  OHLCTimeSeries<D> series(TimeFrame::DAILY, TradingVolume::SHARES);
  series.addEntry(*createTimeSeriesEntry("20240102", "99", "101", "98", "100", 0));
  series.addEntry(*createTimeSeriesEntry("20240103", "100", "102", "99", "101", 0));
  series.addEntry(*createTimeSeriesEntry("20240104", "101", "104", "100", "103", 0));
  series.addEntry(*createTimeSeriesEntry("20240105", "108", "110", "107", "108", 0));
  series.addEntry(*createTimeSeriesEntry("20240108", "108", "109", "105", "106", 0));

  SECTION("over the whole series")
  {
    const DateRange all(date(2024, 1, 2), date(2024, 1, 8));
    const double expected = (3.0 / 100 + 4.0 / 101 + 7.0 / 103 + 4.0 / 108) / 4;
    REQUIRE(TickAtrCostModel<D>::averageTrueRangeFraction(series, all) == Catch::Approx(expected).epsilon(1e-12));

    const auto model = TickAtrCostModel<D>::fromInSample(series, all, D("0.01"));
    REQUIRE(d(model.getStopAllowance()) == Catch::Approx(0.05 * expected).margin(1e-8));
    REQUIRE(model.getTick() == D("0.01"));
  }
  SECTION("bars outside the range are not used, not even as the first previous close")
  {
    const DateRange middle(date(2024, 1, 3), date(2024, 1, 5));
    const double expected = (4.0 / 101 + 7.0 / 103) / 2;
    REQUIRE(TickAtrCostModel<D>::averageTrueRangeFraction(series, middle) == Catch::Approx(expected).epsilon(1e-12));
  }
  SECTION("a range with one bar is refused")
  {
    const DateRange one(date(2024, 1, 3), date(2024, 1, 3));
    REQUIRE_THROWS_AS(TickAtrCostModel<D>::averageTrueRangeFraction(series, one), std::domain_error);
  }
}
