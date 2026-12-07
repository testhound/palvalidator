// RankingSignatureTest.cpp - per-bar rankings, grouping, ties, chains.

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>

#include "ConditionPattern.h"
#include "RankingSignature.h"
#include "TestPriceData.h"

using namespace mkc_palsearch;
using palsearch_test::Bar;
using palsearch_test::flat;
using palsearch_test::makePrices;

namespace
{
  PricePoint C(std::uint32_t o) { return PricePoint{PriceField::Close, o}; }
  PricePoint H(std::uint32_t o) { return PricePoint{PriceField::High, o}; }
  PricePoint L(std::uint32_t o) { return PricePoint{PriceField::Low, o}; }

  Template closeTemplate()
  {
    return Template{SearchMode::Close, 1, {C(0), C(1), C(2)}, 2};
  }
}

TEST_CASE("Bars are grouped by the ranking of the template's points", "[RankingSignature]")
{
  // closes: 1 2 3 3 4 2 1 5
  auto prices = makePrices({flat(1), flat(2), flat(3), flat(3), flat(4), flat(2), flat(1), flat(5)});
  const Template tmpl = closeTemplate();
  RankingSignatures sig(prices, tmpl);

  // bar 2: C0=3 C1=2 C2=1      -> C0 > C1 > C2
  // bar 3: 3 3 2               -> tie, skipped
  // bar 4: 4 3 3               -> tie, skipped
  // bar 5: C0=2 C1=4 C2=3      -> C1 > C2 > C0
  // bar 6: C0=1 C1=2 C2=4      -> C2 > C1 > C0
  // bar 7: C0=5 C1=1 C2=2      -> C0 > C2 > C1
  std::size_t totalBars = 0;
  for (const auto& g : sig.groups())
    {
      totalBars += g.bars.size();
      REQUIRE(std::is_sorted(g.bars.begin(), g.bars.end()));
    }
  REQUIRE(sig.groups().size() == 4);
  REQUIRE(totalBars == 4);

  auto chainOf = [&](std::uint32_t bar) {
    for (const auto& g : sig.groups())
      if (std::find(g.bars.begin(), g.bars.end(), bar) != g.bars.end())
        return sig.chain(g.key);
    return std::vector<PricePoint>{};
  };
  REQUIRE(chainOf(2) == std::vector<PricePoint>{C(0), C(1), C(2)});
  REQUIRE(chainOf(5) == std::vector<PricePoint>{C(1), C(2), C(0)});
  REQUIRE(chainOf(6) == std::vector<PricePoint>{C(2), C(1), C(0)});
  REQUIRE(chainOf(7) == std::vector<PricePoint>{C(0), C(2), C(1)});
  REQUIRE(chainOf(3).empty());
  REQUIRE(chainOf(4).empty());
}

TEST_CASE("A group's bars are exactly the bars its chain holds on", "[RankingSignature]")
{
  // A longer, varied series and a mixed template; cross-check with ConditionPattern.
  std::vector<Bar> bars;
  for (int i = 0; i < 300; ++i)
    {
      const double base = 100 + 10 * std::sin(i * 0.37) + (i % 7) * 0.5;
      bars.push_back(Bar{base, base + 1 + (i % 3) * 0.25, base - 1 - (i % 5) * 0.2, base + ((i % 4) - 1.5) * 0.3});
    }
  auto prices = makePrices(bars);
  const Template tmpl{SearchMode::Mixed, 7, {H(0), L(0), C(1), H(2)}, 2};
  RankingSignatures sig(prices, tmpl);

  std::size_t grouped = 0;
  for (const auto& g : sig.groups())
    {
      const ConditionPattern pattern(Side::Long, 1.0, 1.0, chainConditions(sig.chain(g.key), 0));
      REQUIRE(pattern.firingBars(prices) == g.bars);
      grouped += g.bars.size();
    }
  REQUIRE(grouped > 250);   // few ties in this series
}

TEST_CASE("chainConditions applies the delay to every offset", "[RankingSignature]")
{
  const auto conds = chainConditions({C(1), H(0), L(2)}, 3);
  REQUIRE(conds.size() == 2);
  REQUIRE(conds[0] == GreaterThanCondition{C(4), H(3)});
  REQUIRE(conds[1] == GreaterThanCondition{H(3), L(5)});
}

TEST_CASE("No groups when the data is shorter than the template", "[RankingSignature]")
{
  auto prices = makePrices({flat(1), flat(2)});
  const Template tmpl = closeTemplate();
  REQUIRE(RankingSignatures(prices, tmpl).groups().empty());
}
