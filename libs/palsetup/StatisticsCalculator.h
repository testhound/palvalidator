#pragma once

#include "PalSetupTypes.h"
#include "TimeSeries.h"

namespace mkc_palsetup
{

/**
 * @brief Computes each side's profit target and stop from the in-sample returns.
 *
 * Patterns are searched with one target and one stop per side, so they must suit the market:
 * too small and noise decides every trade, too large and few trades resolve. They come from the
 * distribution of the N-bar rate of change (ROC, N = the holding period) of the in-sample closes.
 * The upside width (q90 - q50) and downside width (q50 - q10) of that distribution are
 * bootstrapped (BootStrapIndicators.h in libs/timeseries: stationary block bootstrap, BCa
 * intervals); for a long, the target is the lower bound of the upside width and the stop the upper
 * bound of the downside width, and a short mirrors that. The bootstrap is seeded from the data,
 * so the same in-sample period always gives the same values.
 *
 * Values are percentages of the entry price. Used through computeTargetsAndStops().
 */
class StatisticsCalculator {
public:
    StatisticsCalculator();
    ~StatisticsCalculator() = default;
    
    /**
     * @brief Calculate robust stop and target values using asymmetric method
     */
    StatisticsResults calculateRobustStopAndTarget(
        const mkc_timeseries::OHLCTimeSeries<Num>& inSampleSeries,
        int holdingPeriod);
    
    /**
     * @brief Calculate separate long and short stop and target values
     */
    CombinedStatisticsResults calculateSeparateStopAndTarget(
        const mkc_timeseries::OHLCTimeSeries<Num>& inSampleSeries,
        int holdingPeriod);
    
    /**
     * @brief Validate statistical results and display warnings if needed
     */
    void validateStatistics(const StatisticsResults& stats);

private:
    /**
     * @brief Calculate traditional statistics for reporting
     */
    void calculateTraditionalStatistics(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        int holdingPeriod,
        Num& medianOfRoc,
        Num& robustQn,
        Num& MAD,
        Num& stdDev,
        Num& skew);
    
    /**
     * @brief Compute asymmetric stop and target values
     */
    std::pair<Num, Num> computeAsymmetricStopAndTarget(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        int holdingPeriod);
    
    /**
     * @brief Compute long position stop and target values with partitioned statistics
     */
    LongStatisticsResults computeLongStopAndTarget(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        int holdingPeriod);
    
    /**
     * @brief Compute short position stop and target values with partitioned statistics
     */
    ShortStatisticsResults computeShortStopAndTarget(
        const mkc_timeseries::OHLCTimeSeries<Num>& series,
        int holdingPeriod);
    
    /**
     * @brief Check for statistical warnings and display them
     */
    void checkStatisticalWarnings(const StatisticsResults& stats);
};

} // namespace mkc_palsetup
