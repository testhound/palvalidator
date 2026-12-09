#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sstream>

#include "filtering/MetaTradingHurdleCalculator.h"
#include "filtering/FilteringTypes.h"

using palvalidator::filtering::meta::MetaCostHurdles;
using palvalidator::filtering::meta::MetaTradingHurdleCalculator;
using palvalidator::filtering::RiskParameters;
using Catch::Matchers::ContainsSubstring;
using Num = num::DefaultNumber;

namespace
{
  RiskParameters risk(const char* rf, const char* premium)
  {
    RiskParameters rp;
    rp.riskFreeRate = Num(rf);
    rp.riskPremium = Num(premium);
    return rp;
  }
}

TEST_CASE("MetaTradingHurdleCalculator: base is RF + premium, stress adds the annualized costs again",
          "[MetaHurdle]")
{
  const MetaTradingHurdleCalculator calc(risk("0.03", "0.05"));
  REQUIRE(calc.calculateRiskFreeHurdle() == Num("0.08"));

  // 40 trades a year at a mean round trip of 0.02% (two ticks on SPY): 0.8% more.
  const MetaCostHurdles h = calc.calculateHurdles(Num("40"), Num("0.0002"));
  REQUIRE(h.getBaseHurdle() == Num("0.08"));
  REQUIRE(h.getStressHurdle() == Num("0.088"));
  REQUIRE(h.getAnnualizedTrades() == Num("40"));
  REQUIRE(h.getMeanRoundTripCost() == Num("0.0002"));

  REQUIRE(h.passes(Num("0.09")));
  REQUIRE_FALSE(h.passes(Num("0.085")));   // above base, not above stress
  REQUIRE_FALSE(h.passes(Num("0.08")));    // strictly above
}

TEST_CASE("MetaTradingHurdleCalculator: without trades the stress hurdle is the base", "[MetaHurdle]")
{
  const MetaTradingHurdleCalculator calc(risk("0.02", "0.04"));
  const MetaCostHurdles h = calc.calculateHurdles(Num("0"), Num("0.001"));
  REQUIRE(h.getBaseHurdle() == Num("0.06"));
  REQUIRE(h.getStressHurdle() == Num("0.06"));
}

TEST_CASE("MetaCostHurdles::print shows the hurdles, the LB and the decision", "[MetaHurdle]")
{
  const MetaTradingHurdleCalculator calc(risk("0.03", "0.05"));
  const MetaCostHurdles h = calc.calculateHurdles(Num("40"), Num("0.0002"));
  std::ostringstream os;
  h.print(os, Num("0.10"), "Meta");
  REQUIRE_THAT(os.str(), ContainsSubstring("[CostHurdle/Meta]"));
  REQUIRE_THAT(os.str(), ContainsSubstring("Base (RF + premium)=8.00000000%"));
  REQUIRE_THAT(os.str(), ContainsSubstring("Stress (+ costs again)=8.80000000%"));
  REQUIRE_THAT(os.str(), ContainsSubstring("PASS"));
}

TEST_CASE("MetaCostHurdles::getBindingHurdle is the hurdle equivalent to passes()", "[MetaHurdle]")
{
  const MetaCostHurdles h(Num("0.08"), Num("0.0870"), Num("18.6"), Num("0.00037"));
  REQUIRE(h.getBindingHurdle() == Num("0.0870"));
  // A bound between the base and the stress hurdle fails both ways of asking.
  REQUIRE_FALSE(h.passes(Num("0.085")));
  REQUIRE_FALSE(Num("0.085") > h.getBindingHurdle());
  REQUIRE(h.passes(Num("0.09")));
  REQUIRE(Num("0.09") > h.getBindingHurdle());

  // Stress below base (no trades / no costs): the base binds.
  const MetaCostHurdles noCost(Num("0.08"), Num("0.08"), Num("0"), Num("0"));
  REQUIRE(noCost.getBindingHurdle() == Num("0.08"));
}
