#pragma once

#include "PalSetupTypes.h"
#include "SplitPlan.h"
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
 * Loading goes through CsvReaderFactory with rounding chosen by the symbol's security attributes
 * (a registered equity: split-adjusted equity rounding; a registered non-equity: futures
 * rounding; an unknown symbol: none), so prices sit on the same tick grid the backtester trades on.
 * Used through prepareSetup().
 */
class TimeSeriesProcessor {
public:
    TimeSeriesProcessor();
    /// Progress messages ([Rounding], IBS) go to `log` instead of standard output.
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
    
        std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> loadTimeSeries(int fileType,
    const std::string& fileName,
    const Num& tick,
    mkc_timeseries::TimeFrame::Duration timeFrame,
    const std::string& tickerSymbol);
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
