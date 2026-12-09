// Checks the EDGE and Corwin-Schultz estimators against values computed by the authors' reference
// implementation (the bidask Python package, https://github.com/eguidotti/bidask). The fixtures and
// expected values are in BidAskSpreadReferenceData.h.
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <cmath>
#include "BidAskSpread.h"
#include "BidAskSpreadReferenceData.h"
#include "TimeSeries.h"
#include "number.h"

using namespace mkc_timeseries;
using bidask_reference::ReferenceValue;

namespace
{
  /** Relative tolerance: the reference computes rolling windows from running moment sums. */
  constexpr double kRelTol = 1e-9;

  template <std::size_t N>
  OhlcPriceVectors toVectors(const double (&rows)[N][4])
  {
    std::vector<double> o, h, l, c;
    for (const auto& r : rows)
      {
        o.push_back(r[0]);
        h.push_back(r[1]);
        l.push_back(r[2]);
        c.push_back(r[3]);
      }
    return OhlcPriceVectors(o, h, l, c);
  }

  std::optional<double> fullSample(const OhlcPriceVectors& p, const ReferenceValue& e)
  {
    if (e.getMethod() == "EDGE")
      return EdgeSpreadEstimator::estimate(p, e.getSign());
    const auto variant = e.getMethod() == "CS" ? CorwinSchultzEstimator::Variant::kSignedMean
                                               : CorwinSchultzEstimator::Variant::kFlooredMean;
    return CorwinSchultzEstimator::estimate(p, variant, e.getSign());
  }

  std::vector<std::optional<double>> rolling(const OhlcPriceVectors& p, const ReferenceValue& e)
  {
    if (e.getMethod() == "EDGE")
      return EdgeSpreadEstimator::rolling(p, e.getWidth(), e.getSign());
    const auto variant = e.getMethod() == "CS" ? CorwinSchultzEstimator::Variant::kSignedMean
                                               : CorwinSchultzEstimator::Variant::kFlooredMean;
    return CorwinSchultzEstimator::rolling(p, e.getWidth(), variant, e.getSign());
  }

  void checkValue(const std::optional<double>& actual, double expected)
  {
    if (std::isnan(expected))
      {
        CHECK_FALSE(actual.has_value());
        return;
      }
    REQUIRE(actual.has_value());
    CHECK_THAT(*actual, Catch::Matchers::WithinRel(expected, kRelTol) ||
                        Catch::Matchers::WithinAbs(expected, 1e-15));
  }

  template <std::size_t N>
  void checkAgainstReference(const double (&rows)[N][4], const std::vector<ReferenceValue>& expected)
  {
    const OhlcPriceVectors prices = toVectors(rows);
    for (const auto& e : expected)
      {
        INFO(e.getMethod() << " sign=" << e.getSign() << " width=" << e.getWidth());
        if (e.getWidth() == 0)
          {
            checkValue(fullSample(prices, e), e.getValues().at(0));
            continue;
          }
        const auto r = rolling(prices, e);
        REQUIRE(r.size() == N);
        for (std::size_t k = 0; k < bidask_reference::kRollingEnds.size(); ++k)
          {
            INFO("window ending at bar " << bidask_reference::kRollingEnds[k]);
            checkValue(r[bidask_reference::kRollingEnds[k]], e.getValues()[k]);
          }
      }
  }
}

TEST_CASE("Spread estimators match the reference on its simulated 1% spread data", "[BidAskSpread][reference]")
{
  checkAgainstReference(bidask_reference::kReferenceOhlc, bidask_reference::kReferenceExpected);
}

TEST_CASE("Spread estimators match the reference on one-cent quotes at $100", "[BidAskSpread][reference]")
{
  checkAgainstReference(bidask_reference::kTickOhlc, bidask_reference::kTickExpected);
}

TEST_CASE("EDGE reproduces the reference intermediate gating", "[BidAskSpread][reference]")
{
  SECTION("Fewer than three bars gives no estimate")
    {
      const OhlcPriceVectors p({100, 101}, {102, 103}, {99, 100}, {101, 102});
      CHECK_FALSE(EdgeSpreadEstimator::estimate(p).has_value());
    }
  SECTION("Fewer than two pairs with tau = 1 gives no estimate")
    {
      // Bars 1 and 2 have high == low == previous close, so tau = 0 for both pairs.
      const OhlcPriceVectors p({100, 101, 101}, {102, 101, 101}, {99, 101, 101}, {101, 101, 101});
      CHECK_FALSE(EdgeSpreadEstimator::estimate(p).has_value());
    }
  SECTION("Rolling windows are missing until the first full window")
    {
      const OhlcPriceVectors p = toVectors(bidask_reference::kReferenceOhlc);
      const auto r = EdgeSpreadEstimator::rolling(p, 21);
      for (std::size_t i = 0; i < 20; ++i)
        CHECK_FALSE(r[i].has_value());
    }
  SECTION("A missing price is skipped as in the reference pseudocode")
    {
      std::vector<double> o, h, l, c;
      for (const auto& row : bidask_reference::kReferenceOhlc)
        {
          o.push_back(row[0]);
          h.push_back(row[1]);
          l.push_back(row[2]);
          c.push_back(row[3]);
        }
      o[10] = std::nan("");
      const auto withMissing = EdgeSpreadEstimator::estimate(OhlcPriceVectors(o, h, l, c));
      REQUIRE(withMissing.has_value());
      CHECK(std::isfinite(*withMissing));
    }
}

TEST_CASE("EdgeSpreadCalculator agrees with EdgeSpreadEstimator on a Decimal series", "[BidAskSpread][EDGE]")
{
  using Num = num::DefaultNumber;
  OHLCTimeSeries<Num> series(TimeFrame::DAILY, TradingVolume::SHARES);
  boost::gregorian::date d(2020, 1, 1);
  for (const auto& r : bidask_reference::kTickOhlc)
    {
      series.addEntry(OHLCTimeSeriesEntry<Num>(d, Num(r[0]), Num(r[1]), Num(r[2]), Num(r[3]), Num(0),
                                               TimeFrame::DAILY));
      d += boost::gregorian::days(1);
    }

  const auto decimals = EdgeSpreadCalculator<Num>::calculateProportionalSpreadsVector(series, 21);
  const auto doubles = EdgeSpreadEstimator::rolling(OhlcPriceVectors(series), 21);
  std::vector<double> expected;
  for (const auto& x : doubles)
    if (x)
      expected.push_back(*x);

  REQUIRE(decimals.size() == expected.size());
  for (std::size_t i = 0; i < expected.size(); ++i)
    CHECK_THAT(num::to_double(decimals[i]), Catch::Matchers::WithinAbs(expected[i], 1e-8));
}
