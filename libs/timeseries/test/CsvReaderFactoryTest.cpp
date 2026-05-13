// CsvReaderFactoryTest.cpp
//
// Catch2 unit tests for libs/timeseries/CsvReaderFactory.h.
//
// Test surface:
//   - toString(CsvFileFormatType)
//   - csvFileFormatFromString(std::string)
//   - csvFileFormatFromInt(int)
//   - createTimeSeriesCsvReader<Decimal>(...)        (factory: enum -> reader)
//   - loadOhlcTimeSeries<Decimal>(...)               (one-shot load helper)
//   - loadOhlcTimeSeriesForSymbol<Decimal>(...)      (symbol-aware load helper)
//
// Suggested location:  libs/timeseries/test/CsvReaderFactoryTest.cpp
//
// Catch2 include is for v3. For Catch2 v2 replace the include with:
//   #include <catch2/catch.hpp>

#include <catch2/catch_test_macros.hpp>

#include "CsvReaderFactory.h"
#include "TimeSeriesCsvReader.h"
#include "TimeSeries.h"
#include "TimeSeriesException.h"
#include "TimeSeriesEntry.h"
#include "DecimalConstants.h"
#include "number.h"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>

#include <boost/date_time/gregorian/gregorian.hpp>

using namespace mkc_timeseries;
using Num = num::DefaultNumber;
namespace fs = std::filesystem;

// ---------------------------------------------------------------------------
// Test helpers: scratch CSV files
// ---------------------------------------------------------------------------
namespace {

/**
 * RAII scratch file in the OS temp directory. Creates the file with the
 * given contents on construction and removes it on destruction.
 */
class ScratchFile
{
public:
    explicit ScratchFile(const std::string& contents = "")
        : mPath(makeUniquePath())
    {
        std::ofstream out(mPath);
        out << contents;
    }
    ~ScratchFile()
    {
        std::error_code ec;
        fs::remove(mPath, ec);  // best effort, swallow errors in dtor
    }

    ScratchFile(const ScratchFile&)            = delete;
    ScratchFile& operator=(const ScratchFile&) = delete;

    const std::string& path() const { return mPath; }

private:
    static std::string makeUniquePath()
    {
        static std::atomic<unsigned> counter{0};
        const auto stamp =
            std::chrono::steady_clock::now().time_since_epoch().count();
        const auto p = fs::temp_directory_path() /
            ("csvfactory_test_" + std::to_string(stamp) + "_" +
             std::to_string(counter.fetch_add(1)) + ".csv");
        return p.string();
    }

    std::string mPath;
};

// Tiny but valid PAL file: no header row, YYYYMMDD dates, 5 columns. Each
// row uses prices that satisfy low <= open,close <= high so OHLC validation
// in OHLCTimeSeriesEntry doesn't reject them.
constexpr const char* kPalCsv =
    "20240102,100.00,105.00,99.00,104.00\n"
    "20240103,104.00,106.00,103.00,105.50\n"
    "20240104,105.50,107.00,104.50,106.00\n";

// PAL file containing a dividend-adjustment artifact on 2001-10-18:
//   low (9.29097400) > close (9.29097366)
// This violates strict OHLC validation when read with NoRounding. With
// SplitAdjustedEquityRounding, both values snap to 9.29 on the penny grid
// and the validation passes. The flanking bars are clean and on-grid so
// they exercise the no-op pass-through behavior of the policy.
constexpr const char* kPalWithDividendArtifact =
    "20011016,9.50,9.60,9.40,9.55\n"
    "20011017,9.55,9.65,9.30,9.32\n"
    "20011018,9.30097388,9.35097400,9.29097400,9.29097366\n"
    "20011019,9.32,9.40,9.25,9.28\n";

} // namespace

// ===========================================================================
// toString
// ===========================================================================
TEST_CASE("toString returns canonical name for each enum value",
          "[CsvReaderFactory][toString]")
{
    CHECK(toString(CsvFileFormatType::CSI_FUTURES)          == "csi");
    CHECK(toString(CsvFileFormatType::CSI_EXTENDED_FUTURES) == "csi-extended");
    CHECK(toString(CsvFileFormatType::TRADESTATION)         == "tradestation");
    CHECK(toString(CsvFileFormatType::PINNACLE)             == "pinnacle");
    CHECK(toString(CsvFileFormatType::PAL)                  == "pal");
    CHECK(toString(CsvFileFormatType::WEALTH_LAB)           == "wealth-lab");
}

// ===========================================================================
// csvFileFormatFromString
// ===========================================================================
TEST_CASE("csvFileFormatFromString accepts canonical names",
          "[CsvReaderFactory][fromString]")
{
    CHECK(csvFileFormatFromString("csi")          == CsvFileFormatType::CSI_FUTURES);
    CHECK(csvFileFormatFromString("csi-extended") == CsvFileFormatType::CSI_EXTENDED_FUTURES);
    CHECK(csvFileFormatFromString("tradestation") == CsvFileFormatType::TRADESTATION);
    CHECK(csvFileFormatFromString("pinnacle")     == CsvFileFormatType::PINNACLE);
    CHECK(csvFileFormatFromString("pal")          == CsvFileFormatType::PAL);
    CHECK(csvFileFormatFromString("wealth-lab")   == CsvFileFormatType::WEALTH_LAB);
}

TEST_CASE("csvFileFormatFromString accepts documented synonyms",
          "[CsvReaderFactory][fromString]")
{
    CHECK(csvFileFormatFromString("csi-futures")          == CsvFileFormatType::CSI_FUTURES);
    CHECK(csvFileFormatFromString("csi-extended-futures") == CsvFileFormatType::CSI_EXTENDED_FUTURES);
    CHECK(csvFileFormatFromString("ts")                   == CsvFileFormatType::TRADESTATION);
    CHECK(csvFileFormatFromString("wealthlab")            == CsvFileFormatType::WEALTH_LAB);
    CHECK(csvFileFormatFromString("wl")                   == CsvFileFormatType::WEALTH_LAB);
}

TEST_CASE("csvFileFormatFromString is case-insensitive",
          "[CsvReaderFactory][fromString]")
{
    CHECK(csvFileFormatFromString("PAL")          == CsvFileFormatType::PAL);
    CHECK(csvFileFormatFromString("Pal")          == CsvFileFormatType::PAL);
    CHECK(csvFileFormatFromString("TradeStation") == CsvFileFormatType::TRADESTATION);
    CHECK(csvFileFormatFromString("CSI-EXTENDED") == CsvFileFormatType::CSI_EXTENDED_FUTURES);
    CHECK(csvFileFormatFromString("Wealth-Lab")   == CsvFileFormatType::WEALTH_LAB);
}

TEST_CASE("csvFileFormatFromString rejects unknown values",
          "[CsvReaderFactory][fromString]")
{
    CHECK_THROWS_AS(csvFileFormatFromString(""),       std::invalid_argument);
    CHECK_THROWS_AS(csvFileFormatFromString("nope"),   std::invalid_argument);
    CHECK_THROWS_AS(csvFileFormatFromString("csv"),    std::invalid_argument);
    CHECK_THROWS_AS(csvFileFormatFromString("excel"),  std::invalid_argument);
    CHECK_THROWS_AS(csvFileFormatFromString("pal "),   std::invalid_argument);
    CHECK_THROWS_AS(csvFileFormatFromString(" pal"),   std::invalid_argument);
}

TEST_CASE("toString and csvFileFormatFromString round-trip",
          "[CsvReaderFactory][roundtrip]")
{
    constexpr CsvFileFormatType all[] = {
        CsvFileFormatType::CSI_FUTURES,
        CsvFileFormatType::CSI_EXTENDED_FUTURES,
        CsvFileFormatType::TRADESTATION,
        CsvFileFormatType::PINNACLE,
        CsvFileFormatType::PAL,
        CsvFileFormatType::WEALTH_LAB,
    };
    for (auto f : all) {
        CAPTURE(static_cast<int>(f));
        CHECK(csvFileFormatFromString(toString(f)) == f);
    }
}

// ===========================================================================
// csvFileFormatFromInt
// ===========================================================================
TEST_CASE("csvFileFormatFromInt maps legacy codes 1..6",
          "[CsvReaderFactory][fromInt]")
{
    CHECK(csvFileFormatFromInt(1) == CsvFileFormatType::CSI_FUTURES);
    CHECK(csvFileFormatFromInt(2) == CsvFileFormatType::CSI_EXTENDED_FUTURES);
    CHECK(csvFileFormatFromInt(3) == CsvFileFormatType::TRADESTATION);
    CHECK(csvFileFormatFromInt(4) == CsvFileFormatType::PINNACLE);
    CHECK(csvFileFormatFromInt(5) == CsvFileFormatType::PAL);
    CHECK(csvFileFormatFromInt(6) == CsvFileFormatType::WEALTH_LAB);
}

TEST_CASE("csvFileFormatFromInt rejects out-of-range codes",
          "[CsvReaderFactory][fromInt]")
{
    CHECK_THROWS_AS(csvFileFormatFromInt(0),    std::out_of_range);
    CHECK_THROWS_AS(csvFileFormatFromInt(7),    std::out_of_range);
    CHECK_THROWS_AS(csvFileFormatFromInt(-1),   std::out_of_range);
    CHECK_THROWS_AS(csvFileFormatFromInt(9999), std::out_of_range);
}

TEST_CASE("Enum integer values are stable (legacy CLI/config compatibility)",
          "[CsvReaderFactory][fromInt]")
{
    // Guards against an accidental renumbering of the enum that would
    // silently break existing config files / CLI tools that still pass
    // the legacy 1..6 codes.
    CHECK(static_cast<int>(CsvFileFormatType::CSI_FUTURES)          == 1);
    CHECK(static_cast<int>(CsvFileFormatType::CSI_EXTENDED_FUTURES) == 2);
    CHECK(static_cast<int>(CsvFileFormatType::TRADESTATION)         == 3);
    CHECK(static_cast<int>(CsvFileFormatType::PINNACLE)             == 4);
    CHECK(static_cast<int>(CsvFileFormatType::PAL)                  == 5);
    CHECK(static_cast<int>(CsvFileFormatType::WEALTH_LAB)           == 6);
}

// ===========================================================================
// createTimeSeriesCsvReader
// ===========================================================================
TEST_CASE("createTimeSeriesCsvReader returns the correct concrete reader",
          "[CsvReaderFactory][create]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture("");  // empty file is OK: only ctors run, not readFile()

    SECTION("PAL") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::DAILY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<PALFormatCsvReader<Num>>(r));
    }
    SECTION("CSI futures") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::CSI_FUTURES, fixture.path(),
            TimeFrame::DAILY, TradingVolume::CONTRACTS, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<CSIErrorCheckingFuturesCsvReader<Num>>(r));
    }
    SECTION("CSI extended futures") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::CSI_EXTENDED_FUTURES, fixture.path(),
            TimeFrame::DAILY, TradingVolume::CONTRACTS, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<CSIErrorCheckingExtendedFuturesCsvReader<Num>>(r));
    }
    SECTION("Pinnacle") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::PINNACLE, fixture.path(),
            TimeFrame::DAILY, TradingVolume::CONTRACTS, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<PinnacleErrorCheckingFormatCsvReader<Num>>(r));
    }
    SECTION("Wealth-Lab") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::WEALTH_LAB, fixture.path(),
            TimeFrame::DAILY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<WealthLabCsvReader<Num>>(r));
    }
}

TEST_CASE("createTimeSeriesCsvReader picks the correct TradeStation variant by timeframe",
          "[CsvReaderFactory][create][tradestation]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture("");

    SECTION("INTRADAY -> TradeStationFormatCsvReader (no per-row error checking)") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::TRADESTATION, fixture.path(),
            TimeFrame::INTRADAY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK      (std::dynamic_pointer_cast<TradeStationFormatCsvReader<Num>>(r));
        CHECK_FALSE(std::dynamic_pointer_cast<TradeStationErrorCheckingFormatCsvReader<Num>>(r));
    }
    SECTION("DAILY -> TradeStationErrorCheckingFormatCsvReader") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::TRADESTATION, fixture.path(),
            TimeFrame::DAILY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<TradeStationErrorCheckingFormatCsvReader<Num>>(r));
    }
    SECTION("WEEKLY -> TradeStationErrorCheckingFormatCsvReader") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::TRADESTATION, fixture.path(),
            TimeFrame::WEEKLY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<TradeStationErrorCheckingFormatCsvReader<Num>>(r));
    }
    SECTION("MONTHLY -> TradeStationErrorCheckingFormatCsvReader") {
        auto r = createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::TRADESTATION, fixture.path(),
            TimeFrame::MONTHLY, TradingVolume::SHARES, tick);
        REQUIRE(r);
        CHECK(std::dynamic_pointer_cast<TradeStationErrorCheckingFormatCsvReader<Num>>(r));
    }
}

TEST_CASE("createTimeSeriesCsvReader propagates timeframe to the reader",
          "[CsvReaderFactory][create]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture("");

    auto r = createTimeSeriesCsvReader<Num>(
        CsvFileFormatType::PAL, fixture.path(),
        TimeFrame::WEEKLY, TradingVolume::SHARES, tick);
    REQUIRE(r);
    CHECK(r->getTimeFrame() == TimeFrame::WEEKLY);
    CHECK(r->getFileName()  == fixture.path());
    CHECK(r->getTick()      == tick);
}

TEST_CASE("createTimeSeriesCsvReader throws when the file does not exist",
          "[CsvReaderFactory][create][error]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    const std::string nonexistent =
        (fs::temp_directory_path() / "csvfactory_does_not_exist_xyz_42.csv").string();

    // Sanity: ensure the path really doesn't exist before testing
    REQUIRE_FALSE(fs::exists(nonexistent));

    CHECK_THROWS_AS(
        createTimeSeriesCsvReader<Num>(
            CsvFileFormatType::PAL, nonexistent,
            TimeFrame::DAILY, TradingVolume::SHARES, tick),
        std::runtime_error);
}

// ===========================================================================
// loadOhlcTimeSeries
// ===========================================================================
TEST_CASE("loadOhlcTimeSeries loads a PAL file end-to-end",
          "[CsvReaderFactory][load]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture(kPalCsv);

    auto series = loadOhlcTimeSeries<Num>(
        CsvFileFormatType::PAL, fixture.path(),
        TimeFrame::DAILY, TradingVolume::SHARES, tick);

    REQUIRE(series);
    CHECK(series->getNumEntries()  == 3u);
    CHECK(series->getTimeFrame()   == TimeFrame::DAILY);
    CHECK(series->getVolumeUnits() == TradingVolume::SHARES);

    // First entry round-trip
    auto it = series->beginSortedAccess();
    REQUIRE(it != series->endSortedAccess());
    CHECK(it->getDateValue()  == boost::gregorian::date(2024, 1, 2));
    CHECK(it->getOpenValue()  == num::fromString<Num>("100.00"));
    CHECK(it->getHighValue()  == num::fromString<Num>("105.00"));
    CHECK(it->getLowValue()   == num::fromString<Num>("99.00"));
    CHECK(it->getCloseValue() == num::fromString<Num>("104.00"));
    CHECK(it->getTimeFrame()  == TimeFrame::DAILY);

    // Last entry sanity
    auto last = std::prev(series->endSortedAccess());
    CHECK(last->getDateValue() == boost::gregorian::date(2024, 1, 4));
}

TEST_CASE("loadOhlcTimeSeries propagates parse-time errors",
          "[CsvReaderFactory][load][error]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;

    SECTION("Nonexistent file -> std::runtime_error from base ctor") {
        const std::string nonexistent =
            (fs::temp_directory_path() / "csvfactory_load_nope_99.csv").string();
        REQUIRE_FALSE(fs::exists(nonexistent));
        CHECK_THROWS_AS(
            loadOhlcTimeSeries<Num>(
                CsvFileFormatType::PAL, nonexistent,
                TimeFrame::DAILY, TradingVolume::SHARES, tick),
            std::runtime_error);
    }

    SECTION("Duplicate timestamps -> TimeSeriesException") {
        // Same date twice -- LookupPolicy::addEntry rejects duplicates.
        const std::string dupes =
            "20240102,100.00,105.00,99.00,104.00\n"
            "20240102,100.00,105.00,99.00,104.00\n";
        ScratchFile fixture(dupes);
        CHECK_THROWS_AS(
            loadOhlcTimeSeries<Num>(
                CsvFileFormatType::PAL, fixture.path(),
                TimeFrame::DAILY, TradingVolume::SHARES, tick),
            TimeSeriesException);
    }

    SECTION("Invalid OHLC (high < low) -> TimeSeriesEntryException") {
        // High=90 is less than low=95: rejected by OHLCTimeSeriesEntry ctor.
        const std::string bad =
            "20240102,92.00,90.00,95.00,93.00\n";
        ScratchFile fixture(bad);
        CHECK_THROWS_AS(
            loadOhlcTimeSeries<Num>(
                CsvFileFormatType::PAL, fixture.path(),
                TimeFrame::DAILY, TradingVolume::SHARES, tick),
            TimeSeriesEntryException);
    }
}

TEST_CASE("loadOhlcTimeSeries on PAL rejects INTRADAY timeframe",
          "[CsvReaderFactory][load][error]")
{
    // PALFormatCsvReader::readFile() explicitly throws std::runtime_error
    // for INTRADAY -- that policy decision should propagate through the
    // factory unchanged.
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture(kPalCsv);

    CHECK_THROWS_AS(
        loadOhlcTimeSeries<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::INTRADAY, TradingVolume::SHARES, tick),
        std::runtime_error);
}

// ===========================================================================
// loadOhlcTimeSeriesForSymbol
//
// The symbol-aware convenience does a SecurityAttributesFactory lookup and
// dispatches by asset class:
//   - Registered equity     -> SplitAdjustedEquityRounding
//   - Registered non-equity -> FuturesRounding
//   - Not registered        -> NoRounding (default)
//
// Lower-level coverage of the policy's snapping math lives in
// SecurityAttributesAwareRoundingTest.cpp; reader-level coverage of policy
// plumbing lives in TimeSeriesCsvReaderPolicyTest.cpp.
// ===========================================================================

TEST_CASE("loadOhlcTimeSeriesForSymbol applies SplitAdjustedEquityRounding for a registered equity symbol",
          "[CsvReaderFactory][loadForSymbol][equity]")
{
    // QQQ is pre-registered as an ETF in SecurityAttributesFactory. ETFs
    // inherit from EquitySecurityAttributes so isEquitySecurity() returns
    // true and the factory selects the equity branch. The file's 2001-10-18
    // bar has a dividend-adjustment artifact (low > close at sub-cent
    // precision) that would throw TimeSeriesEntryException without
    // symbol-aware rounding.
    const Num tick = DecimalConstants<Num>::EquityTick;
    ScratchFile fixture(kPalWithDividendArtifact);

    auto series = loadOhlcTimeSeriesForSymbol<Num>(
        CsvFileFormatType::PAL, fixture.path(),
        TimeFrame::DAILY, TradingVolume::SHARES, tick,
        "QQQ");

    REQUIRE(series);
    CHECK(series->getNumEntries() == 4u);

    SECTION("clean bars on the penny grid pass through unchanged") {
        // 2001-10-16 is already on the penny grid -- policy is a no-op.
        auto it = series->beginSortedAccess();
        REQUIRE(it->getDateValue() == boost::gregorian::date(2001, 10, 16));
        CHECK(it->getOpenValue()  == num::fromString<Num>("9.50"));
        CHECK(it->getHighValue()  == num::fromString<Num>("9.60"));
        CHECK(it->getLowValue()   == num::fromString<Num>("9.40"));
        CHECK(it->getCloseValue() == num::fromString<Num>("9.55"));
    }

    SECTION("artifact bar is snapped so low == close on the penny grid") {
        auto it = series->beginSortedAccess();
        std::advance(it, 2);
        REQUIRE(it->getDateValue() == boost::gregorian::date(2001, 10, 18));
        CHECK(it->getOpenValue()   == num::fromString<Num>("9.30"));
        CHECK(it->getHighValue()   == num::fromString<Num>("9.35"));
        CHECK(it->getLowValue()    == num::fromString<Num>("9.29"));
        CHECK(it->getCloseValue()  == num::fromString<Num>("9.29"));
        CHECK(it->getLowValue() == it->getCloseValue());
    }
}

TEST_CASE("loadOhlcTimeSeriesForSymbol applies FuturesRounding for a registered futures symbol",
          "[CsvReaderFactory][loadForSymbol][futures]")
{
    // @ES (E-mini S&P 500) is registered as a futures contract with tick 0.25.
    // FuturesSecurityAttributes::isEquitySecurity() returns false, so the
    // factory selects the FuturesRounding branch. For futures, the policy
    // skips both the historical fraction widening and Rule 612 sub-penny
    // logic and snaps directly to the tick from SecurityAttributes.
    const Num tick = num::fromString<Num>("0.25");

    SECTION("modern date: snaps to the 0.25 futures tick") {
        // 4350.10 / 0.25 = 17400.4, rem = 0.10 < tickDiv2 (0.125) -> 4350.00.
        const std::string csv = "20240102,4350.10,4350.50,4350.00,4350.25\n";
        ScratchFile fixture(csv);

        auto series = loadOhlcTimeSeriesForSymbol<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::DAILY, TradingVolume::CONTRACTS, tick,
            "@ES");

        REQUIRE(series);
        REQUIRE(series->getNumEntries() == 1u);

        auto it = series->beginSortedAccess();
        CHECK(it->getDateValue()  == boost::gregorian::date(2024, 1, 2));
        CHECK(it->getOpenValue()  == num::fromString<Num>("4350.00"));
        CHECK(it->getHighValue()  == num::fromString<Num>("4350.50"));
        CHECK(it->getLowValue()   == num::fromString<Num>("4350.00"));
        CHECK(it->getCloseValue() == num::fromString<Num>("4350.25"));
    }

    SECTION("pre-2001 date: equity fraction widening does NOT leak through") {
        // 1998-08-15 falls in the 1/16 equity-fraction era. This is the key
        // correctness signal for the equity-vs-non-equity dispatch:
        //   - With FuturesRounding (correct):  1100.10 -> 1100.00 (tick 0.25)
        //   - With equity 1/16 leak (incorrect): 1100.10 -> 1100.125 (tick 0.0625)
        // The assertions verify the futures path was taken.
        const std::string csv = "19980815,1100.10,1100.50,1099.75,1100.00\n";
        ScratchFile fixture(csv);

        auto series = loadOhlcTimeSeriesForSymbol<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::DAILY, TradingVolume::CONTRACTS, tick,
            "@ES");

        REQUIRE(series);
        REQUIRE(series->getNumEntries() == 1u);

        auto it = series->beginSortedAccess();
        CHECK(it->getDateValue()  == boost::gregorian::date(1998, 8, 15));

        // Positive assertion: futures-tick snap took effect.
        CHECK(it->getOpenValue()  == num::fromString<Num>("1100.00"));
        // Negative assertion: equity 1/16 fraction widening did NOT leak.
        CHECK(it->getOpenValue() != num::fromString<Num>("1100.125"));

        CHECK(it->getHighValue()  == num::fromString<Num>("1100.50"));
        CHECK(it->getLowValue()   == num::fromString<Num>("1099.75"));
        CHECK(it->getCloseValue() == num::fromString<Num>("1100.00"));
    }
}

TEST_CASE("loadOhlcTimeSeriesForSymbol falls back to NoRounding for an unregistered symbol",
          "[CsvReaderFactory][loadForSymbol]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;
    // A symbol that is almost certainly not registered in the factory.
    const std::string unregistered = "ZZZ_NOT_A_REAL_SYMBOL_XYZ";

    SECTION("clean data loads with raw prices preserved") {
        ScratchFile fixture(kPalCsv);

        auto series = loadOhlcTimeSeriesForSymbol<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::DAILY, TradingVolume::SHARES, tick,
            unregistered);

        REQUIRE(series);
        CHECK(series->getNumEntries() == 3u);

        auto it = series->beginSortedAccess();
        CHECK(it->getOpenValue()  == num::fromString<Num>("100.00"));
        CHECK(it->getHighValue()  == num::fromString<Num>("105.00"));
        CHECK(it->getLowValue()   == num::fromString<Num>("99.00"));
        CHECK(it->getCloseValue() == num::fromString<Num>("104.00"));
    }

    SECTION("artifact data throws because no rounding policy is applied") {
        // The fallback NoRounding cannot rescue dividend-adjustment artifacts.
        // The strict OHLC validation rejects the 2001-10-18 bar.
        ScratchFile fixture(kPalWithDividendArtifact);

        CHECK_THROWS_AS(
            loadOhlcTimeSeriesForSymbol<Num>(
                CsvFileFormatType::PAL, fixture.path(),
                TimeFrame::DAILY, TradingVolume::SHARES, tick,
                unregistered),
            TimeSeriesEntryException);
    }

    SECTION("empty symbol string behaves the same as an unregistered symbol") {
        // An empty symbol can't match any registered key, so the function
        // takes the same fallback branch as an unknown symbol.
        ScratchFile fixture(kPalCsv);

        auto series = loadOhlcTimeSeriesForSymbol<Num>(
            CsvFileFormatType::PAL, fixture.path(),
            TimeFrame::DAILY, TradingVolume::SHARES, tick,
            "");

        REQUIRE(series);
        CHECK(series->getNumEntries() == 3u);
    }
}

TEST_CASE("loadOhlcTimeSeriesForSymbol propagates parse-time errors",
          "[CsvReaderFactory][loadForSymbol][error]")
{
    const Num tick = DecimalConstants<Num>::EquityTick;

    SECTION("nonexistent file -> std::runtime_error from base ctor") {
        const std::string nonexistent =
            (fs::temp_directory_path() / "csvfactory_load_for_symbol_nope.csv").string();
        REQUIRE_FALSE(fs::exists(nonexistent));

        CHECK_THROWS_AS(
            loadOhlcTimeSeriesForSymbol<Num>(
                CsvFileFormatType::PAL, nonexistent,
                TimeFrame::DAILY, TradingVolume::SHARES, tick,
                "QQQ"),
            std::runtime_error);
    }

    SECTION("duplicate timestamps -> TimeSeriesException (policy does not suppress it)") {
        // Symbol-aware rounding operates on prices, not on entry uniqueness;
        // duplicate timestamps must still propagate as TimeSeriesException.
        const std::string dupes =
            "20240102,100.00,105.00,99.00,104.00\n"
            "20240102,100.00,105.00,99.00,104.00\n";
        ScratchFile fixture(dupes);

        CHECK_THROWS_AS(
            loadOhlcTimeSeriesForSymbol<Num>(
                CsvFileFormatType::PAL, fixture.path(),
                TimeFrame::DAILY, TradingVolume::SHARES, tick,
                "QQQ"),
            TimeSeriesException);
    }

    SECTION("genuinely invalid OHLC (beyond tolerance) -> TimeSeriesEntryException") {
        // High=90 is far below low=95 -- this is not a sub-cent rounding
        // artifact, it's a genuine data error. Even with QQQ's rounding policy
        // active, the strict OHLC validation rejects the bar.
        const std::string bad =
            "20240102,92.00,90.00,95.00,93.00\n";
        ScratchFile fixture(bad);

        CHECK_THROWS_AS(
            loadOhlcTimeSeriesForSymbol<Num>(
                CsvFileFormatType::PAL, fixture.path(),
                TimeFrame::DAILY, TradingVolume::SHARES, tick,
                "QQQ"),
            TimeSeriesEntryException);
    }
}
