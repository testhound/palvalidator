#pragma once

#include "CleanStartSelection.h"
#include "PalSetupTypes.h"
#include "SplitDates.h"
#include "TimeSeries.h"
#include <filesystem>
#include <vector>

namespace mkc_palsetup
{

namespace fs = std::filesystem;

/**
 * @brief Writes the output files, each in the format its reader expects:
 *        - for PAL: the target/stop files (<SYM>_{0_5,1_0,2_0}_{LONG,SHORT}.TRS) and the in-sample
 *          data (<SYM>_IS.txt) in each PAL_Files/pal_N directory;
 *        - for palvalidator: the config CSV, the data files (<SYM>_ALL.txt, <SYM>_OOS.txt,
 *          <SYM>_reserved.txt);
 *        - for people: the details file (<SYM>_Palsetup_Details.txt; the name is a file-format
 *          convention kept for existing users).
 *        writeValidationOutputs() calls the validation writers; a caller that runs PAL writes the
 *        PAL files itself.
 */
class FileOperations {
public:
    FileOperations();
    ~FileOperations() = default;
    
    /**
     * @brief Write CSV configuration file for permutation testing
     */
    void writeConfigFile(const std::string& outputDir,
                        const std::string& tickerSymbol,
                        const SplitDates& splitDates,
                        const std::string& timeFrame);

    /**
     * @brief The config CSV's FileFormat field for a timeframe ("PAL", or "INTRADAY::TRADESTATION"
     *        for Intraday); palvalidator's settings mode uses the same value (DESIGN.md 9.2).
     */
    static std::string validatorFileFormat(const std::string& timeFrame);
    
    /**
     * @brief Write target/stop files for all PAL subdirectories
     */
    void writeTargetStopFiles(const std::vector<fs::path>& palSubDirs,
                             const std::string& tickerSymbol,
                             const StatisticsResults& stats);
    
    /**
     * @brief Write separate long and short target/stop files for all PAL subdirectories
     */
    void writeSeparateTargetStopFiles(const std::vector<fs::path>& palSubDirs,
                                     const std::string& tickerSymbol,
                                     const CombinedStatisticsResults& stats);
    
    /**
     * @brief Write PAL data files to all subdirectories
     */
    void writeDataFiles(const std::vector<fs::path>& palSubDirs,
                       const SplitTimeSeriesData& splitData,
                       const SetupConfiguration& config);
    
    /**
     * @brief Write validation files to risk-reward directories
     */
    void writeValidationFiles(const DirectoryPaths& paths,
                             const SplitTimeSeriesData& splitData,
                             const SetupConfiguration& config,
                             const mkc_timeseries::OHLCTimeSeries<Num>& completeTimeSeries,
                             const SplitDates& splitDates);
    
    /**
     * @brief Write setup details file with all configuration and results
     */
    void writeDetailsFile(const fs::path& outputPath,
                         const SetupConfiguration& config,
                         const StatisticsResults& stats,
                         const CleanStartSelection& selection);
    
    /**
     * @brief Write setup details file with separate long/short configuration and results
     */
    void writeSeparateDetailsFile(const fs::path& outputPath,
                                 const SetupConfiguration& config,
                                 const CombinedStatisticsResults& stats,
                                 const CleanStartSelection& selection,
                                 const SplitTimeSeriesData& splitData,
                                 const BidAskSpreadAnalysis& spreadAnalysis);

private:
    /**
     * @brief Write a single target/stop file
     */
    void writeTargetStopFile(const fs::path& filePath, const Num& target, const Num& stop);
    
    /**
     * @brief Write a PAL data file (either standard OHLC or indicator-based)
     */
    void writePalDataFile(const fs::path& filePath, 
                         const mkc_timeseries::OHLCTimeSeries<Num>& series,
                         const SetupConfiguration& config,
                         const mkc_timeseries::NumericTimeSeries<Num>* indicator = nullptr);
    
    /**
     * @brief Write a validation data file
     */
    void writeValidationDataFile(const fs::path& filePath,
                                const mkc_timeseries::OHLCTimeSeries<Num>& series,
                                const SetupConfiguration& config);
    
    /**
     * @brief Format date/time for configuration file based on timeframe
     */
    std::string formatDateForConfig(const boost::posix_time::ptime& dateTime, bool isIntraday);
    
    /**
     * @brief Validate that file was written successfully
     */
    void validateFileWrite(const fs::path& filePath);
};

} // namespace mkc_palsetup
