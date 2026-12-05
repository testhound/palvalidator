#pragma once

// CleanStartSelection.h - the quantization-aware clean start, as palsetup chooses it: the tick
// comes from the configuration or SecurityAttributes (otherwise it is inferred from the data), the
// window is adjusted for intraday bars, and a missing clean start is an error.

#include <optional>

#include "PalSetupTypes.h"
#include "TimeSeries.h"

namespace mkc_palsetup
{

struct CleanStartSelection
{
    CleanStartResult cleanStart;
    CleanStartConfig trimConfig;
    std::optional<double> knownTick;   // from the configuration or SecurityAttributes, if any
};

/// @throws std::runtime_error if no clean start window is found
CleanStartSelection selectCleanStart(const SetupConfiguration& config,
                                     const mkc_timeseries::OHLCTimeSeries<Num>& series);

} // namespace mkc_palsetup
