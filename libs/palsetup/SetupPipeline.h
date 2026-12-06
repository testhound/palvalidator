#pragma once

// SetupPipeline.h - palsetup's computation without prompts or output (DESIGN.md 9.1, step 9d):
// load the data with symbol-aware rounding, find the clean start, plan and make the split, and
// bootstrap the target/stop. palsetup asks its questions and then calls this; palsearch calls it
// from its command line. Nothing here reads standard input; progress messages (the [Rounding] line)
// go to the stream given.

#include "CleanStartSelection.h"
#include "PalSetupTypes.h"
#include "SplitDates.h"
#include "SplitPlan.h"
#include "TradeExitSettings.h"
#include <filesystem>
#include <memory>
#include <optional>
#include <rapidjson/document.h>
#include <ostream>
#include <string>

namespace mkc_palsetup
{

/// Everything up to (not including) the target/stop bootstrap.
struct PreparedSetup
{
    SetupConfiguration config;   ///< as given; for a date split the percentages are the shares the dates gave
    std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> series;   ///< the whole series as loaded
    CleanStartSelection selection;
    SplitPlan plan;
    SplitTimeSeriesData split;
    SplitDates dates;
};

/**
 * @brief Loads, finds the clean start, plans and makes the split (config.getSplitSpecification()).
 * @throws std::invalid_argument for an inconsistent split request (before the data is read)
 * @throws SplitError if the split cannot be made
 * @throws std::runtime_error if the data cannot be read or has no clean start
 */
PreparedSetup prepareSetup(const SetupConfiguration& config, std::ostream& log);

/// The bootstrapped long and short target/stop of the in-sample period.
CombinedStatisticsResults computeTargetsAndStops(const PreparedSetup& setup);

/// palsetup's directory tree under `root` (DirectoryManager); PAL_Files only with `palFiles`.
DirectoryPaths createOutputDirectories(const PreparedSetup& setup, const std::filesystem::path& root,
                                       bool palFiles);

/// What writeValidationOutputs() produced.
struct ValidationOutputs
{
    BidAskSpreadAnalysis spreads;            ///< of the out-of-sample period (in the details file)
    std::filesystem::path settingsFile;
};

/**
 * @brief Writes palsetup's validation files with its writers: in each Risk_Reward_* directory
 *        <SYM>_ALL.txt and <SYM>_config.csv, then <SYM>_OOS.txt, <SYM>_reserved.txt (if any),
 *        <SYM>_Palsetup_Details.txt and the settings file (default <SYM>_settings.json in
 *        Validation_Files). The bid/ask diagnostics go to `log`. The settings file records each
 *        Risk_Reward_* directory and its files ("validationFiles", relative to the settings file);
 *        `irFile`, if given, is a pattern file already written in one of those directories.
 * @throws std::invalid_argument if `irFile` is not in a Risk_Reward_* directory of `paths`
 */
ValidationOutputs writeValidationOutputs(const PreparedSetup& setup, const CombinedStatisticsResults& stats,
                                         const DirectoryPaths& paths, std::ostream& log,
                                         const std::string& program,
                                         const rapidjson::Value* search = nullptr,
                                         const std::optional<std::filesystem::path>& settingsFile = std::nullopt,
                                         const TradeExitSettings* exits = nullptr,
                                         const std::optional<std::filesystem::path>& irFile = std::nullopt);

/// palsetup's default ticker for a data file: the leading letters of its name (QQQ_daily.txt -> QQQ).
std::string defaultTickerForFile(const std::string& fileName);

/// The tick SecurityAttributes gives the symbol, if it knows it.
std::optional<Num> securityTickFor(const std::string& symbol);

} // namespace mkc_palsetup
