#include <cmath>
#include <stdexcept>
#include "PalSetupTypes.h"
#include "TimeFrameUtility.h"
#include <algorithm>

namespace mkc_palsetup
{

void CleanStartConfig::adjustForTimeFrame(mkc_timeseries::TimeFrame::Duration timeFrame, size_t totalBars, int intradayMinutes) {
    switch (timeFrame) {
        case mkc_timeseries::TimeFrame::DAILY:
            windowBars_ = 252;
            stabilityBufferBars_ = 20;
            break;
            
        case mkc_timeseries::TimeFrame::WEEKLY:
            windowBars_ = 260;
            stabilityBufferBars_ = 4;
            break;
            
        case mkc_timeseries::TimeFrame::MONTHLY:
            windowBars_ = 60;
            stabilityBufferBars_ = 3;
            break;
            
        case mkc_timeseries::TimeFrame::INTRADAY:
        default: {
            // Compute bars per day based on intraday minutes
            int barsPerDay = (intradayMinutes > 0) ? 
                std::max(1, static_cast<int>(std::round(390.0 / intradayMinutes))) : 390;
            
            int desiredDays = 20;
            // Gracefully shrink window for shorter intraday series
            while (barsPerDay * desiredDays >= static_cast<int>(totalBars) && desiredDays > 2) {
                desiredDays /= 2;
            }
            
            windowBars_ = std::max(3, barsPerDay * desiredDays);
            stabilityBufferBars_ = std::max(60, barsPerDay * 10);
            intradayMinutesPerBar_ = intradayMinutes;
            break;
        }
    }
}

bool SetupConfiguration::validatePercentages() const {
    double total = insamplePercent_ + outOfSamplePercent_ + reservedPercent_;
    return total <= 100.0 && insamplePercent_ >= 0.0 && outOfSamplePercent_ >= 0.0 && reservedPercent_ >= 0.0;
}

void SplitSpecification::validate() const {
    auto inRange = [](double p) { return p >= 0.0 && p <= 100.0; };
    if (!inRange(reservedPercent))
        throw std::invalid_argument("The reserve must be between 0 and 100 percent");
    if (!byDate()) {
        if (outOfSampleEnd)
            throw std::invalid_argument("--oos-end needs --is-end (a percentage split sets the out-of-sample size)");
        if (!inRange(inSamplePercent) || !inRange(outOfSamplePercent) ||
            std::abs(inSamplePercent + outOfSamplePercent + reservedPercent - 100.0) >= 1e-9)
            throw std::invalid_argument("The in-sample, out-of-sample and reserved percentages must each be "
                                        "between 0 and 100 and add up to 100");
    } else if (outOfSampleEnd && reservedPercent != 0.0) {
        throw std::invalid_argument("--oos-end sets the reserve (everything after it); do not also give a reserve percentage");
    }
}

} // namespace mkc_palsetup
