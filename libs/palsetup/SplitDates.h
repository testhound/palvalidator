#pragma once

// The actual periods of a split (DESIGN.md 9.1): first and last bar and bar count of each period.
// The settings file and palvalidator's config CSV are both written from this one record, so the
// dates are never typed by hand.

#include "PalSetupTypes.h"
#include <boost/date_time/posix_time/posix_time.hpp>
#include <string>

namespace mkc_palsetup
{

struct PeriodRange {
    std::size_t bars = 0;                    ///< 0 = empty period (first/last unset)
    boost::posix_time::ptime first, last;    ///< date-times of the first and last bar

    bool empty() const { return bars == 0; }
};

struct SplitDates {
    PeriodRange inSample;
    PeriodRange outOfSample;
    PeriodRange reserved;
    bool intraday = false;                   ///< dates are printed with their time of day
};

PeriodRange describePeriod(const mkc_timeseries::OHLCTimeSeries<Num>& series);

SplitDates describeSplit(const SplitTimeSeriesData& split, bool intraday);

/// A bar's date as palvalidator's config CSV holds it: YYYYMMDD, or YYYYMMDDTHHMMSS for intraday.
std::string formatSplitDate(const boost::posix_time::ptime& dateTime, bool intraday);

} // namespace mkc_palsetup
