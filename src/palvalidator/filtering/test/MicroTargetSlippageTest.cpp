// MicroTargetSlippageTest.cpp - the meta-strategy's micro-target slippage-floor auto-tune: the
// average target is in percent, compared with a percent threshold, and printed as it is.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sstream>
#include <string>

#include "DecimalConstants.h"
#include "PalAst.h"
#include "PalStrategy.h"
#include "TestUtils.h"
#include "filtering/MicroTargetSlippage.h"

using namespace palvalidator::filtering;
using namespace mkc_timeseries;
using Catch::Matchers::ContainsSubstring;

namespace
{
  /// A one-condition pattern with the given target and stop (percent, as in an IR file).
  std::shared_ptr<PalStrategy<Num>> strategy(bool isLong, const std::string& target, const std::string& stop)
  {
    auto d = [](const std::string& v) { return std::make_shared<decimal7>(createDecimal(v)); };
    auto desc = std::make_shared<PatternDescription>("IEF_IR.txt", 1, 20200102, d("60.00"), d("40.00"), 21, 2);
    auto condition = std::make_shared<GreaterThanExpr>(std::make_shared<PriceBarClose>(0),
                                                       std::make_shared<PriceBarClose>(1));
    std::shared_ptr<PriceActionLabPattern> pattern;
    if (isLong)
      pattern = std::make_shared<PriceActionLabPattern>(desc, condition, std::make_shared<LongMarketEntryOnOpen>(),
                                                        std::make_shared<LongSideProfitTargetInPercent>(d(target)),
                                                        std::make_shared<LongSideStopLossInPercent>(d(stop)));
    else
      pattern = std::make_shared<PriceActionLabPattern>(desc, condition, std::make_shared<ShortMarketEntryOnOpen>(),
                                                        std::make_shared<ShortSideProfitTargetInPercent>(d(target)),
                                                        std::make_shared<ShortSideStopLossInPercent>(d(stop)));
    auto portfolio = std::make_shared<Portfolio<Num>>("P");
    return makePalStrategy<Num>("s", pattern, portfolio, StrategyOptions(false, 0, 0));
  }

  const Num kTenBps = Num("0.001");
}

TEST_CASE("Micro-target auto-tune: IEF's targets average 0.4818 percent, printed as 0.4818%", "[MicroTargetSlippage]")
{
  // IEF at the 1.0 target multiple: long 0.457369%, short 0.5062686%.
  const std::vector<std::shared_ptr<PalStrategy<Num>>> ief = {strategy(true, "0.457369", "0.3"),
                                                              strategy(false, "0.5062686", "0.3")};
  const auto average = averageProfitTargetPercent(ief);
  REQUIRE(average);
  CHECK(*average == (Num("0.457369") + Num("0.5062686")) / Num(2));

  SECTION("with OOS spread statistics: floor 0, the spread drives the cost")
  {
    std::ostringstream out;
    const OOSSpreadStats spread{Num("0.00010417"), Num("0.00005")};
    const auto floor = effectiveSlippageFloor(average, kTenBps, spread, out);
    CHECK(floor == Num("0.0"));
    CHECK_THAT(out.str(), ContainsSubstring("(Avg Target: 0.4818"));
    CHECK_THAT(out.str(), !ContainsSubstring("48.18"));
    CHECK_THAT(out.str(), ContainsSubstring("OOS spread statistics (0.010417"));
  }
  SECTION("without them: floor 2 bps")
  {
    std::ostringstream out;
    const auto floor = effectiveSlippageFloor(average, kTenBps, std::nullopt, out);
    CHECK(floor == Num("0.0002"));
    CHECK_THAT(out.str(), ContainsSubstring("(Avg Target: 0.4818"));
    CHECK_THAT(out.str(), ContainsSubstring("Lowering floor to 2 bps (0.02"));
  }
}

TEST_CASE("Micro-target auto-tune: 0.75 percent and above keep the configured slippage, silently",
          "[MicroTargetSlippage]")
{
  std::ostringstream out;
  const OOSSpreadStats spread{Num("0.0001"), Num("0.00005")};
  const auto one = averageProfitTargetPercent({strategy(true, "1.0", "0.5"), strategy(false, "1.0", "0.5")});
  CHECK(effectiveSlippageFloor(one, kTenBps, spread, out) == kTenBps);
  // The threshold is strict: exactly 0.75 percent is not micro-target.
  CHECK(effectiveSlippageFloor(Num("0.75"), kTenBps, spread, out) == kTenBps);
  CHECK(effectiveSlippageFloor(Num("0.7499"), kTenBps, spread, out) == Num("0.0"));
  // A 1% target written as a fraction (0.01) would wrongly count as micro-target: units matter.
  CHECK(effectiveSlippageFloor(Num("0.01"), kTenBps, spread, out) == Num("0.0"));
  out.str("");
  // No strategy with a pattern: no auto-tune.
  CHECK_FALSE(averageProfitTargetPercent({}));
  CHECK(effectiveSlippageFloor(std::nullopt, kTenBps, spread, out) == kTenBps);
  CHECK(out.str().empty());
}
