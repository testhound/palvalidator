// DelayPolicyTest.cpp - acceptance filter, profitability threshold, PAL-compatible delay choice.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include "AcceptanceFilter.h"
#include "DelayPolicy.h"

#include <limits>
#include <vector>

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
  // UNG long 69.43621842%, short 69.94339072%. palsetup uses the same target and stop but computes
  // 100*2/(2 + T/S) in decimal<8> (T/S and each step rounded to 8 decimals, half up); in double (as
  // here and in the reference generator) the values differ by up to 5e-8:
  // 72.0454209592, 66.9197216285, 69.4362183709, 69.9433906225.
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

TEST_CASE("AcceptanceFilter minimum profit factor", "[AcceptanceFilter]")
{
  AcceptanceFilter f = kFilter;
  f.payoffRatio = 0.5;                                  // T/S = 0.5
  REQUIRE(f.profitFactor(stats(10, 8, 1)) == 2.0);      // 8 * 0.5 / 2
  REQUIRE(f.profitFactor(stats(10, 10, 0)) == std::numeric_limits<double>::infinity());

  REQUIRE(f.passes(stats(10, 8, 1)));                   // off by default
  f.minProfitFactor = 2.0;
  REQUIRE(f.passes(stats(10, 8, 1)));                   // exactly 2
  f.minProfitFactor = 2.5;
  REQUIRE_FALSE(f.passes(stats(10, 8, 1)));
  REQUIRE(f.passes(stats(10, 9, 1)));                   // 9 * 0.5 / 1 = 4.5
  REQUIRE(f.passes(stats(10, 10, 0)));                  // no losses

  // At or below Pf = 2 the profitability threshold already implies the profit factor.
  AcceptanceFilter g;
  g.payoffRatio = 1.08202 / 1.394308;
  g.minWinPercent = profitabilityThreshold(1.08202, 1.394308);
  g.minTrades = 1;
  g.maxConsecutiveLosses = 1000;
  for (std::uint32_t n = 1; n <= 300; ++n)
    for (std::uint32_t w = 0; w <= n; ++w)
      {
        AcceptanceFilter withPf = g;
        withPf.minProfitFactor = 2.0;
        REQUIRE(withPf.passes(stats(n, w, 0)) == g.passes(stats(n, w, 0)));
      }
}

TEST_CASE("FirstPassingDelayPolicy", "[DelayPolicy]")
{
  const FirstPassingDelayPolicy policy;
  const PalCompatibleDelayPolicy pal;
  REQUIRE_FALSE(policy.choose({stats(10, 5, 2)}, kFilter).has_value());
  // d0 fails, d1 80%, d2 90%: the first passing delay, where the PAL-compatible policy takes d2
  const std::vector<TradeStatistics> v{stats(10, 5, 2), stats(10, 8, 1), stats(10, 9, 1)};
  REQUIRE(policy.choose(v, kFilter) == 1u);
  REQUIRE(pal.choose(v, kFilter) == 2u);
}

TEST_CASE("PalCompatibleDelayPolicy is the highest win %, the smallest delay on a tie", "[DelayPolicy]")
{
  // Exhaustive over three delays of 10 trades: the rule of DESIGN.md 3.8 equals argmax.
  const PalCompatibleDelayPolicy pal;
  for (std::uint32_t a = 0; a <= 10; ++a)
    for (std::uint32_t b = 0; b <= 10; ++b)
      for (std::uint32_t c = 0; c <= 10; ++c)
        {
          const std::vector<TradeStatistics> v{stats(10, a, 0), stats(10, b, 0), stats(10, c, 0)};
          std::optional<std::uint32_t> argmax;
          for (std::uint32_t d = 0; d < 3; ++d)
            if (kFilter.passes(v[d]) && (!argmax || v[d].wins > v[*argmax].wins))
              argmax = d;
          REQUIRE(pal.choose(v, kFilter) == argmax);
        }
}
