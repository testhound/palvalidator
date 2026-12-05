#include <iostream>
#include <stdexcept>
#include <optional>
#include <sstream>
#include <boost/date_time/gregorian/gregorian.hpp>

// Project includes
#include "PalSetupTypes.h"
#include "UserInterface.h"
#include "DirectoryManager.h"
#include "TimeSeriesProcessor.h"
#include "CleanStartSelection.h"
#include "StatisticsCalculator.h"
#include "FileOperations.h"
#include "BidAskAnalyzer.h"
#include "SplitDates.h"
#include "SettingsFile.h"
#include "SplitPlan.h"

// Library includes
#include "SecurityAttributesFactory.h"
#include "DecimalConstants.h"
#include "TimeSeriesCsvWriter.h"

using namespace mkc_timeseries;
using namespace mkc_palsetup;

int main(int argc, char** argv)
{
  try {
    // 1. Initialize components
    UserInterface ui;
    DirectoryManager dirManager;
    TimeSeriesProcessor tsProcessor;
    StatisticsCalculator statsCalculator;
    FileOperations fileOps;
        
    // 2. Parse command line and collect user input to build configuration
    auto config = ui.parseCommandLineArgs(argc, argv);
        
    auto timeSeries = tsProcessor.loadTimeSeries(config.getFileType(),
    config.getHistoricDataFileName(),
    config.getSecurityTick(),
    config.getTimeFrame(),
    config.getTickerSymbol());
        
    // Note: setup summary will be displayed after quantization-aware trim
    // so that split date ranges reflect the cleanStart index.
        
    // 5-6. Determine the known tick and find the clean start index (quantization analysis)
    const CleanStartSelection selection = selectCleanStart(config, *timeSeries);
    const CleanStartResult& cleanStart = selection.cleanStart;
    const std::optional<double>& knownTick = selection.knownTick;
        
    // Display clean start information
    if (cleanStart.isFound() && cleanStart.getStartIndex() > 0)
      {
	auto chosenDate = timeSeries->getEntriesCopy()[cleanStart.getStartIndex()].getDateTime().date();
	std::cout << "[Quantization-aware trim] Start index " << cleanStart.getStartIndex()
              << " (" << boost::gregorian::to_iso_extended_string(chosenDate) << ")"
              << "  tick≈" << cleanStart.getTick()
              << "  relTick≈" << cleanStart.getRelTick()
              << "  zeroFrac≈" << cleanStart.getZeroFrac()
              << "  degenFrac≈" << cleanStart.getDegenerateBarFrac() << std::endl;

	if (knownTick)
	  std::cout << "[Tick] from SecurityAttributes/CLI: " << *knownTick << std::endl;
	else
	  std::cout << "[Tick] inferred from data: " << cleanStart.getTick() << std::endl;
      }
        
    // 7. Plan the split (percentages or dates; errors stop here, before any directory is made),
    // show it, and split. The summary, the split and the settings file all use this plan.
    const SplitPlan plan = planSplit(*timeSeries, cleanStart.getStartIndex(), config);
    if (config.getSplitSpecification().byDate()) {
      const double usable = static_cast<double>(plan.usableBars());
      config.setSplitPercents(100.0 * plan.inSampleBars() / usable,
                              100.0 * plan.outOfSampleBars() / usable,
                              100.0 * plan.reservedBars() / usable);
    }
    ui.displaySetupSummary(config, *timeSeries, plan);
    for (const auto& warning : plan.warnings)
      std::cout << "[Warning] " << warning << std::endl;

    auto splitData = tsProcessor.splitTimeSeries(*timeSeries, plan, config);

    // Create directory structure (only if not in stats-only mode)
    DirectoryPaths paths(fs::path(), fs::path(), fs::path(), fs::path(), fs::path(), {}, {});
    if (!config.isStatsOnlyMode()) {
      paths = dirManager.createDirectoryStructure(config);
    }
        
    // Branch based on mode
    if (config.isStatsOnlyMode())
      {
	// Statistics-only mode: display stats and exit
	ui.displayStatisticsOnly(splitData.getInSample(),
				 splitData.getOutOfSample(),
				 config);
	std::cout << "\nStatistics analysis complete." << std::endl;
      }
    else
      {
	// Existing file-writing mode
	// 8. Calculate separate long and short stop and target statistics
	auto combinedStats = statsCalculator.calculateSeparateStopAndTarget(
									    splitData.getInSample(), config.getHoldingPeriod());
            
	// 9. Analyze bid/ask spreads on out-of-sample data
	BidAskAnalyzer bidAskAnalyzer;
	auto spreadAnalysis = bidAskAnalyzer.analyzeSpreads(
							    splitData.getOutOfSample(),
							    config.getSecurityTick());
            
	// 10. Write all output files. The config CSVs and the settings file take their dates from
	// the same record.
	const SplitDates splitDates = describeSplit(splitData, config.getTimeFrameStr() == "Intraday");
	fileOps.writeSeparateTargetStopFiles(paths.getPalSubDirs(), config.getTickerSymbol(), combinedStats);
	fileOps.writeDataFiles(paths.getPalSubDirs(), splitData, config);
	fileOps.writeValidationFiles(paths, splitData, config, *timeSeries, splitDates);
	fileOps.writeSeparateDetailsFile(paths.getValDir(), config, combinedStats, cleanStart, splitData, spreadAnalysis);
	writeSetupSettingsFile(paths.getValDir(),
			       SetupRunRecord{"palsetup", config, *timeSeries, selection, splitDates, combinedStats, plan});
            
	// 11. Display final results
	std::cout << "In-sample% = " << config.getInsamplePercent() << "%\n";
	std::cout << "Out-of-sample% = " << config.getOutOfSamplePercent() << "%\n";
	std::cout << "Reserved% = " << config.getReservedPercent() << "%\n";
	ui.displaySeparateResults(combinedStats, cleanStart, spreadAnalysis);
      }
        
  }
  catch (const std::exception& e)
    {
      std::cerr << "Error: " << e.what() << std::endl;
      return 1;
    }
    
  return 0;
}
