#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <vector>
#include "filtering/MetaGeoMean.h"

using namespace palvalidator::filtering;

namespace
{
  // 200 returns (the library's winsorizer clips 4 per tail at this n): 197 small gains and
  // 3 large losses, so winsorizing would replace the losses with ordinary values.
  std::vector<double> returnsWithLossTail()
  {
    std::vector<double> r(197, 0.002);
    for (int i = 0; i < 3; ++i)
      r.push_back(-0.08);
    return r;
  }

  double plainGeoMean(const std::vector<double>& r)
  {
    double sumLog = 0.0;
    for (double x : r)
      sumLog += std::log1p(x);
    return std::expm1(sumLog / static_cast<double>(r.size()));
  }
}

TEST_CASE("The meta GeoMean of returns does not winsorize", "[MetaGeoMean]")
{
  const auto r = returnsWithLossTail();
  const double expected = plainGeoMean(r);

  CHECK(meta::makeMetaGeoMeanStat<double>()(r) == Catch::Approx(expected).epsilon(1e-12));
  // The library default winsorizes and would hide the losses.
  CHECK(mkc_timeseries::GeoMeanStat<double>{}(r) > expected + 1e-4);
}

TEST_CASE("The meta GeoMean of log bars does not winsorize", "[MetaGeoMean]")
{
  const auto r = returnsWithLossTail();
  std::vector<double> logBars;
  for (double x : r)
    logBars.push_back(std::log1p(x));
  const double expected = plainGeoMean(r);

  CHECK(meta::makeMetaLogBarsGeoMeanStat<double>()(logBars) == Catch::Approx(expected).epsilon(1e-12));
  CHECK(mkc_timeseries::GeoMeanFromLogBarsStat<double>{}(logBars) > expected + 1e-4);
}
