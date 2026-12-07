#pragma once

#include "PalSetupTypes.h"
#include "SplitPlan.h"
#include "CsvReaderFactory.h"
#include "TimeSeriesCsvReader.h"
#include "TimeSeries.h"
#include <memory>
#include <ostream>

namespace mkc_palsetup
{

/**
 * @brief Loads a data file as an OHLC series, splits it into the three periods, and computes the
 *        in-sample indicator series in indicator mode.
 *
 * Loading reads prices exactly as given, as palsearch and palvalidator do (DESIGN.md 5.11): only
 * bars whose OHLC order is broken by less than a hundredth of the tick are repaired. Only order
 * prices are rounded to the tick, later, by the search and the backtester. Used through
 * prepareSetup().
 */
class TimeSeriesProcessor {
public:
    TimeSeriesProcessor();
    /// Progress messages ([Prices], IBS) go to `log` instead of standard output.
    explicit TimeSeriesProcessor(std::ostream& log);
    ~TimeSeriesProcessor() = default;
    
    /**
     * @brief Factory function for creating appropriate time series readers based on file type
     */
    std::shared_ptr<mkc_timeseries::TimeSeriesCsvReader<Num>> createTimeSeriesReader(
        int fileType,
        const std::string& fileName,
        const Num& tick,
        mkc_timeseries::TimeFrame::Duration timeFrame);
    
    /**
     * @brief Load time series from file using the provided reader
     */
    std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> loadTimeSeries(
        std::shared_ptr<mkc_timeseries::TimeSeriesCsvReader<Num>> reader);
    
    /**
     * @brief Loads prices exactly as given (no rounding), repairing only bars whose OHLC order is
     *        broken by less than ohlcRepairTolerance(tick), and logs how many were repaired.
     * @param tick the security's tick (SecurityAttributes, or the default EquityTick)
     */
    mkc_timeseries::LoadedOhlcTimeSeries<Num> loadTimeSeries(int fileType,
                                                             const std::string& fileName,
                                                             const Num& tick,
                                                             mkc_timeseries::TimeFrame::Duration timeFrame);
    /**
     * @brief Split time series into in-sample, out-of-sample, and reserved portions
     */
    SplitTimeSeriesData splitTimeSeries(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        const SplitPlan& plan,
        const SetupConfiguration& config);
    
    /**
     * @brief Calculate technical indicators for the given series
     */
    mkc_timeseries::NumericTimeSeries<Num> calculateIndicators(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        const std::string& indicatorType);

private:
    std::ostream* log_;
    /**
     * @brief Validate time series data for common issues
     */
    void validateTimeSeries(const mkc_timeseries::OHLCTimeSeries<Num>& series);
};

} // namespace mkc_palsetup
