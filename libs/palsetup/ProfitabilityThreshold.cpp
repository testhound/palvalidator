#include "ProfitabilityThreshold.h"
#include "DecimalConstants.h"
#include "PalProfitabilityThreshold.h"

namespace mkc_palsetup
{

Num defaultThresholdProfitFactor()
{
    return mkc_timeseries::DecimalConstants<Num>::DecimalTwo;
}

Num profitabilityThreshold(const Num& target, const Num& stop, const Num& profitFactor)
{
    // The formula validation uses too (libs/timeseries/PalProfitabilityThreshold.h).
    return mkc_timeseries::palProfitabilityThreshold(target, stop, profitFactor);
}

} // namespace mkc_palsetup
