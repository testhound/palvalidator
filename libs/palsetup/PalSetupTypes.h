#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <filesystem>
#include <optional>
#include "TimeFrame.h"
#include "TimeSeries.h"
#include "TradingVolume.h"
#include "number.h"

namespace mkc_palsetup
{

namespace fs = std::filesystem;
using Num = num::DefaultNumber;

/**
 * @brief Configuration for quantization-aware clean start detection
 *
 * The clean-start search applies five window-level quality criteria:
 *   - maxRelTick:             tick/median price ratio not too coarse
 *   - maxZeroFrac:            fraction of close-to-close moves below one tick
 *   - minUniqueLevels:        enough distinct quantized price levels visited
 *   - maxDegenerateBarFrac:   fraction of bars with collapsed intra-bar range (H==L)
 *   - maxLowVolumeBarFrac:    fraction of bars whose volume falls below
 *                             minRelativeVolumeFloor x recent-period median volume
 *
 * The fourth and fifth metrics detect different forms of thin-trading pathology
 * that the close-only relTick/zeroFrac/uniqueLevels cannot see. They use
 * frequency thresholds (rather than min/max checks) so that isolated outliers
 * in otherwise-mature data are tolerated, while clustered violations correctly
 * indicate a regime that is not yet representative of the symbol's mature
 * trading character.
 *
 * For the volume metric specifically, minRelativeVolumeFloor sets the per-bar
 * threshold (a fraction of the recent windowBars median volume), and
 * maxLowVolumeBarFrac caps how many bars in the window are allowed below that
 * threshold. With the defaults of 0.001 and 0.005, a bar counts as "low volume"
 * if it is below 0.1% of the symbol's recent median, and at most ~1 such bar
 * per 200 is tolerated. Symbols whose early history shows systematic
 * sub-threshold trading (clustered low-volume bars) are trimmed past that
 * period; symbols whose early history is mostly mature with rare outliers
 * (one quiet day per year, say) keep that early history.
 *
 * Most effective once OHL fields have been snapped to the correct historical
 * tick grid upstream.
 */
class CleanStartConfig {
public:
    CleanStartConfig(int windowBars = 252,
                    int stabilityBufferBars = 60,
                    double maxRelTick = 0.005,
                    double maxZeroFrac = 0.30,
                    int minUniqueLevels = 60,
                    double maxDegenerateBarFrac = 0.05,
                    double minRelativeVolumeFloor = 0.001,
                    double maxLowVolumeBarFrac = 0.005,
                    int intradayMinutesPerBar = 0)
        : windowBars_(windowBars)
        , stabilityBufferBars_(stabilityBufferBars)
        , maxRelTick_(maxRelTick)
        , maxZeroFrac_(maxZeroFrac)
        , minUniqueLevels_(minUniqueLevels)
        , maxDegenerateBarFrac_(maxDegenerateBarFrac)
        , minRelativeVolumeFloor_(minRelativeVolumeFloor)
        , maxLowVolumeBarFrac_(maxLowVolumeBarFrac)
        , intradayMinutesPerBar_(intradayMinutesPerBar) {}
    
    // Getters
    int getWindowBars() const { return windowBars_; }
    int getStabilityBufferBars() const { return stabilityBufferBars_; }
    double getMaxRelTick() const { return maxRelTick_; }
    double getMaxZeroFrac() const { return maxZeroFrac_; }
    int getMinUniqueLevels() const { return minUniqueLevels_; }
    double getMaxDegenerateBarFrac() const { return maxDegenerateBarFrac_; }
    double getMinRelativeVolumeFloor() const { return minRelativeVolumeFloor_; }
    double getMaxLowVolumeBarFrac() const { return maxLowVolumeBarFrac_; }
    int getIntradayMinutesPerBar() const { return intradayMinutesPerBar_; }
    
    // Modification methods (for timeframe-specific adjustments)
    void adjustForTimeFrame(mkc_timeseries::TimeFrame::Duration timeFrame, size_t totalBars, int intradayMinutes);

private:
    int windowBars_;
    int stabilityBufferBars_;
    double maxRelTick_;
    double maxZeroFrac_;
    int minUniqueLevels_;
    double maxDegenerateBarFrac_;
    double minRelativeVolumeFloor_;
    double maxLowVolumeBarFrac_;
    int intradayMinutesPerBar_;
};

/**
 * @brief Where the usable data starts (the *clean start*) and the measurements that decided it.
 *
 * Early history is often unusable for pattern work: split-adjusted prices of a stock that once
 * traded near $1 sit on a grid that is coarse relative to the price, or the market traded thinly.
 * QuantizationAnalyzer finds the first bar from which the data is fine; getStartIndex() is that
 * bar's index in the whole series, and the split starts there. isFound() is false if no such bar
 * exists (selectCleanStart() then throws). getTick() is the tick the analysis used.
 */
class CleanStartResult {
public:
    CleanStartResult(size_t startIndex = 0,
                    double tick = 0.01,
                    double relTick = 0.0,
                    double zeroFrac = 0.0,
                    double degenerateBarFrac = 0.0,
                    double lowVolumeBarFrac = 0.0,
                    bool found = false)
        : startIndex_(startIndex)
        , tick_(tick)
        , relTick_(relTick)
        , zeroFrac_(zeroFrac)
        , degenerateBarFrac_(degenerateBarFrac)
        , lowVolumeBarFrac_(lowVolumeBarFrac)
        , found_(found) {}
    
    // Getters
    size_t getStartIndex() const { return startIndex_; }
    double getTick() const { return tick_; }
    double getRelTick() const { return relTick_; }
    double getZeroFrac() const { return zeroFrac_; }
    double getDegenerateBarFrac() const { return degenerateBarFrac_; }
    double getLowVolumeBarFrac() const { return lowVolumeBarFrac_; }
    bool isFound() const { return found_; }

private:
    size_t startIndex_;
    double tick_;
    double relTick_;
    double zeroFrac_;
    double degenerateBarFrac_;
    double lowVolumeBarFrac_;
    bool found_;
};

/**
 * @brief The sizes of the clean-start analysis window: bars per window and the buffer of extra
 *        bars the start is moved past (QuantizationAnalyzer::determineWindowParameters).
 */
class WindowParameters {
public:
    WindowParameters(int windowBars, int stabilityBufferBars)
        : windowBars_(windowBars)
        , stabilityBufferBars_(stabilityBufferBars) {}
    
    int getWindowBars() const { return windowBars_; }
    int getStabilityBufferBars() const { return stabilityBufferBars_; }

private:
    int windowBars_;
    int stabilityBufferBars_;
};

/**
 * @brief One boundary of a date split, as the user gave it: YYYYMMDD, or YYYYMMDDTHHMMSS (intraday
 *        data only). Made by parseSplitBound(); planSplit() snaps it to a bar.
 */
struct SplitBound {
    std::string text;                      ///< as given
    boost::posix_time::ptime time;         ///< the date at 00:00, or the date-time
    bool hasTimeOfDay = false;             ///< given as a date-time
};

/**
 * @brief The split request: how the bars after the clean start are divided into the in-sample,
 *        out-of-sample and reserved periods (DESIGN.md 9.1, steps 9c, 9d).
 *
 * The three periods are the backbone of the method: patterns are searched for on the in-sample
 * period only, validated on the out-of-sample period, and the reserved period is kept untouched
 * for a final check later.
 *
 * Without inSampleEnd the split is by percentage (the default, 60 / 40 / 0), from inSampleStart if
 * given. With inSampleEnd it is by date; with outOfSampleEnd everything after it is reserved,
 * otherwise reservedPercent applies. The request is complete in itself: nothing is asked
 * interactively. validate() checks it before any data is read; planSplit() turns it into bars.
 */
struct SplitSpecification {
    double inSamplePercent = 60.0;               ///< percent split only
    double outOfSamplePercent = 40.0;            ///< percent split only
    double reservedPercent = 0.0;                ///< percent split, or date split without outOfSampleEnd
    std::optional<SplitBound> inSampleStart;     ///< snapped to the first bar on or after it
    std::optional<SplitBound> inSampleEnd;       ///< snapped to the last bar on or before it
    std::optional<SplitBound> outOfSampleEnd;    ///< snapped to the last bar on or before it
    std::size_t minInSampleBars = 1000;          ///< shorter periods only warn
    std::size_t minOutOfSampleBars = 250;

    bool byDate() const { return inSampleEnd.has_value(); }

    /// A percent split; the three must add up to 100.
    static SplitSpecification byPercent(double inSample, double outOfSample, double reserved) {
        SplitSpecification spec;
        spec.inSamplePercent = inSample;
        spec.outOfSamplePercent = outOfSample;
        spec.reservedPercent = reserved;
        return spec;
    }

    /// @throws std::invalid_argument if the request is inconsistent (checked before any data is read)
    void validate() const;
};

/**
 * @brief Everything a setup run needs to know: the request the whole library works from.
 *
 * - The data: file name, file type (an int of mkc_timeseries::CsvFileFormat), symbol, timeframe
 *   (as a Duration and as its name: "Daily", "Weekly", "Monthly" or "Intraday"), bar length for
 *   intraday data, and the security tick (0 = take it from SecurityAttributes or the data).
 * - The split: getSplitSpecification(). The three percentages passed to the constructor make the
 *   default percent split; for a date split setSplitSpecification() replaces it, and
 *   setSplitPercents() records the shares the dates gave (they are what the details file prints).
 * - holdingPeriod: the ROC period, in bars, of the returns the target and stop are bootstrapped
 *   from (Roc<N> in the output tree). It is not a limit on how long trades are held.
 * - indicatorMode / selectedIndicator ("IBS"): PAL's input files carry an indicator instead of
 *   prices.
 * - statsOnlyMode: a caller's option (compute and print the statistics, write nothing); the
 *   library itself does not read it.
 *
 * A caller builds it from its own inputs (questions, command-line options) and passes it to
 * prepareSetup(); nothing in the library asks for anything.
 */
class SetupConfiguration {
public:
    SetupConfiguration(const std::string& tickerSymbol,
                      const std::string& timeFrameStr,
                      mkc_timeseries::TimeFrame::Duration timeFrame,
                      int fileType,
                      const std::string& historicDataFileName,
                      const Num& securityTick,
                      int intradayMinutes = 0,
                      bool indicatorMode = false,
                      const std::string& selectedIndicator = "",
                      double insamplePercent = 60.0,
                      double outOfSamplePercent = 40.0,
                      double reservedPercent = 0.0,
                      int holdingPeriod = 1,
                      bool statsOnlyMode = false)
        : tickerSymbol_(tickerSymbol)
        , timeFrameStr_(timeFrameStr)
        , timeFrame_(timeFrame)
        , fileType_(fileType)
        , historicDataFileName_(historicDataFileName)
        , securityTick_(securityTick)
        , intradayMinutes_(intradayMinutes)
        , indicatorMode_(indicatorMode)
        , selectedIndicator_(selectedIndicator)
        , insamplePercent_(insamplePercent)
        , outOfSamplePercent_(outOfSamplePercent)
        , reservedPercent_(reservedPercent)
        , holdingPeriod_(holdingPeriod)
        , statsOnlyMode_(statsOnlyMode)
        , splitSpecification_(SplitSpecification::byPercent(insamplePercent, outOfSamplePercent, reservedPercent)) {}
    
    // Getters
    const std::string& getTickerSymbol() const { return tickerSymbol_; }
    const std::string& getTimeFrameStr() const { return timeFrameStr_; }
    mkc_timeseries::TimeFrame::Duration getTimeFrame() const { return timeFrame_; }
    int getIntradayMinutes() const { return intradayMinutes_; }
    bool isIndicatorMode() const { return indicatorMode_; }
    const std::string& getSelectedIndicator() const { return selectedIndicator_; }
    double getInsamplePercent() const { return insamplePercent_; }
    double getOutOfSamplePercent() const { return outOfSamplePercent_; }
    double getReservedPercent() const { return reservedPercent_; }
    int getHoldingPeriod() const { return holdingPeriod_; }
    int getFileType() const { return fileType_; }
    const std::string& getHistoricDataFileName() const { return historicDataFileName_; }
    const Num& getSecurityTick() const { return securityTick_; }
    bool isStatsOnlyMode() const { return statsOnlyMode_; }
    const SplitSpecification& getSplitSpecification() const { return splitSpecification_; }
    void setSplitSpecification(const SplitSpecification& spec) { splitSpecification_ = spec; }
    /// For a date split: the shares the dates gave (printed and written where the percentages were).
    void setSplitPercents(double inSample, double outOfSample, double reserved) {
        insamplePercent_ = inSample; outOfSamplePercent_ = outOfSample; reservedPercent_ = reserved;
    }
    
    // Validation
    bool validatePercentages() const;

private:
    std::string tickerSymbol_;
    std::string timeFrameStr_;
    mkc_timeseries::TimeFrame::Duration timeFrame_;
    int fileType_;
    std::string historicDataFileName_;
    Num securityTick_;
    int intradayMinutes_;
    bool indicatorMode_;
    std::string selectedIndicator_;
    double insamplePercent_;
    double outOfSamplePercent_;
    double reservedPercent_;
    int holdingPeriod_;
    bool statsOnlyMode_;
    SplitSpecification splitSpecification_;
};

/**
 * @brief The three periods of the split as separate time series, plus the in-sample indicator
 *        series in indicator mode. Made by TimeSeriesProcessor::splitTimeSeries() from a SplitPlan.
 */
class SplitTimeSeriesData {
public:
    SplitTimeSeriesData(mkc_timeseries::TimeFrame::Duration timeFrame,
                       mkc_timeseries::TradingVolume::VolumeUnit volumeUnits)
        : inSample_(timeFrame, volumeUnits)
        , outOfSample_(timeFrame, volumeUnits)
        , reserved_(timeFrame, volumeUnits)
        , inSampleIndicator_(timeFrame) {}
    
    // Getters
    const mkc_timeseries::OHLCTimeSeries<Num>& getInSample() const { return inSample_; }
    const mkc_timeseries::OHLCTimeSeries<Num>& getOutOfSample() const { return outOfSample_; }
    const mkc_timeseries::OHLCTimeSeries<Num>& getReserved() const { return reserved_; }
    const mkc_timeseries::NumericTimeSeries<Num>& getInSampleIndicator() const { return inSampleIndicator_; }
    
    // Non-const getters for modification during splitting
    mkc_timeseries::OHLCTimeSeries<Num>& getInSample() { return inSample_; }
    mkc_timeseries::OHLCTimeSeries<Num>& getOutOfSample() { return outOfSample_; }
    mkc_timeseries::OHLCTimeSeries<Num>& getReserved() { return reserved_; }
    mkc_timeseries::NumericTimeSeries<Num>& getInSampleIndicator() { return inSampleIndicator_; }

private:
    mkc_timeseries::OHLCTimeSeries<Num> inSample_;
    mkc_timeseries::OHLCTimeSeries<Num> outOfSample_;
    mkc_timeseries::OHLCTimeSeries<Num> reserved_;
    mkc_timeseries::NumericTimeSeries<Num> inSampleIndicator_;
};

/**
 * @brief The paths of the output tree DirectoryManager created (README.md shows the layout):
 *        the <SYM>_Validation base, the timeframe and Roc<N> directories, PAL_Files and its pal_N
 *        subdirectories (empty when not created), Validation_Files and its three Risk_Reward_*
 *        directories (target multiples 0.5, 1.0 and 2.0, in that order).
 */
class DirectoryPaths {
public:
    DirectoryPaths(const fs::path& baseDir,
                  const fs::path& timeFrameDir,
                  const fs::path& rocDir,
                  const fs::path& palDir,
                  const fs::path& valDir,
                  const std::vector<fs::path>& riskRewardDirs,
                  const std::vector<fs::path>& palSubDirs)
        : baseDir_(baseDir)
        , timeFrameDir_(timeFrameDir)
        , rocDir_(rocDir)
        , palDir_(palDir)
        , valDir_(valDir)
        , riskRewardDirs_(riskRewardDirs)
        , palSubDirs_(palSubDirs) {}
    
    // Getters
    const fs::path& getBaseDir() const { return baseDir_; }
    const fs::path& getTimeFrameDir() const { return timeFrameDir_; }
    const fs::path& getRocDir() const { return rocDir_; }
    const fs::path& getPalDir() const { return palDir_; }
    const fs::path& getValDir() const { return valDir_; }
    const std::vector<fs::path>& getRiskRewardDirs() const { return riskRewardDirs_; }
    const std::vector<fs::path>& getPalSubDirs() const { return palSubDirs_; }

private:
    fs::path baseDir_;
    fs::path timeFrameDir_;
    fs::path rocDir_;
    fs::path palDir_;
    fs::path valDir_;
    std::vector<fs::path> riskRewardDirs_;
    std::vector<fs::path> palSubDirs_;
};

/**
 * @brief A single target and stop for both sides, with descriptive statistics of the ROC series
 *        (StatisticsCalculator::calculateRobustStopAndTarget). The separate long and short values
 *        (CombinedStatisticsResults) are what the outputs use.
 */
class StatisticsResults {
public:
    StatisticsResults(const Num& profitTargetValue,
                     const Num& stopValue,
                     const Num& medianOfRoc,
                     const Num& robustQn,
                     const Num& MAD,
                     const Num& stdDev,
                     const Num& skew)
        : profitTargetValue_(profitTargetValue)
        , stopValue_(stopValue)
        , medianOfRoc_(medianOfRoc)
        , robustQn_(robustQn)
        , MAD_(MAD)
        , stdDev_(stdDev)
        , skew_(skew) {}
    
    // Getters
    const Num& getProfitTargetValue() const { return profitTargetValue_; }
    const Num& getStopValue() const { return stopValue_; }
    const Num& getMedianOfRoc() const { return medianOfRoc_; }
    const Num& getRobustQn() const { return robustQn_; }
    const Num& getMAD() const { return MAD_; }
    const Num& getStdDev() const { return stdDev_; }
    const Num& getSkew() const { return skew_; }

private:
    Num profitTargetValue_;
    Num stopValue_;
    Num medianOfRoc_;
    Num robustQn_;
    Num MAD_;
    Num stdDev_;
    Num skew_;
};

/**
 * @brief The bootstrap settings actually used for one side's target/stop (recorded in the settings file).
 */
struct BootstrapRecord {
    std::size_t blockLength = 0;      ///< stationary bootstrap mean block length
    std::uint64_t masterSeed = 0;     ///< CRN master seed (default: hash of the in-sample ROC series)
};

/**
 * @brief The long side's profit target and stop, in percent of the entry price, and the
 *        statistics of the ROC series they came from.
 *
 * The target is the lower bound of the bootstrapped upside width of the in-sample ROC
 * distribution (q90 - q50), the stop the upper bound of the downside width (q50 - q10): a
 * conservative target and a generous stop. The partition statistics (median, Qn, skew and count
 * of the positive and negative returns) are reported in the details file. getBootstrap() records
 * the block length and seed used.
 */
class LongStatisticsResults {
public:
    LongStatisticsResults(const Num& profitTargetValue,
                         const Num& stopValue,
                         const Num& posMedian,
                         const Num& posQn,
                         const Num& posSkew,
                         const Num& negMedian,
                         const Num& negSkew,
                         size_t posCount,
                         size_t negCount)
        : profitTargetValue_(profitTargetValue)
        , stopValue_(stopValue)
        , posMedian_(posMedian)
        , posQn_(posQn)
        , posSkew_(posSkew)
        , negMedian_(negMedian)
        , negSkew_(negSkew)
        , posCount_(posCount)
        , negCount_(negCount) {}
    
    // Getters
    const Num& getProfitTargetValue() const { return profitTargetValue_; }
    const Num& getStopValue() const { return stopValue_; }
    const Num& getPosMedian() const { return posMedian_; }
    const Num& getPosQn() const { return posQn_; }
    const Num& getPosSkew() const { return posSkew_; }
    const Num& getNegMedian() const { return negMedian_; }
    const Num& getNegSkew() const { return negSkew_; }
    size_t getPosCount() const { return posCount_; }
    size_t getNegCount() const { return negCount_; }
    const BootstrapRecord& getBootstrap() const { return bootstrap_; }
    void setBootstrap(const BootstrapRecord& bootstrap) { bootstrap_ = bootstrap; }

private:
    Num profitTargetValue_;
    Num stopValue_;
    Num posMedian_;
    Num posQn_;
    Num posSkew_;
    Num negMedian_;
    Num negSkew_;
    size_t posCount_;
    size_t negCount_;
    BootstrapRecord bootstrap_;
};

/**
 * @brief The short side's profit target and stop, in percent of the entry price: the long side's
 *        method mirrored (the target from the downside width, the stop from the upside width).
 */
class ShortStatisticsResults {
public:
    ShortStatisticsResults(const Num& profitTargetValue,
                          const Num& stopValue,
                          const Num& negMedian,
                          const Num& negQn,
                          const Num& negSkew,
                          const Num& posMedian,
                          const Num& posSkew,
                          size_t negCount,
                          size_t posCount)
        : profitTargetValue_(profitTargetValue)
        , stopValue_(stopValue)
        , negMedian_(negMedian)
        , negQn_(negQn)
        , negSkew_(negSkew)
        , posMedian_(posMedian)
        , posSkew_(posSkew)
        , negCount_(negCount)
        , posCount_(posCount) {}
    
    // Getters
    const Num& getProfitTargetValue() const { return profitTargetValue_; }
    const Num& getStopValue() const { return stopValue_; }
    const Num& getNegMedian() const { return negMedian_; }
    const Num& getNegQn() const { return negQn_; }
    const Num& getNegSkew() const { return negSkew_; }
    const Num& getPosMedian() const { return posMedian_; }
    const Num& getPosSkew() const { return posSkew_; }
    size_t getNegCount() const { return negCount_; }
    size_t getPosCount() const { return posCount_; }
    const BootstrapRecord& getBootstrap() const { return bootstrap_; }
    void setBootstrap(const BootstrapRecord& bootstrap) { bootstrap_ = bootstrap; }

private:
    Num profitTargetValue_;
    Num stopValue_;
    Num negMedian_;
    Num negQn_;
    Num negSkew_;
    Num posMedian_;
    Num posSkew_;
    size_t negCount_;
    size_t posCount_;
    BootstrapRecord bootstrap_;
};

/**
 * @brief The long and short targets and stops: what computeTargetsAndStops() returns and every
 *        writer (the .TRS files, the details file, the settings file) reads.
 */
class CombinedStatisticsResults {
public:
    CombinedStatisticsResults(const LongStatisticsResults& longResults,
                             const ShortStatisticsResults& shortResults)
        : longResults_(longResults)
        , shortResults_(shortResults) {}
    
    // Getters
    const LongStatisticsResults& getLongResults() const { return longResults_; }
    const ShortStatisticsResults& getShortResults() const { return shortResults_; }

private:
    LongStatisticsResults longResults_;
    ShortStatisticsResults shortResults_;
};

/**
 * @brief The spreads one estimator found on a series: mean, median and robust Qn (stored as
 *        proportions of price; the get...Percent() functions give percent), and how many values
 *        they came from.
 */
struct SpreadEstimationResults
{
  std::string methodName;           // e.g., "Corwin-Schultz", "Edge"
  size_t measurementCount;          // Number of valid spread calculations
  Num meanSpread;                   // Mean spread (as proportion)
  Num medianSpread;                 // Median spread (as proportion)
  Num robustQnSpread;              // Robust Qn estimator (as proportion)
  bool hasResults;                  // True if valid results were computed
  
  SpreadEstimationResults()
    : methodName("")
    , measurementCount(0)
    , meanSpread(mkc_timeseries::DecimalConstants<Num>::DecimalZero)
    , medianSpread(mkc_timeseries::DecimalConstants<Num>::DecimalZero)
    , robustQnSpread(mkc_timeseries::DecimalConstants<Num>::DecimalZero)
    , hasResults(false)
  {
  }
  
  // Convert spreads to percentage terms
  Num getMeanPercent() const
  {
    return meanSpread * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred;
  }
  
  Num getMedianPercent() const
  {
    return medianSpread * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred;
  }
  
  Num getRobustQnPercent() const
  {
    return robustQnSpread * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred;
  }
};

/**
 * @brief BidAskAnalyzer's result: both estimators' spreads on the out-of-sample period, written to
 *        the details file as an estimate of trading costs.
 */
struct BidAskSpreadAnalysis
{
  size_t totalEntries;                      // Total entries in analyzed series
  SpreadEstimationResults corwinSchultz;    // Corwin-Schultz method results
  SpreadEstimationResults edge;             // Edge method results
  std::string errorMessage;                 // Error message if analysis failed
  bool isValid;                            // True if analysis completed successfully
  
  BidAskSpreadAnalysis()
    : totalEntries(0)
    , errorMessage("")
    , isValid(false)
  {
  }
};

} // namespace mkc_palsetup
