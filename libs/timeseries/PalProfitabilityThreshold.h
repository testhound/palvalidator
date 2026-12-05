#pragma once

// The minimum win % for a PAL target/stop pair: the one formula shared by setup (palsetup,
// palsearch) and validation (palvalidator, MonteCarloTestPolicy). DESIGN.md 9.1, step 9e.

#include "DecimalConstants.h"

namespace mkc_timeseries
{

/**
 * @brief Win % at which a pattern with this target and stop reaches profit factor `profitFactor`:
 *        100·Pf / (Pf + T/S).
 *
 * Every step is computed in Decimal, in this order: T/S, then 100·Pf, then Pf + T/S, then the
 * quotient. This is the value palsetup has always written as "Long/Short Profitability" in its
 * details file (DIA long 72.04542098). Validation used to compute (Pf/(Pf+T/S))·100, which rounds
 * the quotient before scaling and could differ in the last digits (72.04542100).
 *
 * The caller must ensure stop > 0.
 */
template <class Decimal>
Decimal palProfitabilityThreshold(const Decimal& target, const Decimal& stop,
                                  const Decimal& profitFactor = DecimalConstants<Decimal>::DecimalTwo)
{
    const Decimal ratio = target / stop;
    return DecimalConstants<Decimal>::DecimalOneHundred * profitFactor / (profitFactor + ratio);
}

} // namespace mkc_timeseries
