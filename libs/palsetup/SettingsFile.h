#pragma once

// The settings file (DESIGN.md 9.1, step 9b): <SYM>_settings.json, a record of everything a setup run
// used, written next to the details file. palvalidator reads it in settings mode (and the config CSV
// in its legacy mode); both are written from the same SplitDates, so their dates agree.

#include "CleanStartSelection.h"
#include "PalSetupTypes.h"
#include "SplitDates.h"
#include "SplitPlan.h"
#include "TradeExitSettings.h"
#include <filesystem>
#include <rapidjson/document.h>
#include <string>
#include <vector>

namespace mkc_palsetup
{

/// Bumped when a field changes meaning or is removed (adding a field does not bump it).
constexpr int kSettingsFileVersion = 1;

/// One target multiple's validation directory, as recorded in "validationFiles" (DESIGN.md 9.2):
/// what palvalidator's settings mode loads, without rebuilding the directory naming conventions.
struct ValidationFileRecord
{
    std::string multiple;          ///< "0.5", "1.0" or "2.0"
    std::string directory;         ///< relative to the settings file's directory, '/'-separated
    std::string configFile;        ///< file names within `directory`
    std::string dataFile;
    std::string dataContentHash;   ///< FNV-1a 64 of dataFile (fileContentHash)
    std::string irFile;            ///< empty: no pattern file in this directory
};

/**
 * @brief Everything the settings file records about one run, gathered by the caller (usually
 *        writeValidationOutputs()). The references must stay valid while it is used.
 */
struct SetupRunRecord
{
    std::string program;                                  ///< the program writing the file, e.g. "palsearch"
    const SetupConfiguration& config;
    const mkc_timeseries::OHLCTimeSeries<Num>& data;      ///< the whole series as loaded
    const CleanStartSelection& cleanStart;
    const SplitDates& split;
    const CombinedStatisticsResults& stats;
    const SplitPlan& plan;
    /// A search's own settings (catalog, search parameters), written as "search"; nullptr = none.
    const rapidjson::Value* search = nullptr;
    /// The exit rules a search used, written as "exits" (palvalidator shows them for
    /// reference); nullptr = none.
    const TradeExitSettings* exits = nullptr;
    /// The validation files written, written as "validationFiles"; empty = no section.
    std::vector<ValidationFileRecord> validationFiles = {};
    /// Bars whose OHLC order the load repaired (prices are otherwise as given; DESIGN.md 5.11),
    /// written in "data" as "ohlcRepairedBars".
    std::size_t repairedBars = 0;
};

/// The settings as JSON text (2-space indented, ends with a newline).
/// @throws std::runtime_error if the data file cannot be read for its content hash
std::string setupSettingsJson(const SetupRunRecord& run);

/// Writes <SYM>_settings.json in `directory`; returns its path.
/// @throws std::runtime_error if the file cannot be written
std::filesystem::path writeSetupSettingsFile(const std::filesystem::path& directory,
                                             const SetupRunRecord& run);

/// Writes the settings to `file`.
/// @throws std::runtime_error if the file cannot be written
void writeSetupSettingsFileAs(const std::filesystem::path& file, const SetupRunRecord& run);

/// FNV-1a 64-bit hash of a file's bytes, as 16 lowercase hex digits.
/// @throws std::runtime_error if the file cannot be read
std::string fileContentHash(const std::filesystem::path& file);

/// A decimal value as the outputs print it (the text of the .TRS files and the details file).
std::string decimalText(const Num& value);

} // namespace mkc_palsetup
