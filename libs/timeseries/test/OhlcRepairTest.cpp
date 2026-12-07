// OhlcRepairTest.cpp - loading prices as given with the OHLC repair (DESIGN.md 5.11):
// TimeSeriesCsvReader::setOhlcRepairTolerance, ohlcRepairTolerance and loadOhlcTimeSeriesAsGiven.
//
// dataset/EWZ_ohlc_repair.txt holds the 261 bars of EWZ's WealthData file (EWZ_Daily_WL.csv, the
// only one of 80 WealthData/WealthLab files with the problem) whose OHLC order is broken by
// dividend-adjustment residue, by at most 4.982e-5. Loading them as given must load all 261 and
// repair 260 of them: on 7/19/2002 the low, 8.840621, is above the close, 8.840620995, only in the
// ninth decimal, and num::DefaultNumber (decimal<8>) reads both as 8.84062100, already in order.
// A violation of a hundredth of a tick or more must stay an error, in every format (PAL,
// WealthLab, CSI, CSI extended, TradeStation daily and intraday, Pinnacle).

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include <boost/date_time/gregorian/gregorian.hpp>

#include "CsvReaderFactory.h"
#include "DecimalConstants.h"
#include "TimeSeriesException.h"
#include "number.h"

using namespace mkc_timeseries;
using Num = num::DefaultNumber;
namespace fs = std::filesystem;

namespace
{
  const Num kEquityTick = DecimalConstants<Num>::EquityTick;

  /// A PAL-format file in the temp directory, removed on destruction.
  class ScratchPalFile
  {
  public:
    explicit ScratchPalFile(const std::string& contents)
    {
      static std::atomic<unsigned> counter{0};
      mPath = (fs::temp_directory_path() /
               ("ohlc_repair_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
                "_" + std::to_string(counter.fetch_add(1)) + ".txt")).string();
      std::ofstream(mPath) << contents;
    }
    ~ScratchPalFile() { std::error_code ec; fs::remove(mPath, ec); }
    ScratchPalFile(const ScratchPalFile&) = delete;
    ScratchPalFile& operator=(const ScratchPalFile&) = delete;
    const std::string& path() const { return mPath; }

  private:
    std::string mPath;
  };

  LoadedOhlcTimeSeries<Num> loadPal(const ScratchPalFile& file, const Num& tolerance)
  {
    return loadOhlcTimeSeriesAsGiven<Num>(CsvFileFormatType::PAL, file.path(), TimeFrame::DAILY,
                                          TradingVolume::SHARES, kEquityTick, tolerance);
  }

  /// One valid bar, then a bar whose low is `overshoot` above its close.
  std::string lowAboveClose(const std::string& overshoot)
  {
    const Num close = num::fromString<Num>("100.00");
    const Num low = close + num::fromString<Num>(overshoot);
    return "20240102,100.00,101.00,99.00,100.50\n"
           "20240103,100.50,101.00," + num::toString(low) + ",100.00\n";
  }
}

TEST_CASE("ohlcRepairTolerance is a hundredth of the tick", "[OhlcRepair]")
{
  REQUIRE(ohlcRepairTolerance(kEquityTick) == num::fromString<Num>("0.0001"));
  REQUIRE(ohlcRepairTolerance(num::fromString<Num>("0.25")) == num::fromString<Num>("0.0025"));
}

TEST_CASE("OHLC repair: all 261 out-of-order EWZ bars load, 260 reported as repaired", "[OhlcRepair]")
{
  const LoadedOhlcTimeSeries<Num> loaded =
    loadOhlcTimeSeriesAsGiven<Num>(CsvFileFormatType::WEALTH_LAB, "EWZ_ohlc_repair.txt", TimeFrame::DAILY,
                                   TradingVolume::SHARES, kEquityTick, ohlcRepairTolerance(kEquityTick));

  REQUIRE(loaded.repairedBars == 260);   // the 261st is in order at 8 decimals (above)
  REQUIRE(loaded.series->getNumEntries() == 261);
  for (const auto& bar : loaded.series->getEntriesCopy())
    {
      REQUIRE(bar.getHighValue() >= std::max(bar.getOpenValue(), bar.getCloseValue()));
      REQUIRE(bar.getLowValue() <= std::min(bar.getOpenValue(), bar.getCloseValue()));
    }

  // 7/19/2002: low and close are equal at 8 decimals, so nothing to repair.
  const auto bars = loaded.series->getEntriesCopy();
  const auto it = std::find_if(bars.begin(), bars.end(), [](const auto& b) {
    return b.getDateTime().date() == boost::gregorian::date(2002, 7, 19); });
  REQUIRE(it != bars.end());
  REQUIRE(it->getLowValue() == it->getCloseValue());

  // The first bar, 7/17/2000: 19.04689188, 19.1066, 19.04689188, 19.10664368. The close is kept
  // as given and the high widened to it; nothing is rounded.
  const auto first = loaded.series->getEntriesCopy().front();
  REQUIRE(first.getOpenValue() == num::fromString<Num>("19.04689188"));
  REQUIRE(first.getHighValue() == num::fromString<Num>("19.10664368"));
  REQUIRE(first.getLowValue() == num::fromString<Num>("19.04689188"));
  REQUIRE(first.getCloseValue() == num::fromString<Num>("19.10664368"));
}

TEST_CASE("OHLC repair: without a tolerance the EWZ bars are an error, as before", "[OhlcRepair]")
{
  REQUIRE_THROWS_AS(loadOhlcTimeSeriesAsGiven<Num>(CsvFileFormatType::WEALTH_LAB, "EWZ_ohlc_repair.txt",
                                                   TimeFrame::DAILY, TradingVolume::SHARES, kEquityTick,
                                                   DecimalConstants<Num>::DecimalZero),
                    TimeSeriesEntryException);
}

TEST_CASE("OHLC repair: a violation below the tolerance is repaired, one at or above it is an error",
          "[OhlcRepair]")
{
  const Num tolerance = ohlcRepairTolerance(kEquityTick);   // 0.0001

  SECTION("just below the tolerance: repaired")
    {
      ScratchPalFile file(lowAboveClose("0.00009"));
      const auto loaded = loadPal(file, tolerance);
      REQUIRE(loaded.repairedBars == 1);
      const auto bar = loaded.series->getEntriesCopy().back();
      REQUIRE(bar.getLowValue() == num::fromString<Num>("100.00"));
      REQUIRE(bar.getCloseValue() == num::fromString<Num>("100.00"));
    }
  SECTION("at the tolerance: an error")
    {
      ScratchPalFile file(lowAboveClose("0.0001"));
      REQUIRE_THROWS_AS(loadPal(file, tolerance), TimeSeriesEntryException);
    }
  SECTION("one tick: an error")
    {
      ScratchPalFile file(lowAboveClose("0.01"));
      REQUIRE_THROWS_AS(loadPal(file, tolerance), TimeSeriesEntryException);
    }
  SECTION("more than one tick: an error")
    {
      ScratchPalFile file(lowAboveClose("0.05"));
      REQUIRE_THROWS_AS(loadPal(file, tolerance), TimeSeriesEntryException);
    }
  SECTION("a high below the open by less than the tolerance: repaired")
    {
      ScratchPalFile file("20240102,100.00005,100.00,99.00,99.50\n");
      const auto loaded = loadPal(file, tolerance);
      REQUIRE(loaded.repairedBars == 1);
      REQUIRE(loaded.series->getEntriesCopy().front().getHighValue() == num::fromString<Num>("100.00005"));
    }
}

TEST_CASE("Loading as given keeps every price exactly as in the file", "[OhlcRepair]")
{
  ScratchPalFile file("20240102,147.8119202,147.8119202,143.4498596,145.0077362\n"
                      "20240103,143.0759583,143.636795,139.2124176,139.3370514\n");
  const auto loaded = loadPal(file, ohlcRepairTolerance(kEquityTick));
  REQUIRE(loaded.repairedBars == 0);
  const auto bars = loaded.series->getEntriesCopy();
  REQUIRE(bars[0].getOpenValue() == num::fromString<Num>("147.8119202"));
  REQUIRE(bars[0].getLowValue() == num::fromString<Num>("143.4498596"));
  REQUIRE(bars[1].getHighValue() == num::fromString<Num>("143.636795"));
  REQUIRE(bars[1].getCloseValue() == num::fromString<Num>("139.3370514"));
}

namespace
{
  /// A file in one format: a valid bar, then a bar whose low is above its close by `overshoot`.
  struct FormatCase
  {
    const char* name;
    CsvFileFormatType format;
    TimeFrame::Duration timeFrame;
    std::string header;
    std::string (*row)(const std::string& date, const std::string& o, const std::string& h,
                       const std::string& l, const std::string& c);
    bool errorChecking;   ///< the reader skips a bad bar when the repair is off
  };

  std::string usDate(const std::string& ymd)
  {
    return ymd.substr(4, 2) + "/" + ymd.substr(6, 2) + "/" + ymd.substr(0, 4);
  }

  const FormatCase kFormats[] = {
    {"CSI futures", CsvFileFormatType::CSI_FUTURES, TimeFrame::DAILY, "",
     [](const std::string& d, const std::string& o, const std::string& h, const std::string& l, const std::string& c) {
       return d + "," + o + "," + h + "," + l + "," + c + ",1000,500\n"; }, true},
    {"CSI extended futures", CsvFileFormatType::CSI_EXTENDED_FUTURES, TimeFrame::DAILY, "",
     [](const std::string& d, const std::string& o, const std::string& h, const std::string& l, const std::string& c) {
       return d + "," + o + "," + h + "," + l + "," + c + ",1000,500,20240301," + c + "\n"; }, true},
    {"TradeStation daily", CsvFileFormatType::TRADESTATION, TimeFrame::DAILY,
     "\"Date\",\"Time\",\"Open\",\"High\",\"Low\",\"Close\",\"Vol\",\"OI\"\n",
     [](const std::string& d, const std::string& o, const std::string& h, const std::string& l, const std::string& c) {
       return usDate(d) + ",16:00," + o + "," + h + "," + l + "," + c + ",0,0\n"; }, true},
    {"TradeStation intraday", CsvFileFormatType::TRADESTATION, TimeFrame::INTRADAY,
     "\"Date\",\"Time\",\"Open\",\"High\",\"Low\",\"Close\",\"Up\",\"Down\"\n",
     [](const std::string& d, const std::string& o, const std::string& h, const std::string& l, const std::string& c) {
       return usDate(d) + ",10:00," + o + "," + h + "," + l + "," + c + ",0,0\n"; }, false},
    {"Pinnacle", CsvFileFormatType::PINNACLE, TimeFrame::DAILY, "",
     [](const std::string& d, const std::string& o, const std::string& h, const std::string& l, const std::string& c) {
       return usDate(d) + "," + o + "," + h + "," + l + "," + c + ",1000,500\n"; }, true},
  };

  std::string formatFile(const FormatCase& f, const std::string& overshoot)
  {
    const Num low = num::fromString<Num>("100.00") + num::fromString<Num>(overshoot);
    return f.header + f.row("20240102", "100.00", "101.00", "99.00", "100.50") +
           f.row("20240103", "100.50", "101.00", num::toString(low), "100.00");
  }

  LoadedOhlcTimeSeries<Num> loadFormat(const FormatCase& f, const ScratchPalFile& file, const Num& tolerance)
  {
    return loadOhlcTimeSeriesAsGiven<Num>(f.format, file.path(), f.timeFrame, TradingVolume::SHARES,
                                          kEquityTick, tolerance);
  }
}

TEST_CASE("OHLC repair: every format repairs below a hundredth of a tick and rejects above it",
          "[OhlcRepair]")
{
  const Num tolerance = ohlcRepairTolerance(kEquityTick);
  for (const FormatCase& f : kFormats)
    {
      INFO("format: " << f.name);

      ScratchPalFile repairable(formatFile(f, "0.00005"));
      const auto loaded = loadFormat(f, repairable, tolerance);
      REQUIRE(loaded.repairedBars == 1);
      REQUIRE(loaded.series->getNumEntries() == 2);
      const auto bar = loaded.series->getEntriesCopy().back();
      REQUIRE(bar.getLowValue() == num::fromString<Num>("100.00"));
      REQUIRE(bar.getCloseValue() == num::fromString<Num>("100.00"));
      REQUIRE(bar.getHighValue() == num::fromString<Num>("101.00"));

      ScratchPalFile atTolerance(formatFile(f, "0.0001"));
      REQUIRE_THROWS_AS(loadFormat(f, atTolerance, tolerance), TimeSeriesEntryException);

      ScratchPalFile oneTick(formatFile(f, "0.01"));
      REQUIRE_THROWS_AS(loadFormat(f, oneTick, tolerance), TimeSeriesEntryException);
    }
}

TEST_CASE("OHLC repair off: the error-checking readers still skip a broken bar, as before", "[OhlcRepair]")
{
  for (const FormatCase& f : kFormats)
    {
      INFO("format: " << f.name);
      ScratchPalFile oneTick(formatFile(f, "0.01"));
      if (f.errorChecking)
        REQUIRE(loadFormat(f, oneTick, DecimalConstants<Num>::DecimalZero).series->getNumEntries() == 1);
      else
        REQUIRE_THROWS_AS(loadFormat(f, oneTick, DecimalConstants<Num>::DecimalZero), TimeSeriesEntryException);
    }
}
