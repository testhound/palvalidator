// With a date split, the target/stop bootstrap must receive exactly the in-sample bars: the same
// first bar, last bar and count the plan and the settings file report.
//
// The bootstrap's default master seed is a hash of the ROC series of the bars it is given
// (BootStrapIndicators.h, detail::hashSeries), so the recorded seed identifies its input: it must
// equal the hash of an independently selected in-sample series, and differ when one bar is added or
// removed at either end.

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <string>

#include "BootStrapIndicators.h"
#include "CleanStartSelection.h"
#include "DecimalConstants.h"
#include "SplitPlan.h"
#include "StatisticsCalculator.h"
#include "TimeSeriesIndicators.h"
#include "TimeSeriesProcessor.h"

using namespace mkc_palsetup;
using boost::posix_time::ptime;
using mkc_timeseries::OHLCTimeSeries;

namespace
{
  Num decimalOf(const char* text) { return mkc_timeseries::DecimalConstants<Num>::createDecimal(text); }

  // Bars of `series` with first <= time <= last, selected without the plan.
  OHLCTimeSeries<Num> barsBetween(const OHLCTimeSeries<Num>& series, const ptime& first, const ptime& last)
  {
    OHLCTimeSeries<Num> out(series.getTimeFrame(), series.getVolumeUnits());
    for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
      if (it->getDateTime() >= first && it->getDateTime() <= last)
        out.addEntry(*it);
    return out;
  }

  std::uint64_t seedOf(const OHLCTimeSeries<Num>& bars, int holdingPeriod)
  {
    const auto roc = mkc_timeseries::RocSeries(bars.CloseTimeSeries(), static_cast<uint32_t>(holdingPeriod));
    return mkc_timeseries::detail::hashSeries(roc.getTimeSeriesAsVector());
  }

  // The bar times of the whole series, by index.
  std::vector<ptime> timesOf(const OHLCTimeSeries<Num>& series)
  {
    std::vector<ptime> times;
    for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
      times.push_back(it->getDateTime());
    return times;
  }

  void checkBootstrapInput(SetupConfiguration config, const SplitSpecification& spec,
                           const ptime& expectedFirst, const ptime& expectedLast, std::size_t expectedBars)
  {
    config.setSplitSpecification(spec);
    TimeSeriesProcessor processor;
    const auto series = processor.loadTimeSeries(config.getFileType(), config.getHistoricDataFileName(),
                                                 config.getSecurityTick(), config.getTimeFrame(),
                                                 config.getTickerSymbol());
    const CleanStartSelection selection = selectCleanStart(config, *series);
    const SplitPlan plan = planSplit(*series, selection.cleanStart.getStartIndex(), config);
    const SplitTimeSeriesData split = processor.splitTimeSeries(*series, plan, config);

    // The in-sample series handed to the bootstrap (as palsetup's main does).
    const OHLCTimeSeries<Num>& inSample = split.getInSample();
    REQUIRE(inSample.getNumEntries() == expectedBars);
    CHECK(inSample.getFirstDateTime() == expectedFirst);
    CHECK(inSample.getLastDateTime() == expectedLast);
    CHECK(plan.inSampleBars() == expectedBars);

    StatisticsCalculator calculator;
    const CombinedStatisticsResults stats =
      calculator.calculateSeparateStopAndTarget(inSample, config.getHoldingPeriod());

    // The seed the bootstrap recorded is the hash of exactly these bars.
    const OHLCTimeSeries<Num> expected = barsBetween(*series, expectedFirst, expectedLast);
    REQUIRE(expected.getNumEntries() == expectedBars);
    const std::uint64_t expectedSeed = seedOf(expected, config.getHoldingPeriod());
    CHECK(stats.getLongResults().getBootstrap().masterSeed == expectedSeed);
    CHECK(stats.getShortResults().getBootstrap().masterSeed == expectedSeed);

    // ... and the seed tells one bar more or less at either end apart.
    const std::vector<ptime> times = timesOf(*series);
    const std::size_t firstIndex = plan.inSampleFirst, lastIndex = plan.inSampleEnd - 1;
    REQUIRE(firstIndex > 0);
    REQUIRE(lastIndex + 1 < times.size());
    CHECK(seedOf(barsBetween(*series, times[firstIndex - 1], expectedLast), config.getHoldingPeriod()) != expectedSeed);
    CHECK(seedOf(barsBetween(*series, times[firstIndex + 1], expectedLast), config.getHoldingPeriod()) != expectedSeed);
    CHECK(seedOf(barsBetween(*series, expectedFirst, times[lastIndex + 1]), config.getHoldingPeriod()) != expectedSeed);
    CHECK(seedOf(barsBetween(*series, expectedFirst, times[lastIndex - 1]), config.getHoldingPeriod()) != expectedSeed);

    // The widths are those of the bootstrap run on the expected bars.
    const auto longWidths = mkc_timeseries::ComputeBootStrappedLongStopAndTarget(
      expected, static_cast<uint32_t>(config.getHoldingPeriod()));
    const auto shortWidths = mkc_timeseries::ComputeBootStrappedShortStopAndTarget(
      expected, static_cast<uint32_t>(config.getHoldingPeriod()));
    CHECK(stats.getLongResults().getProfitTargetValue() == longWidths.first);
    CHECK(stats.getLongResults().getStopValue() == longWidths.second);
    CHECK(stats.getShortResults().getProfitTargetValue() == shortWidths.first);
    CHECK(stats.getShortResults().getStopValue() == shortWidths.second);
  }

  ptime day(int y, int m, int d) { return ptime(boost::gregorian::date(y, m, d)); }
  ptime at(int y, int m, int d, int h) { return day(y, m, d) + boost::posix_time::hours(h); }
}

TEST_CASE("Date split: the bootstrap gets exactly the in-sample bars (daily)", "[palsetup][split][bootstrap]")
{
  const SetupConfiguration config("QQQ", "Daily", mkc_timeseries::TimeFrame::DAILY, 5,
                                  PALSETUP_DATASET_DIR "/QQQ.txt", decimalOf("0.01"), 0, false, "",
                                  0, 0, 0, 1);
  SplitSpecification spec;
  spec.inSampleStart = parseSplitBound("20211001", "--is-start");
  spec.inSampleEnd = parseSplitBound("20231231", "--is-end");        // a Sunday
  spec.outOfSampleEnd = parseSplitBound("20241231", "--oos-end");
  // Daily bars carry the default bar time, 15:00.
  checkBootstrapInput(config, spec, at(2021, 10, 1, 15), at(2023, 12, 29, 15), 565);
}

TEST_CASE("Date split: the bootstrap gets exactly the in-sample bars (intraday, holding period 2)",
          "[palsetup][split][bootstrap]")
{
  const SetupConfiguration config("SSO", "Intraday", mkc_timeseries::TimeFrame::INTRADAY, 3,
                                  PALSETUP_DATASET_DIR "/SSO_Hourly.txt", decimalOf("0.01"), 60, false, "",
                                  0, 0, 0, 2);
  SplitSpecification spec;
  spec.inSampleStart = parseSplitBound("20120418T120000", "--is-start");
  spec.inSampleEnd = parseSplitBound("20120508T113000", "--is-end");  // snaps to 11:00
  spec.reservedPercent = 10;
  // 2012-04-18 12:00 .. 2012-05-08 11:00: 4 + 13 trading days x 7 + 3 bars
  checkBootstrapInput(config, spec, at(2012, 4, 18, 12), at(2012, 5, 8, 11), 98);
}
