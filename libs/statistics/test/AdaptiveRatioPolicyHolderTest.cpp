// AdaptiveRatioPolicyHolderTest.cpp - type-safe storage of an m-out-of-n adaptive ratio policy.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <cmath>
#include <functional>
#include <memory>
#include <random>
#include <stdexcept>
#include <vector>

#include "number.h"
#include "StatUtils.h"
#include "RngUtils.h"
#include "StationaryMaskResamplers.h"
#include "AdaptiveRatioPolicyHolder.h"
#include "MOutOfNPercentileBootstrap.h"

using palvalidator::analysis::AdaptiveRatioPolicyHolder;
using palvalidator::analysis::FixedRatioPolicy;
using palvalidator::analysis::IAdaptiveRatioPolicy;
using palvalidator::analysis::MOutOfNPercentileBootstrap;
using palvalidator::resampling::StationaryMaskValueResampler;
using mkc_timeseries::GeoMeanStat;

namespace
{
  using D = num::DefaultNumber;
  using OtherStat = std::function<D(const std::vector<D>&)>;

  std::vector<D> sampleReturns(std::size_t n)
  {
    std::vector<D> r;
    r.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
      r.push_back(D(0.001 * std::sin(0.7 * static_cast<double>(i)) + 0.0004));
    return r;
  }
}

TEST_CASE("AdaptiveRatioPolicyHolder forwards computeRatio to the held policy",
          "[MOutOfN][AdaptiveRatioPolicyHolder]")
{
  const AdaptiveRatioPolicyHolder<D> holder(
    std::shared_ptr<IAdaptiveRatioPolicy<D, GeoMeanStat<D>>>(
      std::make_shared<FixedRatioPolicy<D, GeoMeanStat<D>>>(0.6)));

  const auto x = sampleReturns(40);
  const palvalidator::analysis::detail::StatisticalContext<D> ctx(x);
  REQUIRE(holder.computeRatio(x, ctx, 0.95, 1000, nullptr) == Catch::Approx(0.6));
}

TEST_CASE("AdaptiveRatioPolicyHolder returns the typed policy only for its own statistic type",
          "[MOutOfN][AdaptiveRatioPolicyHolder]")
{
  const std::shared_ptr<IAdaptiveRatioPolicy<D, GeoMeanStat<D>>> policy =
    std::make_shared<FixedRatioPolicy<D, GeoMeanStat<D>>>(0.6);
  const AdaptiveRatioPolicyHolder<D> holder(policy);

  REQUIRE(holder.get<GeoMeanStat<D>>() == policy);
  REQUIRE_THROWS_AS(holder.get<OtherStat>(), std::logic_error);
}

TEST_CASE("AdaptiveRatioPolicyHolder rejects a null policy", "[MOutOfN][AdaptiveRatioPolicyHolder]")
{
  const std::shared_ptr<IAdaptiveRatioPolicy<D, GeoMeanStat<D>>> none;
  REQUIRE_THROWS_AS(AdaptiveRatioPolicyHolder<D>(none), std::invalid_argument);
}

TEST_CASE("MOutOfNPercentileBootstrap::run uses a policy installed for a different statistic type",
          "[MOutOfN][AdaptiveRatioPolicyHolder]")
{
  // The sampler's type (a lambda) differs from the policy's (GeoMeanStat); run() must still use
  // the policy's ratio: m_sub = floor(0.6 * 50) = 30.
  using ResT = StationaryMaskValueResampler<D>;
  GeoMeanStat<D> geo;
  auto sampler = [&geo](const std::vector<D>& a) -> D { return geo(a); };

  MOutOfNPercentileBootstrap<D, decltype(sampler), ResT> bootstrap(1000, 0.95, 0.7, ResT(3));
  bootstrap.setAdaptiveRatioPolicy<GeoMeanStat<D>>(
    std::make_shared<FixedRatioPolicy<D, GeoMeanStat<D>>>(0.6));

  std::seed_seq seq = mkc_timeseries::rng_utils::make_seed_seq(0x5EEDull);
  std::mt19937_64 rng(seq);
  const auto result = bootstrap.run(sampleReturns(50), sampler, rng);

  REQUIRE(result.m_sub == 30);
  REQUIRE(result.computed_ratio == Catch::Approx(0.6));
}
