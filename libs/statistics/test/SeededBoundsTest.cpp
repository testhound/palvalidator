// SeededBoundsTest.cpp - BoundedDrawdowns and BoundFutureReturns with a seed key (DESIGN.md 8.9):
// the same key gives the same bounds on every run and with any executor; another key other bounds.

#include <catch2/catch_test_macros.hpp>

#include <random>
#include <vector>

#include "BoundFutureReturns.h"
#include "BoundedDrawdowns.h"
#include "ParallelExecutors.h"
#include "RngUtils.h"
#include "TestUtils.h"
#include "number.h"

using namespace mkc_timeseries;
using palvalidator::analysis::IntervalType;
using rng_utils::CRNKey;

namespace
{
  using D = DecimalType;

  // Varied returns from a fixed generator, so the bounds depend on the bootstrap's draws.
  std::vector<D> sampleReturns(std::size_t n, unsigned seed = 7)
  {
    std::mt19937_64 gen(seed);
    std::normal_distribution<double> dist(0.002, 0.02);
    std::vector<D> out;
    for (std::size_t i = 0; i < n; ++i)
      out.push_back(D(dist(gen)));
    return out;
  }

  std::vector<Trade<D>> sampleTrades()
  {
    const auto r = sampleReturns(120, 11);
    std::vector<Trade<D>> trades;
    for (std::size_t i = 0; i + 4 <= r.size(); i += 4)
      trades.emplace_back(std::vector<D>(r.begin() + i, r.begin() + i + 4));
    return trades;
  }

  bool same(const typename BoundedDrawdowns<D>::Result& a, const typename BoundedDrawdowns<D>::Result& b)
  {
    return a.statistic == b.statistic && a.lowerBound == b.lowerBound && a.upperBound == b.upperBound;
  }

  template <class R1, class R2>
  bool sameAcross(const R1& a, const R2& b)
  {
    return a.statistic == b.statistic && a.lowerBound == b.lowerBound && a.upperBound == b.upperBound;
  }
}

TEST_CASE("BoundedDrawdowns bar-level bounds with a seed key repeat exactly, on any executor",
          "[BoundedDrawdowns][Seeded]")
{
  const auto returns = sampleReturns(60);
  const CRNKey key(123, {5});

  concurrency::SingleThreadExecutor single;
  concurrency::ThreadPoolExecutor<> pool;
  const auto a = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(returns, 200, 0.95, 60, 200, 0.95, 3, single,
                                                                   IntervalType::ONE_SIDED_UPPER, key);
  const auto b = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(returns, 200, 0.95, 60, 200, 0.95, 3, single,
                                                                   IntervalType::ONE_SIDED_UPPER, key);
  const auto c = BoundedDrawdowns<D, concurrency::ThreadPoolExecutor<>>::bcaBoundsForDrawdownFractile(
    returns, 200, 0.95, 60, 200, 0.95, 3, pool, IntervalType::ONE_SIDED_UPPER, key);
  const auto d = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(returns, 200, 0.95, 60, 200, 0.95, 3, single,
                                                                   IntervalType::ONE_SIDED_UPPER, CRNKey(124, {5}));
  CHECK(same(a, b));
  CHECK(sameAcross(a, c));
  CHECK(!same(a, d));
  CHECK(a.upperBound >= a.lowerBound);
}

TEST_CASE("BoundedDrawdowns trade-level bounds with a seed key repeat exactly, on any executor",
          "[BoundedDrawdowns][Seeded]")
{
  const auto trades = sampleTrades();
  const CRNKey key(123, {6});

  concurrency::SingleThreadExecutor single;
  concurrency::ThreadPoolExecutor<> pool;
  const auto a = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(trades, 200, 0.95, 30, 200, 0.95, single,
                                                                   IntervalType::ONE_SIDED_UPPER, key);
  const auto b = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(trades, 200, 0.95, 30, 200, 0.95, single,
                                                                   IntervalType::ONE_SIDED_UPPER, key);
  const auto c = BoundedDrawdowns<D, concurrency::ThreadPoolExecutor<>>::bcaBoundsForDrawdownFractile(
    trades, 200, 0.95, 30, 200, 0.95, pool, IntervalType::ONE_SIDED_UPPER, key);
  const auto d = BoundedDrawdowns<D>::bcaBoundsForDrawdownFractile(trades, 200, 0.95, 30, 200, 0.95, single,
                                                                   IntervalType::ONE_SIDED_UPPER, CRNKey(124, {6}));
  CHECK(same(a, b));
  CHECK(sameAcross(a, c));
  CHECK(!same(a, d));
}

TEST_CASE("BoundFutureReturns with a seed key repeats exactly", "[BoundFutureReturns][Seeded]")
{
  const auto monthly = sampleReturns(120);
  auto bounds = [&](std::uint64_t seed) {
    BoundFutureReturns<D> bfr(monthly, 3, 0.25, 0.75, 1000, 0.95, IntervalType::TWO_SIDED, CRNKey(seed, {4}));
    return std::vector<D>{bfr.getLowerBound(), bfr.getUpperBound()};
  };
  const auto first = bounds(9);
  CHECK(bounds(9) == first);
  // The bounds are quantiles, so they are observed values: another key may land on the same one,
  // but not every other key.
  bool anyDiffers = false;
  for (std::uint64_t seed = 10; seed < 20 && !anyDiffers; ++seed)
    anyDiffers = bounds(seed) != first;
  CHECK(anyDiffers);
}
