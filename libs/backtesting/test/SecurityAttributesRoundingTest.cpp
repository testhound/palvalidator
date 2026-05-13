#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <boost/date_time/gregorian/gregorian.hpp>
#include "TestUtils.h"
#include "RoundingPolicies.h"
#include "SecurityAttributes.h"

using num::DefaultNumber;
using mkc_timeseries::NoFractions;
using mkc_timeseries::NysePre2001Fractions;
using mkc_timeseries::Rule612SubPenny;
using mkc_timeseries::SecurityAttributes;
using mkc_timeseries::CommonStockSecurityAttributes;
using mkc_timeseries::FuturesSecurityAttributes;
using mkc_timeseries::SecurityAttributesAwareRounding;
using mkc_timeseries::SplitAdjustedEquityRounding;
using mkc_timeseries::UnadjustedEquityRounding;

// ─────────────────────────────────────────────────────────────────────────────
// Helpers shared across test cases
// ─────────────────────────────────────────────────────────────────────────────
namespace {

    // CommonStockSecurityAttributes hardcodes the tick to DecimalConstants::EquityTick
    // (0.01), so the equity helper takes no tick parameter.
    std::shared_ptr<SecurityAttributes<DefaultNumber>>
    makeEquityAttrs(const std::string& symbol = "TEST_EQ")
    {
        return std::make_shared<CommonStockSecurityAttributes<DefaultNumber>>(
            symbol, "Test Equity", boost::gregorian::date(1990, 1, 1));
    }

    std::shared_ptr<SecurityAttributes<DefaultNumber>>
    makeFuturesAttrs(const DefaultNumber& tick = createDecimal("0.25"),
                     const std::string& symbol = "TEST_FUT")
    {
        return std::make_shared<FuturesSecurityAttributes<DefaultNumber>>(
            symbol, "Test Future",
            createDecimal("50.0"),   // big point value (arbitrary for these tests)
            tick,
            boost::gregorian::date(1990, 1, 1));
    }

    // Reader-supplied tick and tickDiv2 — the symbol-aware policy must ignore
    // these and compute its own tick from the SecurityAttributes.
    const DefaultNumber IGNORED_TICK     = createDecimal("0.05");
    const DefaultNumber IGNORED_TICKDIV2 = createDecimal("0.025");
    const DefaultNumber ZERO             = createDecimal("0.0");

    // Date constants exercising NysePre2001Fractions regime boundaries.
    // The policy rule:
    //   d <  1997-06-01 : 1/8 grid
    //   d <  2001-04-09 : 1/16 grid
    //   d >= 2001-04-09 : decimal grid
    const boost::gregorian::date DATE_PRE_1997   (1996, 12, 31);
    const boost::gregorian::date DATE_LAST_1_8   (1997,  5, 31);
    const boost::gregorian::date DATE_FIRST_1_16 (1997,  6,  1);
    const boost::gregorian::date DATE_LAST_1_16  (2001,  4,  8);
    const boost::gregorian::date DATE_FIRST_DEC  (2001,  4,  9);
    const boost::gregorian::date DATE_MODERN     (2024,  6, 15);

    // The user-reported dividend-adjustment artifact date
    const boost::gregorian::date DATE_REPORTED   (2001, 10, 18);

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// Construction
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SecurityAttributesAwareRounding stores and returns its attributes",
          "[rounding][SecurityAttributesAwareRounding]")
{
    auto attrs = makeEquityAttrs();
    SplitAdjustedEquityRounding<DefaultNumber> policy(attrs);

    REQUIRE(policy.getAttributes() == attrs);
}

// ─────────────────────────────────────────────────────────────────────────────
// SplitAdjustedEquityRounding (the default) on modern dates
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SplitAdjustedEquityRounding: modern dates snap to penny grid for prices >= $1",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    SECTION("sub-cent remainder below half-cent rounds down") {
        DefaultNumber price = createDecimal("100.0049");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("100.00"));
    }

    SECTION("sub-cent remainder at half-cent rounds up") {
        DefaultNumber price = createDecimal("100.005");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("100.01"));
    }

    SECTION("price already on the penny grid is unchanged") {
        DefaultNumber price = createDecimal("100.07");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2) == price);
    }

    SECTION("zero is returned as zero") {
        REQUIRE(policy.round(DATE_MODERN, ZERO, IGNORED_TICK, IGNORED_TICKDIV2) == ZERO);
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// The reported dividend-adjustment artifact case
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SplitAdjustedEquityRounding: dividend-adjustment artifacts at same penny collapse to identical values",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    // The reported case: raw low and close were equal in the source, but a
    // dividend adjustment produced two slightly different sub-penny values.
    // Both must snap to the same penny so strict OHLC validation passes.
    DefaultNumber rawLow   = createDecimal("9.29097400");
    DefaultNumber rawClose = createDecimal("9.29097366");

    DefaultNumber snappedLow   = policy.round(DATE_REPORTED, rawLow,   IGNORED_TICK, IGNORED_TICKDIV2);
    DefaultNumber snappedClose = policy.round(DATE_REPORTED, rawClose, IGNORED_TICK, IGNORED_TICKDIV2);

    REQUIRE(snappedLow == snappedClose);
    REQUIRE(snappedLow == createDecimal("9.29"));
}

// ─────────────────────────────────────────────────────────────────────────────
// SplitAdjustedEquityRounding: sub-$1 prices stay on penny grid
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SplitAdjustedEquityRounding: sub-$1 prices stay on penny grid (sub-penny disabled)",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    SECTION("sub-$1 price with sub-cent remainder rounds to the nearest penny") {
        // 0.50007 → penny grid → 0.50 (remainder 0.00007 < 0.005)
        DefaultNumber price = createDecimal("0.50007");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.50"));
    }

    SECTION("very small sub-$1 prices do not fall through to sub-penny precision") {
        DefaultNumber price = createDecimal("0.12345");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.12"));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// SplitAdjustedEquityRounding: pre-2001 fractional grids
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SplitAdjustedEquityRounding: dates before 1997-06-01 use 1/8 grid",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted][Fractions]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    SECTION("off-grid price snaps to nearest 1/8") {
        // 50.20 with tick=0.125, half=0.0625
        // floor(50.20/0.125)=401, 401*0.125=50.125, rem=0.075 >= 0.0625 → up
        // → 402 * 0.125 = 50.25
        DefaultNumber price = createDecimal("50.20");
        REQUIRE(policy.round(DATE_PRE_1997, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.25"));
    }

    SECTION("on-grid 1/8 price is unchanged") {
        DefaultNumber price = createDecimal("50.125");
        REQUIRE(policy.round(DATE_PRE_1997, price, IGNORED_TICK, IGNORED_TICKDIV2) == price);
    }

    SECTION("last day of 1/8 regime (1997-05-31) still uses 1/8") {
        DefaultNumber price = createDecimal("50.20");
        REQUIRE(policy.round(DATE_LAST_1_8, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.25"));
    }
}

TEST_CASE("SplitAdjustedEquityRounding: dates 1997-06-01..2001-04-08 use 1/16 grid",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted][Fractions]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    SECTION("off-grid price snaps to nearest 1/16") {
        // 50.10 with tick=0.0625, half=0.03125
        // floor(50.10/0.0625)=801, 801*0.0625=50.0625, rem=0.0375 >= 0.03125 → up
        // → 802 * 0.0625 = 50.125
        DefaultNumber price = createDecimal("50.10");
        REQUIRE(policy.round(DATE_FIRST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.125"));
    }

    SECTION("on-grid 1/16 price is unchanged") {
        DefaultNumber price = createDecimal("50.0625");
        REQUIRE(policy.round(DATE_FIRST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2) == price);
    }

    SECTION("last day of 1/16 regime (2001-04-08) still uses 1/16") {
        DefaultNumber price = createDecimal("50.10");
        REQUIRE(policy.round(DATE_LAST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.125"));
    }
}

TEST_CASE("SplitAdjustedEquityRounding: dates 2001-04-09 and later use decimal (penny) grid",
          "[rounding][SecurityAttributesAwareRounding][SplitAdjusted][Fractions]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    // First decimal day: a price that would NOT be on any 1/16 boundary
    DefaultNumber price = createDecimal("50.10");

    SECTION("first day of decimal regime (2001-04-09) snaps to penny, not 1/16") {
        REQUIRE(policy.round(DATE_FIRST_DEC, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.10"));
    }

    SECTION("modern date snaps to penny") {
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.10"));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// UnadjustedEquityRounding: sub-$1 sub-penny behavior
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("UnadjustedEquityRounding: sub-$1 modern prices may use sub-penny grid",
          "[rounding][SecurityAttributesAwareRounding][Unadjusted]")
{
    UnadjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    SECTION("sub-$1 price with sub-cent remainder snaps to 1/100 cent grid") {
        // 0.50007 with tick=0.0001, half=0.00005
        // floor(0.50007/0.0001)=5000, 5000*0.0001=0.5000, rem=0.00007 > 0.00005 → up
        // → 5001 * 0.0001 = 0.5001
        DefaultNumber price = createDecimal("0.50007");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.5001"));
    }

    SECTION("sub-$1 price already on sub-penny grid is unchanged") {
        DefaultNumber price = createDecimal("0.1234");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2) == price);
    }
}

TEST_CASE("UnadjustedEquityRounding: prices >= $1 stay on penny grid (sub-penny rule applies only below $1)",
          "[rounding][SecurityAttributesAwareRounding][Unadjusted]")
{
    UnadjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());

    DefaultNumber price = createDecimal("1.00007");

    REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
         == createDecimal("1.00"));
}

// ─────────────────────────────────────────────────────────────────────────────
// Cross-policy comparison: where do the two aliases differ?
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SplitAdjusted vs Unadjusted: differ only on sub-$1 modern prices with sub-cent precision",
          "[rounding][SecurityAttributesAwareRounding]")
{
    SplitAdjustedEquityRounding<DefaultNumber> splitAdj(makeEquityAttrs());
    UnadjustedEquityRounding<DefaultNumber>    unadj    (makeEquityAttrs());

    SECTION("sub-$1 modern price: split-adjusted rounds to penny, unadjusted to sub-penny") {
        DefaultNumber price = createDecimal("0.50007");
        REQUIRE(splitAdj.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.50"));
        REQUIRE(unadj.round   (DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.5001"));
    }

    SECTION("price >= $1 modern: both produce the same penny-grid result") {
        DefaultNumber price = createDecimal("100.0049");
        REQUIRE(splitAdj.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == unadj.round   (DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2));
    }

    SECTION("pre-2001 date: both produce the same 1/16 result regardless of price magnitude") {
        DefaultNumber price = createDecimal("50.10");
        REQUIRE(splitAdj.round(DATE_FIRST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == unadj.round   (DATE_FIRST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Futures: fraction and sub-penny policies are skipped
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SecurityAttributesAwareRounding (futures): tick comes from attrs and date is irrelevant",
          "[rounding][SecurityAttributesAwareRounding][Futures]")
{
    auto attrs = makeFuturesAttrs(createDecimal("0.25"));
    SplitAdjustedEquityRounding<DefaultNumber> policy(attrs);

    SECTION("snaps to the futures tick (0.25)") {
        // 100.10 with tick=0.25, half=0.125
        // floor(100.10/0.25)=400, 400*0.25=100.00, rem=0.10 < 0.125 → down → 100.00
        DefaultNumber price = createDecimal("100.10");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("100.00"));
    }

    SECTION("pre-1997 date does NOT trigger 1/8 fraction widening for non-equity") {
        // Equity path would have rounded 100.10 to 100.125 (1/8). Futures path
        // must use the futures tick (0.25), giving 100.00.
        DefaultNumber price = createDecimal("100.10");
        REQUIRE(policy.round(DATE_PRE_1997, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("100.00"));
    }

    SECTION("sub-$1 price stays on the futures tick, not the sub-penny grid") {
        // 0.30007 with tick=0.25 → snap to 0.25 (nearest multiple).
        // floor(0.30007/0.25)=1, 1*0.25=0.25, rem=0.05007 < 0.125 → down → 0.25
        DefaultNumber price = createDecimal("0.30007");
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("0.25"));
    }

    SECTION("a different futures tick produces a different grid") {
        auto centTickAttrs = makeFuturesAttrs(createDecimal("0.01"));
        SplitAdjustedEquityRounding<DefaultNumber> centPolicy(centTickAttrs);

        DefaultNumber price = createDecimal("100.0049");
        REQUIRE(centPolicy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("100.00"));
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Reader contract: the reader-supplied tick and tickDiv2 are ignored
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SecurityAttributesAwareRounding: reader's tick and tickDiv2 arguments are ignored",
          "[rounding][SecurityAttributesAwareRounding]")
{
    SplitAdjustedEquityRounding<DefaultNumber> policy(makeEquityAttrs());
    DefaultNumber price = createDecimal("100.0049");

    DefaultNumber resultA = policy.round(DATE_MODERN, price,
                                         createDecimal("0.05"),  createDecimal("0.025"));
    DefaultNumber resultB = policy.round(DATE_MODERN, price,
                                         createDecimal("0.25"),  createDecimal("0.125"));
    DefaultNumber resultC = policy.round(DATE_MODERN, price,
                                         createDecimal("0.0001"), createDecimal("0.00005"));

    REQUIRE(resultA == resultB);
    REQUIRE(resultA == resultC);
    REQUIRE(resultA == createDecimal("100.00"));   // equity penny grid, regardless
}

// ─────────────────────────────────────────────────────────────────────────────
// Custom policy composition: NoFractions disables historical fraction widening
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("SecurityAttributesAwareRounding with NoFractions: pre-2001 dates stay on penny grid",
          "[rounding][SecurityAttributesAwareRounding][CustomComposition]")
{
    // No fraction widening; sub-penny disabled (PricesAreSplitAdjusted=true is the default).
    SecurityAttributesAwareRounding<DefaultNumber,
                                    NoFractions,
                                    Rule612SubPenny,
                                    /*PricesAreSplitAdjusted=*/true>
        policy(makeEquityAttrs());

    DefaultNumber price = createDecimal("50.10");

    SECTION("pre-1997 date: penny grid, not 1/8") {
        REQUIRE(policy.round(DATE_PRE_1997, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.10"));
    }

    SECTION("1998 date: penny grid, not 1/16") {
        REQUIRE(policy.round(DATE_FIRST_1_16, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.10"));
    }

    SECTION("modern date: penny grid (same as the default policy)") {
        REQUIRE(policy.round(DATE_MODERN, price, IGNORED_TICK, IGNORED_TICKDIV2)
             == createDecimal("50.10"));
    }
}
