#pragma once

// CleanStartSelection.h - choosing the clean start for a setup: the tick comes from the
// configuration or SecurityAttributes (otherwise it is inferred from the data), the analysis window
// is adjusted for the timeframe, and a missing clean start is an error.

#include <optional>
#include <string>

#include "PalSetupTypes.h"
#include "TimeSeries.h"

namespace mkc_palsetup
{

/**
 * @brief The clean start chosen for a setup, with the settings that produced it (the settings
 *        file records them).
 */
struct CleanStartSelection
{
    CleanStartResult cleanStart;
    CleanStartConfig trimConfig;
    std::optional<double> knownTick;   // from the configuration or SecurityAttributes, if any
    /// Where the analysis tick came from, as the details and settings files print it:
    ///   "SecurityAttributes" - the symbol's tick (palsetup and palsearch --setup look it up);
    ///   "DefaultEquityTick"  - the symbol is not in SecurityAttributes and the configuration gives
    ///                          the default EquityTick, as both programs do then;
    ///   "Configured"         - another tick the configuration gives;
    ///   "Inferred"           - no tick known, so the analysis inferred one from the data.
    std::string tickSource;
};

/**
 * @brief Finds the clean start of `series` (the whole series as loaded) with QuantizationAnalyzer.
 * @throws std::runtime_error if no clean start window is found
 */
CleanStartSelection selectCleanStart(const SetupConfiguration& config,
                                     const mkc_timeseries::OHLCTimeSeries<Num>& series);

} // namespace mkc_palsetup
