#pragma once

// The minimum win % for a target/stop pair (DESIGN.md 9.1), in decimal<8>: the profitability
// threshold a pattern must reach in the search and in validation.

#include "PalSetupTypes.h"

namespace mkc_palsetup
{

/// The profit factor the threshold is computed for (PAL's default).
Num defaultThresholdProfitFactor();

/**
 * @brief Win % at which a pattern with this target and stop reaches profit factor `profitFactor`:
 *        100·Pf / (Pf + T/S), every step in decimal<8> (T/S and each step rounded to 8 decimals).
 *
 * Why: a pattern whose wins pay T and whose losses cost S has profit factor
 * (win% * T) / ((100 - win%) * S); this is the win % at which that equals Pf. With Pf = 2 and
 * T = S it is 66.67%.
 *
 * It is the value the details file prints as "Long/Short Profitability" (DIA long 72.04542098)
 * and the settings file records; validation computes it with the same arithmetic
 * (mkc_timeseries::palProfitabilityThreshold, step 9e).
 */
Num profitabilityThreshold(const Num& target, const Num& stop,
                           const Num& profitFactor = defaultThresholdProfitFactor());

} // namespace mkc_palsetup
