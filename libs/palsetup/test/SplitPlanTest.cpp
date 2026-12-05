// libs/palsetup: the split plan (DESIGN.md 9.1, step 9c). QQQ.txt: 906 daily bars 2021-08-20 ..
// 2025-03-31, clean start bar 5 (2021-08-27). SSO_Hourly.txt: 249 hourly bars 2012-04-02 09:00 ..
// 2012-05-22 12:00, clean start bar 70 (2012-04-17 09:00).

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "CleanStartSelection.h"
#include "DecimalConstants.h"
#include "SplitDates.h"
#include "SplitPlan.h"
#include "TimeSeriesProcessor.h"

using namespace mkc_palsetup;
namespace
{
  Num decimalOf(const char* text) { return mkc_timeseries::DecimalConstants<Num>::createDecimal(text); }

  struct Data
  {
    std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> series;
    std::size_t cleanStart;
  };

  SetupConfiguration daily(double is = 60, double oos = 40, double reserved = 0)
  {
    return SetupConfiguration("QQQ", "Daily", mkc_timeseries::TimeFrame::DAILY, 5,
                              PALSETUP_DATASET_DIR "/QQQ.txt", decimalOf("0.01"), 0, false, "",
                              is, oos, reserved, 1);
  }

  SetupConfiguration hourly()
  {
    return SetupConfiguration("SSO", "Intraday", mkc_timeseries::TimeFrame::INTRADAY, 3,
                              PALSETUP_DATASET_DIR "/SSO_Hourly.txt", decimalOf("0.01"), 60, false, "",
                              70, 30, 0, 2);
  }

  const Data& load(const SetupConfiguration& config)
  {
    static std::map<std::string, Data> cache;
    auto it = cache.find(config.getTickerSymbol());
    if (it == cache.end()) {
      TimeSeriesProcessor processor;
      auto series = processor.loadTimeSeries(config.getFileType(), config.getHistoricDataFileName(),
                                             config.getSecurityTick(), config.getTimeFrame(),
                                             config.getTickerSymbol());
      const std::size_t clean = selectCleanStart(config, *series).cleanStart.getStartIndex();
      it = cache.emplace(config.getTickerSymbol(), Data{series, clean}).first;
    }
    return it->second;
  }

  SplitPlan plan(SetupConfiguration config, const SplitSpecification& spec)
  {
    config.setSplitSpecification(spec);
    const Data& data = load(config);
    return planSplit(*data.series, data.cleanStart, config);
  }

  SplitSpecification dates(const char* isEnd, const char* oosEnd = nullptr, const char* isStart = nullptr)
  {
    SplitSpecification spec;
    spec.inSampleEnd = parseSplitBound(isEnd, "--is-end");
    if (oosEnd) spec.outOfSampleEnd = parseSplitBound(oosEnd, "--oos-end");
    if (isStart) spec.inSampleStart = parseSplitBound(isStart, "--is-start");
    return spec;
  }

  std::string barAt(const SetupConfiguration& config, std::size_t index)
  {
    const auto& series = *load(config).series;
    return formatSplitDate(series.getEntriesCopy()[index].getDateTime(),
                           config.getTimeFrameStr() == "Intraday");
  }

  std::string errorOf(const SetupConfiguration& config, const SplitSpecification& spec)
  {
    try {
      plan(config, spec);
    } catch (const SplitError& e) {
      return e.what();
    }
    return "(no error)";
  }
}

TEST_CASE("parseSplitBound accepts YYYYMMDD and YYYYMMDDTHHMMSS only", "[palsetup][split]")
{
  const SplitBound d = parseSplitBound("20231231", "--is-end");
  CHECK_FALSE(d.hasTimeOfDay);
  CHECK(d.time.date() == boost::gregorian::date(2023, 12, 31));
  const SplitBound t = parseSplitBound("20120507T100000", "--is-end");
  CHECK(t.hasTimeOfDay);
  CHECK(t.time.time_of_day() == boost::posix_time::hours(10));
  for (const char* bad : {"2023-12-31", "2023123", "20231331", "20231231T25", "20231231 100000", ""})
    CHECK_THROWS_AS(parseSplitBound(bad, "--is-end"), std::invalid_argument);
}

TEST_CASE("Percent split: palsetup's sizes", "[palsetup][split]")
{
  const SplitPlan p = plan(daily(60, 30, 10), SplitSpecification::byPercent(60, 30, 10));
  CHECK(p.inSampleFirst == 5);
  CHECK(p.inSampleBars() == 540);       // floor(901 * 0.6)
  CHECK(p.outOfSampleBars() == 271);    // the rest after the floored reserve
  CHECK(p.reservedBars() == 90);        // floor(901 * 0.1)
  CHECK(p.reservedEnd == 906);
  REQUIRE(p.warnings.size() == 1);      // 540 < 1000
  CHECK(p.warnings[0] == "In-sample period has 540 bars, fewer than the minimum 1000 (--min-is-bars)");
}

TEST_CASE("Percent split from --is-start", "[palsetup][split]")
{
  SplitSpecification spec;
  spec.inSampleStart = parseSplitBound("20211002", "--is-start");   // a Saturday: snaps to Monday
  const SplitPlan p = plan(daily(), spec);
  CHECK(barAt(daily(), p.inSampleFirst) == "20211004");
  CHECK(p.inSampleBars() == p.usableBars() * 60 / 100);
}

TEST_CASE("Date split: snapping, out-of-sample end, the rest reserved", "[palsetup][split]")
{
  const SplitPlan p = plan(daily(), dates("20231231", "20241231", "20211001"));   // 20231231 is a Sunday
  CHECK(barAt(daily(), p.inSampleFirst) == "20211001");
  CHECK(barAt(daily(), p.inSampleEnd - 1) == "20231229");
  CHECK(barAt(daily(), p.inSampleEnd) == "20240102");
  CHECK(barAt(daily(), p.outOfSampleEnd - 1) == "20241231");
  CHECK(barAt(daily(), p.outOfSampleEnd) == "20250102");
  CHECK(p.reservedEnd == 906);
  CHECK(p.inSampleBars() == 565);
  CHECK(p.outOfSampleBars() == 252);
  CHECK(p.reservedBars() == 60);
}

TEST_CASE("Date split without --oos-end: the reserve percentage from the end", "[palsetup][split]")
{
  SplitSpecification spec = dates("20230630");
  spec.reservedPercent = 10;
  const SplitPlan p = plan(daily(), spec);
  CHECK(p.inSampleFirst == 5);
  CHECK(barAt(daily(), p.inSampleEnd - 1) == "20230630");
  CHECK(p.reservedBars() == 90);        // floor(901 * 0.1), as in the percent split
  CHECK(p.outOfSampleEnd == 906 - 90);
}

TEST_CASE("Date split errors", "[palsetup][split]")
{
  CHECK(errorOf(daily(), dates("20210825", "20241231")) ==
        "--is-end 20210825 is before the clean start (bar 5, 20210827)");
  CHECK(errorOf(daily(), dates("20250401")) == "--is-end 20250401 is after the last bar (20250331)");
  CHECK(errorOf(daily(), dates("20231231", "20250401")) == "--oos-end 20250401 is after the last bar (20250331)");
  CHECK(errorOf(daily(), dates("20231231", "20231231")) ==
        "--oos-end 20231231 is on or before the in-sample end (20231229): the out-of-sample period would be empty");
  CHECK(errorOf(daily(), dates("20231231", nullptr, "20240102")) ==
        "--is-end 20231231 (bar 20231229) is before the in-sample start (20240102)");
  CHECK(errorOf(daily(), dates("20231231", nullptr, "20200101")) ==
        "--is-start 20200101 is before the clean start (bar 5, 20210827)");
  CHECK(errorOf(daily(), dates("20231231T120000")) ==
        "--is-end 20231231T120000: a date-time is only allowed for intraday data; give YYYYMMDD");
  CHECK(errorOf(daily(), dates("20250331")) == "--is-end 20250331 leaves no bars for the out-of-sample period");

  SplitSpecification bigReserve = dates("20240630");
  bigReserve.reservedPercent = 90;
  CHECK(errorOf(daily(), bigReserve).rfind("The out-of-sample period is empty", 0) == 0);

  SplitSpecification oosOnly;
  oosOnly.outOfSampleEnd = parseSplitBound("20241231", "--oos-end");
  CHECK(errorOf(daily(), oosOnly) == "--oos-end needs --is-end (a percentage split sets the out-of-sample size)");
}

TEST_CASE("Minimum period lengths only warn, and are configurable", "[palsetup][split]")
{
  SplitSpecification spec = dates("20231231", "20241231");
  spec.minInSampleBars = 100;
  spec.minOutOfSampleBars = 300;
  const SplitPlan p = plan(daily(), spec);
  REQUIRE(p.warnings.size() == 1);
  CHECK(p.warnings[0] == "Out-of-sample period has 252 bars, fewer than the minimum 300 (--min-oos-bars)");

  spec.minOutOfSampleBars = 252;     // exactly the minimum: no warning
  CHECK(plan(daily(), spec).warnings.empty());
}

TEST_CASE("Intraday: a date means the whole day, a date-time snaps to the bar at or before it", "[palsetup][split]")
{
  const SplitPlan p = plan(hourly(), dates("20120507", "20120518T113000"));
  CHECK(p.inSampleFirst == 70);
  CHECK(barAt(hourly(), p.inSampleEnd - 1) == "20120507T150000");    // last bar of the day
  CHECK(barAt(hourly(), p.inSampleEnd) == "20120508T090000");
  CHECK(barAt(hourly(), p.outOfSampleEnd - 1) == "20120518T110000");
  CHECK(barAt(hourly(), p.outOfSampleEnd) == "20120518T120000");     // the reserve starts mid-day

  // --is-start as a date on the clean-start day: the clean-start bar
  const SplitPlan q = plan(hourly(), dates("20120507T100000", "20120518", "20120417"));
  CHECK(q.inSampleFirst == 70);
  CHECK(barAt(hourly(), q.inSampleEnd - 1) == "20120507T100000");

  CHECK(errorOf(hourly(), dates("20120507", "20120518", "20120417T083000")) ==
        "--is-start 20120417T083000 is before the clean start (bar 70, 20120417T090000)");
}

TEST_CASE("The split follows the plan", "[palsetup][split]")
{
  SetupConfiguration config = daily();
  config.setSplitSpecification(dates("20231231", "20241231"));
  const Data& data = load(config);
  const SplitPlan p = planSplit(*data.series, data.cleanStart, config);
  TimeSeriesProcessor processor;
  const SplitTimeSeriesData split = processor.splitTimeSeries(*data.series, p, config);
  const SplitDates d = describeSplit(split, false);
  CHECK(d.inSample.bars == p.inSampleBars());
  CHECK(d.outOfSample.bars == p.outOfSampleBars());
  CHECK(d.reserved.bars == p.reservedBars());
  CHECK(formatSplitDate(d.inSample.last, false) == "20231229");
  CHECK(formatSplitDate(d.outOfSample.first, false) == "20240102");
  CHECK(formatSplitDate(d.reserved.first, false) == "20250102");
}
