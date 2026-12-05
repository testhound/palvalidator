#include "ProfitabilityThreshold.h"
#include "DecimalConstants.h"

namespace mkc_palsetup
{

Num defaultThresholdProfitFactor()
{
    return mkc_timeseries::DecimalConstants<Num>::DecimalTwo;
}

Num profitabilityThreshold(const Num& target, const Num& stop, const Num& profitFactor)
{
    // Same expression, same evaluation order, as palsetup's details file before step 9b.
    const Num ratio = target / stop;
    return mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred * profitFactor / (profitFactor + ratio);
}

} // namespace mkc_palsetup
