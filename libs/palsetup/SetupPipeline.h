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
#include <memory>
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

/// palsetup's default ticker for a data file: the leading letters of its name (QQQ_daily.txt -> QQQ).
std::string defaultTickerForFile(const std::string& fileName);

/// The tick SecurityAttributes gives the symbol, if it knows it.
std::optional<Num> securityTickFor(const std::string& symbol);

} // namespace mkc_palsetup
