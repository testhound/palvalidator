#pragma once

// The minimum win % for a target/stop pair (DESIGN.md 9.1): palsetup's formula, in decimal<8>.

#include "PalSetupTypes.h"

namespace mkc_palsetup
{

/// The profit factor the threshold is computed for (PAL's default).
Num defaultThresholdProfitFactor();

/**
 * @brief Win % at which a pattern with this target and stop reaches profit factor `profitFactor`:
 *        100·Pf / (Pf + T/S), every step in decimal<8> (T/S and each step rounded to 8 decimals).
 *
 * This is exactly the value palsetup has always printed as "Long/Short Profitability" in its
 * details file (DIA long 72.04542098). Since step 9e validation uses the same function
 * (mkc_timeseries::palProfitabilityThreshold).
 */
Num profitabilityThreshold(const Num& target, const Num& stop,
                           const Num& profitFactor = defaultThresholdProfitFactor());

} // namespace mkc_palsetup
