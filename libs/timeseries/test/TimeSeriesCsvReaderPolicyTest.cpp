#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include "TimeSeriesCsvReader.h"
#include "RoundingPolicies.h"
#include "SecurityAttributes.h"
#include "SecurityAttributesFactory.h"
#include "TimeSeriesEntry.h"
#include "TimeFrame.h"
#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <fstream>
#include <iterator>
#include <cstdio>
#include "TestUtils.h"
#include "number.h"

using namespace mkc_timeseries;
using boost::gregorian::date;
using boost::posix_time::ptime;
using num::to_double;

// ======= DecimalApprox matcher for Catch2 =======
// Matches the helper in TimeSeriesCsvReaderTest2.cpp.
template<typename Decimal>
struct DecimalApprox {
    Decimal expected;
    Decimal tolerance;
    DecimalApprox(const Decimal& e, const Decimal& t)
      : expected(e), tolerance(t) {}
};

template<typename Decimal>
bool operator==(const Decimal& actual, const DecimalApprox<Decimal>& approx) {
    return (actual - approx.expected).abs() <= approx.tolerance;
}

template<typename Decimal>
auto decimalApprox(const Decimal& expected, const Decimal& tolerance) {
    return DecimalApprox<Decimal>(expected, tolerance);
}

static const DecimalType DEC_TOL = createDecimal("0.00001");

// ─────────────────────────────────────────────────────────────────────────────
// Shared helper: retrieve QQQ's SecurityAttributes from the singleton factory.
// QQQ is pre-registered in SecurityAttributesFactory as an ETF, so this gives
// us a production-accurate fixture (correct inception date, ETF type, etc.).
// ─────────────────────────────────────────────────────────────────────────────
namespace {

    std::shared_ptr<SecurityAttributes<DecimalType>> makeQQQAttrs() {
        auto& factory = SecurityAttributesFactory<DecimalType>::instance();
        auto it = factory.getSecurityAttributes("QQQ");
        REQUIRE(it != factory.endSecurityAttributes());
        return it->second;
    }

} // namespace

// ─────────────────────────────────────────────────────────────────────────────
// TEST 1 - Regression: PALFormatCsvReader against the originally-reported case
//
// This is the test that justifies the entire refactor. A CSV with the exact
// dividend-adjustment artifact reported by the user (low=9.29097400,
// close=9.29097366 on 2001-10-18) must throw under the default NoRounding
// policy and succeed under SplitAdjustedEquityRounding.
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("PALFormatCsvReader: dividend-adjustment artifact throws without policy, "
          "succeeds with SplitAdjustedEquityRounding",
          "[csv][PAL][SplitAdjusted][Regression]")
{
    const std::string path = "pal_artifact.csv";
    {
        std::ofstream out(path);
        out << "20011016,9.50,9.60,9.40,9.55\n";
        out << "20011017,9.55,9.65,9.30,9.32\n";
        // The reported artifact: low (9.29097400) > close (9.29097366)
        out << "20011018,9.30097388,9.35097400,9.29097400,9.29097366\n";
        out << "20011019,9.32,9.40,9.25,9.28\n";
    }

    SECTION("default NoRounding policy throws TimeSeriesEntryException on the artifact bar")
    {
        PALFormatCsvReader<DecimalType> reader(path);
        REQUIRE_THROWS_AS(reader.readFile(), TimeSeriesEntryException);
    }

    SECTION("SplitAdjustedEquityRounding policy snaps the artifact and succeeds")
    {
        PALFormatCsvReader<DecimalType, SplitAdjustedEquityRounding> reader(
            path,
            TimeFrame::DAILY,
            TradingVolume::SHARES,
            DecimalConstants<DecimalType>::EquityTick,
            SplitAdjustedEquityRounding<DecimalType>(makeQQQAttrs()));

        REQUIRE_NOTHROW(reader.readFile());

        auto ts = reader.getTimeSeries();
        REQUIRE(ts->getNumEntries() == 4);

        // Inspect the 2001-10-18 bar (third entry)
        auto it = ts->beginSortedAccess();
        std::advance(it, 2);
        const auto& artifactBar = *it;

        REQUIRE(artifactBar.getDateValue() == date(2001, 10, 18));
        REQUIRE(artifactBar.getOpenValue()  == decimalApprox(createDecimal("9.30"), DEC_TOL));
        REQUIRE(artifactBar.getHighValue()  == decimalApprox(createDecimal("9.35"), DEC_TOL));
        REQUIRE(artifactBar.getLowValue()   == decimalApprox(createDecimal("9.29"), DEC_TOL));
        REQUIRE(artifactBar.getCloseValue() == decimalApprox(createDecimal("9.29"), DEC_TOL));

        // The originally-violating relationship now holds with equality
        REQUIRE(artifactBar.getLowValue() == artifactBar.getCloseValue());
    }

    std::remove(path.c_str());
}

// ─────────────────────────────────────────────────────────────────────────────
// TEST 2 - Backward compatibility: clean data through the default constructor
//
// A reader instantiated the old way must produce bit-identical output on data
// that has no artifacts. Guards against accidentally changing default behavior
// during future refactors.
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("PALFormatCsvReader default constructor preserves raw prices for clean data",
          "[csv][PAL][BackwardCompat]")
{
    const std::string path = "pal_clean.csv";
    {
        std::ofstream out(path);
        out << "20240101,100.00,101.00,99.00,100.50\n";
        out << "20240102,100.50,102.00,100.00,101.50\n";
        out << "20240103,101.50,103.00,101.00,102.75\n";
    }

    PALFormatCsvReader<DecimalType> reader(path);
    REQUIRE_NOTHROW(reader.readFile());

    auto ts = reader.getTimeSeries();
    REQUIRE(ts->getNumEntries() == 3);

    auto first = *ts->beginSortedAccess();
    REQUIRE(first.getDateValue()  == date(2024, 1, 1));
    REQUIRE(first.getOpenValue()  == decimalApprox(createDecimal("100.00"), DEC_TOL));
    REQUIRE(first.getHighValue()  == decimalApprox(createDecimal("101.00"), DEC_TOL));
    REQUIRE(first.getLowValue()   == decimalApprox(createDecimal("99.00"),  DEC_TOL));
    REQUIRE(first.getCloseValue() == decimalApprox(createDecimal("100.50"), DEC_TOL));

    auto last = *std::prev(ts->endSortedAccess());
    REQUIRE(last.getDateValue()   == date(2024, 1, 3));
    REQUIRE(last.getCloseValue()  == decimalApprox(createDecimal("102.75"), DEC_TOL));

    std::remove(path.c_str());
}

// ─────────────────────────────────────────────────────────────────────────────
// TEST 3 - End-to-end pre-2001 fractions
//
// A 1998 date falls in the 1/16 regime under NysePre2001Fractions. Reading a
// CSV through SplitAdjustedEquityRounding should snap prices to the 1/16 grid.
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("PALFormatCsvReader with SplitAdjustedEquityRounding: pre-2001 dates snap to 1/16 grid",
          "[csv][PAL][SplitAdjusted][Fractions]")
{
    const std::string path = "pal_1998.csv";
    {
        std::ofstream out(path);
        // 1998-08-14 is in the 1/16 regime (1997-06-01 <= date < 2001-04-09)
        // Off-grid prices that we expect to snap up or down to nearest 1/16.
        // tick=0.0625, half=0.03125
        //   50.10 -> 50.125    (rem=0.0375 >= half, round up)
        //   50.30 -> 50.3125   (rem=0.05   >= half, round up)
        //   50.00 -> 50.0000   (already on grid)
        //   50.20 -> 50.1875   (rem=0.0125 < half,  round down)
        out << "19980814,50.10,50.30,50.00,50.20\n";
    }

    PALFormatCsvReader<DecimalType, SplitAdjustedEquityRounding> reader(
        path,
        TimeFrame::DAILY,
        TradingVolume::SHARES,
        DecimalConstants<DecimalType>::EquityTick,
        SplitAdjustedEquityRounding<DecimalType>(makeQQQAttrs()));

    REQUIRE_NOTHROW(reader.readFile());

    auto ts = reader.getTimeSeries();
    REQUIRE(ts->getNumEntries() == 1);

    auto bar = *ts->beginSortedAccess();
    REQUIRE(bar.getDateValue()  == date(1998, 8, 14));
    REQUIRE(bar.getOpenValue()  == decimalApprox(createDecimal("50.125"),  DEC_TOL));
    REQUIRE(bar.getHighValue()  == decimalApprox(createDecimal("50.3125"), DEC_TOL));
    REQUIRE(bar.getLowValue()   == decimalApprox(createDecimal("50.0000"), DEC_TOL));
    REQUIRE(bar.getCloseValue() == decimalApprox(createDecimal("50.1875"), DEC_TOL));

    std::remove(path.c_str());
}

// ─────────────────────────────────────────────────────────────────────────────
// TEST 4 - Regression test repeated for WealthLabCsvReader
//
// Confirms the policy is plumbed correctly through a second reader type. The
// CSV format differs (M/D/YYYY date, Volume column) but the fix is identical.
// ─────────────────────────────────────────────────────────────────────────────

TEST_CASE("WealthLabCsvReader: dividend-adjustment artifact throws without policy, "
          "succeeds with SplitAdjustedEquityRounding",
          "[csv][WealthLab][SplitAdjusted][Regression]")
{
    const std::string path = "wealthlab_artifact.csv";
    {
        std::ofstream out(path);
        out << "Date/Time,Open,High,Low,Close,Volume\n";
        out << "10/16/2001,9.50,9.60,9.40,9.55,1000000\n";
        out << "10/17/2001,9.55,9.65,9.30,9.32,1100000\n";
        out << "10/18/2001,9.30097388,9.35097400,9.29097400,9.29097366,1200000\n";
        out << "10/19/2001,9.32,9.40,9.25,9.28,1300000\n";
    }

    SECTION("default NoRounding policy throws on the artifact bar")
    {
        WealthLabCsvReader<DecimalType> reader(
            path,
            TimeFrame::DAILY,
            TradingVolume::SHARES,
            DecimalConstants<DecimalType>::EquityTick);
        REQUIRE_THROWS_AS(reader.readFile(), TimeSeriesEntryException);
    }

    SECTION("SplitAdjustedEquityRounding policy snaps the artifact and succeeds")
    {
        WealthLabCsvReader<DecimalType, SplitAdjustedEquityRounding> reader(
            path,
            TimeFrame::DAILY,
            TradingVolume::SHARES,
            DecimalConstants<DecimalType>::EquityTick,
            SplitAdjustedEquityRounding<DecimalType>(makeQQQAttrs()));

        REQUIRE_NOTHROW(reader.readFile());

        auto ts = reader.getTimeSeries();
        REQUIRE(ts->getNumEntries() == 4);

        auto it = ts->beginSortedAccess();
        std::advance(it, 2);
        const auto& artifactBar = *it;

        REQUIRE(artifactBar.getDateValue()   == date(2001, 10, 18));
        REQUIRE(artifactBar.getOpenValue()   == decimalApprox(createDecimal("9.30"), DEC_TOL));
        REQUIRE(artifactBar.getHighValue()   == decimalApprox(createDecimal("9.35"), DEC_TOL));
        REQUIRE(artifactBar.getLowValue()    == decimalApprox(createDecimal("9.29"), DEC_TOL));
        REQUIRE(artifactBar.getCloseValue()  == decimalApprox(createDecimal("9.29"), DEC_TOL));
        REQUIRE(artifactBar.getVolumeValue() == decimalApprox(createDecimal("1200000"), DEC_TOL));
        REQUIRE(artifactBar.getLowValue()    == artifactBar.getCloseValue());
    }

    std::remove(path.c_str());
}
