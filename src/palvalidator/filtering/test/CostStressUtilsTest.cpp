#include <catch2/catch_test_macros.hpp>

#include "filtering/CostStressUtils.h"                // makeCostStressHurdles overloads
#include "filtering/MetaTradingHurdleCalculator.h"    // legacy (metas)
#include "DecimalConstants.h"

using Num = num::DefaultNumber;
using palvalidator::filtering::OOSSpreadStatsT;
using palvalidator::filtering::CostStressHurdlesT;
using palvalidator::filtering::meta::MetaTradingHurdleCalculator;
using palvalidator::filtering::RiskParameters;

TEST_CASE("CostStressUtils: Metas path (legacy) honors high hurdle and per-side override", "[CostStressUtils][Metas]")
{
  // Legacy meta calculator with RF hurdle ~8% (3% RF + 5% premium), buffer 1.5, default per-side unused here.
  RiskParameters rp;
  rp.riskFreeRate = Num("0.03");
  rp.riskPremium  = Num("0.05"); // RF hurdle = 0.08
  MetaTradingHurdleCalculator metaCalc(rp, /*buffer=*/Num("1.5"), /*perSide=*/Num("0.0008"));

  const Num trades = Num("40");

  // OOS stats present (for stressed variants); base per-side can be overridden by configuredPerSide.
  OOSSpreadStatsT<Num> S;
  S.mean = Num("0.0030"); // 0.30% round-trip
  S.qn   = Num("0.0010"); // 0.10% round-trip

  // configured per-side override: 0.12% (per-side). Round-trip = 0.24%. cost = trades * rt * buffer
  // = 40 * 0.0024 * 1.5 = 0.144 (14.4%) which exceeds RF 8% → baseHurdle should be cost-dominated.
  const Num perSideOverride = Num("0.0012");

  const auto H = palvalidator::filtering::makeCostStressHurdles<Num>(
      metaCalc, std::optional{S}, trades, /*configuredPerSide=*/perSideOverride);

  // perSideBase = max(configuredPerSide, mean/2) = max(0.0012, 0.003/2=0.0015) = 0.0015
  REQUIRE(H.perSideBase == Num("0.0015"));
  const Num expectedCostBase = trades * (mkc_timeseries::DecimalConstants<Num>::DecimalTwo * H.perSideBase) * Num("1.5");

  REQUIRE(H.baseHurdle == expectedCostBase);
  REQUIRE(H.baseHurdle > Num("0.08")); // should exceed RF hurdle (8%)

  // Stressed (legacy) use per-side from (mean + k*Qn)/2, then apply buffer and compare with RF
  const Num perSide1q = (S.mean + S.qn) / mkc_timeseries::DecimalConstants<Num>::DecimalTwo;           // (0.003+0.001)/2 = 0.002
  const Num perSide2q = (S.mean + Num("2.0")*S.qn) / mkc_timeseries::DecimalConstants<Num>::DecimalTwo; // 0.0025
  const Num perSide3q = (S.mean + Num("3.0")*S.qn) / mkc_timeseries::DecimalConstants<Num>::DecimalTwo; // 0.003

  const auto buffered = [&](const Num& perSide) {
    const Num rt = mkc_timeseries::DecimalConstants<Num>::DecimalTwo * perSide;
    const Num costReq = trades * rt * Num("1.5");
    // Legacy final = max(RF, costReq). With these params, costReq should be ≥ RF.
    return costReq;
  };

  REQUIRE(H.h_1q == buffered(perSide1q));
  REQUIRE(H.h_2q == buffered(perSide2q));
  REQUIRE(H.h_3q == buffered(perSide3q));
}
