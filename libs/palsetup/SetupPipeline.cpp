#include "SetupPipeline.h"
#include "BidAskAnalyzer.h"
#include "DirectoryManager.h"
#include "FileOperations.h"
#include "SecurityAttributesFactory.h"
#include "SettingsFile.h"
#include "StatisticsCalculator.h"
#include "TimeSeriesProcessor.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <stdexcept>

namespace mkc_palsetup
{

PreparedSetup prepareSetup(const SetupConfiguration& config, std::ostream& log)
{
    config.getSplitSpecification().validate();

    TimeSeriesProcessor processor(log);
    mkc_timeseries::LoadedOhlcTimeSeries<Num> loaded = processor.loadTimeSeries(config.getFileType(),
                                                                config.getHistoricDataFileName(),
                                                                config.getSecurityTick(),
                                                                config.getTimeFrame());
    auto series = loaded.series;
    CleanStartSelection selection = selectCleanStart(config, *series);
    SplitPlan plan = planSplit(*series, selection.cleanStart.getStartIndex(), config);

    SetupConfiguration recorded = config;
    if (config.getSplitSpecification().byDate()) {
        const double usable = static_cast<double>(plan.usableBars());
        recorded.setSplitPercents(100.0 * plan.inSampleBars() / usable,
                                  100.0 * plan.outOfSampleBars() / usable,
                                  100.0 * plan.reservedBars() / usable);
    }

    SplitTimeSeriesData split = processor.splitTimeSeries(*series, plan, recorded);
    SplitDates dates = describeSplit(split, config.getTimeFrameStr() == "Intraday");
    return PreparedSetup{recorded, series, selection, plan, split, dates, loaded.repairedBars};
}

CombinedStatisticsResults computeTargetsAndStops(const PreparedSetup& setup)
{
    StatisticsCalculator calculator;
    return calculator.calculateSeparateStopAndTarget(setup.split.getInSample(), setup.config.getHoldingPeriod());
}

DirectoryPaths createOutputDirectories(const PreparedSetup& setup, const std::filesystem::path& root,
                                       bool palFiles)
{
    DirectoryManager directories;
    return directories.createDirectoryStructure(setup.config, root, palFiles);
}

namespace
{
// `path` relative to `base`, '/'-separated; absolute if there is no relative path (another drive).
std::string relativeTo(const std::filesystem::path& path, const std::filesystem::path& base)
{
    const std::filesystem::path p = std::filesystem::absolute(path).lexically_normal();
    const std::filesystem::path relative = p.lexically_relative(std::filesystem::absolute(base).lexically_normal());
    return (relative.empty() ? p : relative).generic_string();
}

bool sameDirectory(const std::filesystem::path& a, const std::filesystem::path& b)
{
    return std::filesystem::absolute(a).lexically_normal() == std::filesystem::absolute(b).lexically_normal();
}

// The "validationFiles" records: one per Risk_Reward_* directory, in target-multiple order, with the
// names FileOperations::writeValidationFiles uses and the hash of the data file it wrote.
std::vector<ValidationFileRecord> validationFileRecords(const DirectoryPaths& paths, const std::string& symbol,
                                                        const std::filesystem::path& settingsFile,
                                                        const std::optional<std::filesystem::path>& irFile)
{
    std::vector<ValidationFileRecord> records;
    bool irFileRecorded = false;
    for (const char* multiple : {"0.5", "1.0", "2.0"}) {
        const std::filesystem::path dir = paths.getValDir() / DirectoryManager::riskRewardDirectoryName(multiple);
        const auto& created = paths.getRiskRewardDirs();
        if (std::none_of(created.begin(), created.end(),
                         [&](const std::filesystem::path& d) { return sameDirectory(d, dir); }))
            continue;
        ValidationFileRecord r;
        r.multiple = multiple;
        r.directory = relativeTo(dir, settingsFile.parent_path());
        r.configFile = symbol + "_config.csv";
        r.dataFile = symbol + "_ALL.txt";
        r.dataContentHash = fileContentHash(dir / r.dataFile);
        if (irFile && sameDirectory(irFile->parent_path(), dir)) {
            r.irFile = irFile->filename().string();
            irFileRecorded = true;
        }
        records.push_back(std::move(r));
    }
    if (irFile && !irFileRecorded)
        throw std::invalid_argument("writeValidationOutputs: the IR file " + irFile->string() +
                                    " is not in a Risk_Reward_* directory");
    return records;
}
} // namespace

ValidationOutputs writeValidationOutputs(const PreparedSetup& setup, const CombinedStatisticsResults& stats,
                                         const DirectoryPaths& paths, std::ostream& log,
                                         const std::string& program, const rapidjson::Value* search,
                                         const std::optional<std::filesystem::path>& settingsFile,
                                         const TradeExitSettings* exits,
                                         const std::optional<std::filesystem::path>& irFile)
{
    const SetupConfiguration& config = setup.config;
    BidAskAnalyzer bidAsk(log);
    ValidationOutputs out;
    out.spreads = bidAsk.analyzeSpreads(setup.split.getOutOfSample(), config.getSecurityTick());

    FileOperations files;
    files.writeValidationFiles(paths, setup.split, config, *setup.series, setup.dates);
    files.writeSeparateDetailsFile(paths.getValDir(), config, stats, setup.selection,
                                   setup.split, out.spreads);
    out.settingsFile = settingsFile ? *settingsFile
                                    : paths.getValDir() / (config.getTickerSymbol() + "_settings.json");
    SetupRunRecord record{program, config, *setup.series, setup.selection, setup.dates, stats, setup.plan, search, exits,
                          validationFileRecords(paths, config.getTickerSymbol(), out.settingsFile, irFile)};
    record.repairedBars = setup.repairedBars;
    writeSetupSettingsFileAs(out.settingsFile, record);
    return out;
}

std::string defaultTickerForFile(const std::string& fileName)
{
    const std::string baseName = std::filesystem::path(fileName).stem().string();
    std::string ticker;
    for (char c : baseName) {
        if (!std::isalpha(static_cast<unsigned char>(c)))
            break;
        ticker += c;
    }
    return ticker.empty() ? baseName : ticker;
}

std::optional<Num> securityTickFor(const std::string& symbol)
{
    auto& factory = mkc_timeseries::SecurityAttributesFactory<Num>::instance();
    auto it = factory.getSecurityAttributes(symbol);
    if (it == factory.endSecurityAttributes())
        return std::nullopt;
    return it->second->getTick();
}

} // namespace mkc_palsetup
