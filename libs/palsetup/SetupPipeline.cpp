#include "SetupPipeline.h"
#include "BidAskAnalyzer.h"
#include "DirectoryManager.h"
#include "FileOperations.h"
#include "SecurityAttributesFactory.h"
#include "SettingsFile.h"
#include "StatisticsCalculator.h"
#include "TimeSeriesProcessor.h"

#include <cctype>
#include <filesystem>

namespace mkc_palsetup
{

PreparedSetup prepareSetup(const SetupConfiguration& config, std::ostream& log)
{
    config.getSplitSpecification().validate();

    TimeSeriesProcessor processor(log);
    auto series = processor.loadTimeSeries(config.getFileType(), config.getHistoricDataFileName(),
                                           config.getSecurityTick(), config.getTimeFrame(),
                                           config.getTickerSymbol());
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
    return PreparedSetup{recorded, series, selection, plan, split, dates};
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

ValidationOutputs writeValidationOutputs(const PreparedSetup& setup, const CombinedStatisticsResults& stats,
                                         const DirectoryPaths& paths, std::ostream& log,
                                         const std::string& program, const rapidjson::Value* search,
                                         const std::optional<std::filesystem::path>& settingsFile,
                                         const TradeExitSettings* exits)
{
    const SetupConfiguration& config = setup.config;
    BidAskAnalyzer bidAsk(log);
    ValidationOutputs out;
    out.spreads = bidAsk.analyzeSpreads(setup.split.getOutOfSample(), config.getSecurityTick());

    FileOperations files;
    files.writeValidationFiles(paths, setup.split, config, *setup.series, setup.dates);
    files.writeSeparateDetailsFile(paths.getValDir(), config, stats, setup.selection.cleanStart,
                                   setup.split, out.spreads);
    SetupRunRecord record{program, config, *setup.series, setup.selection, setup.dates, stats, setup.plan, search, exits};
    if (settingsFile) {
        writeSetupSettingsFileAs(*settingsFile, record);
        out.settingsFile = *settingsFile;
    } else {
        out.settingsFile = writeSetupSettingsFile(paths.getValDir(), record);
    }
    return out;
}

std::string defaultTickerForFile(const std::string& fileName)
{
    // Same rule as palsetup's UserInterface::extractDefaultTicker.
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
