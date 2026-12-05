// DelayPolicyTest.cpp - acceptance filter, profitability threshold, PAL-compatible delay choice.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "AcceptanceFilter.h"
#include "DelayPolicy.h"

using namespace mkc_palsearch;
using Catch::Matchers::WithinAbs;

namespace
{
  TradeStatistics stats(std::uint32_t trades, std::uint32_t wins, std::uint32_t cl)
  {
    TradeStatistics s;
    s.trades = trades;
    s.wins = wins;
    s.maxConsecutiveLosses = cl;
    return s;
  }

  const AcceptanceFilter kFilter{70.0, 9, 4};
}

TEST_CASE("palsetup profitability threshold", "[AcceptanceFilter]")
{
  // DESIGN.md 3.7 / fixtures/*_palsetup.txt: DIA long 72.04542098%, short 66.91972159%;
  // UNG long 69.43621842%, short 69.94339072%. palsetup computes these from its unrounded target
  // and stop, so recomputing from the printed values (as the reference generator does) differs
  // by up to 5e-8: 72.0454209592, 66.9197216285, 69.4362183709, 69.9433906225.
  REQUIRE_THAT(profitabilityThreshold(1.08202, 1.394308), WithinAbs(72.0454209592, 1e-10));
  REQUIRE_THAT(profitabilityThreshold(1.08202, 1.394308), WithinAbs(72.04542098, 1e-7));
  REQUIRE_THAT(profitabilityThreshold(1.197429, 1.211169), WithinAbs(66.91972159, 1e-7));
  REQUIRE_THAT(profitabilityThreshold(2.9257312, 3.323406), WithinAbs(69.43621842, 1e-7));
  REQUIRE_THAT(profitabilityThreshold(2.9244484, 3.4026765), WithinAbs(69.94339072, 1e-7));
}

TEST_CASE("AcceptanceFilter", "[AcceptanceFilter]")
{
  REQUIRE(kFilter.passes(stats(10, 7, 3)));          // exactly 70%
  REQUIRE_FALSE(kFilter.passes(stats(10, 6, 3)));    // 60%
  REQUIRE_FALSE(kFilter.passes(stats(8, 8, 0)));     // too few trades
  REQUIRE_FALSE(kFilter.passes(stats(20, 15, 5)));   // CL above 4
  REQUIRE(kFilter.passes(stats(9, 9, 0)));
}

TEST_CASE("PalCompatibleDelayPolicy", "[DelayPolicy]")
{
  const PalCompatibleDelayPolicy policy;

  SECTION("nothing passes")
  {
    REQUIRE_FALSE(policy.choose({stats(10, 5, 2), stats(5, 5, 0)}, kFilter).has_value());
  }
  SECTION("the first passing delay is kept when later ones are not strictly better")
  {
    // d0 fails, d1 passes 80%, d2 passes 80% (equal), d3 passes 75%
    auto d = policy.choose({stats(10, 5, 2), stats(10, 8, 1), stats(20, 16, 1), stats(20, 15, 2)}, kFilter);
    REQUIRE(d == 1u);
  }
  SECTION("a later delay with a strictly higher win % replaces it")
  {
    // d0 passes 70%, d1 fails, d2 passes 90%, d3 passes 80%
    auto d = policy.choose({stats(10, 7, 3), stats(10, 2, 5), stats(10, 9, 1), stats(10, 8, 1)}, kFilter);
    REQUIRE(d == 2u);
  }
  SECTION("a better but failing delay does not count")
  {
    // d1 has 100% but too few trades
    auto d = policy.choose({stats(10, 7, 3), stats(5, 5, 0)}, kFilter);
    REQUIRE(d == 0u);
  }
}
