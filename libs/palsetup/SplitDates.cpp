#include "SplitDates.h"
#include <boost/date_time/gregorian/gregorian.hpp>

namespace mkc_palsetup
{

PeriodRange describePeriod(const mkc_timeseries::OHLCTimeSeries<Num>& series)
{
    PeriodRange range;
    range.bars = series.getNumEntries();
    if (range.bars > 0) {
        range.first = series.getFirstDateTime();
        range.last = series.getLastDateTime();
    }
    return range;
}

SplitDates describeSplit(const SplitTimeSeriesData& split, bool intraday)
{
    SplitDates dates;
    dates.inSample = describePeriod(split.getInSample());
    dates.outOfSample = describePeriod(split.getOutOfSample());
    dates.reserved = describePeriod(split.getReserved());
    dates.intraday = intraday;
    return dates;
}

std::string formatSplitDate(const boost::posix_time::ptime& dateTime, bool intraday)
{
    if (intraday)
        return boost::posix_time::to_iso_string(dateTime);   // full date-time: periods cannot overlap
    return boost::gregorian::to_iso_string(dateTime.date());
}

} // namespace mkc_palsetup
