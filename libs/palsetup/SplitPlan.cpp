#include "SplitPlan.h"

#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include <algorithm>
#include <cctype>
#include <sstream>

namespace mkc_palsetup
{

namespace
{
using boost::posix_time::ptime;

bool allDigits(const std::string& s)
{
    return !s.empty() && std::all_of(s.begin(), s.end(), [](unsigned char c) { return std::isdigit(c); });
}

std::string barText(const ptime& t, bool intraday)
{
    return intraday ? boost::posix_time::to_iso_string(t) : boost::gregorian::to_iso_string(t.date());
}

// The bound is later than the bar (a date covers its whole day).
bool after(const SplitBound& b, const ptime& bar)
{
    return b.hasTimeOfDay ? b.time > bar : b.time.date() > bar.date();
}

// The bound is earlier than the bar.
bool before(const SplitBound& b, const ptime& bar)
{
    return b.hasTimeOfDay ? b.time < bar : b.time.date() < bar.date();
}

// Size of a percentage of `total` bars, exactly as TimeSeriesProcessor always computed it.
std::size_t percentOf(std::size_t total, double percentage)
{
    return static_cast<std::size_t>(total * (percentage / 100.0));
}

class Planner
{
public:
    Planner(const mkc_timeseries::OHLCTimeSeries<Num>& series, std::size_t cleanStartIndex, bool intraday)
        : cleanStart_(cleanStartIndex), intraday_(intraday)
    {
        for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
            times_.push_back(it->getDateTime());
        if (cleanStart_ >= times_.size())
            throw SplitError("No bars after the clean start");
    }

    std::size_t size() const { return times_.size(); }

    // First bar on or after the bound (a date: the first bar of that day), never before the clean start.
    std::size_t snapStart(const SplitBound& b, const char* option) const
    {
        checkInside(b, option);
        std::size_t i = cleanStart_;
        while (!onOrAfter(times_[i], b))   // ends: the bound is not after the last bar
            ++i;
        return i;
    }

    // Last bar on or before the bound (a date: the last bar of that day).
    std::size_t snapEnd(const SplitBound& b, const char* option) const
    {
        checkInside(b, option);
        std::size_t i = times_.size() - 1;
        while (!onOrBefore(times_[i], b))  // ends: the bound is not before the clean start
            --i;
        return i;
    }

    std::string bar(std::size_t i) const { return barText(times_[i], intraday_); }

private:
    static bool onOrAfter(const ptime& bar, const SplitBound& b)
    {
        return b.hasTimeOfDay ? bar >= b.time : bar.date() >= b.time.date();
    }

    static bool onOrBefore(const ptime& bar, const SplitBound& b)
    {
        return b.hasTimeOfDay ? bar <= b.time : bar.date() <= b.time.date();
    }

    // A date-time only for intraday; no bound before the clean-start bar or after the last bar.
    void checkInside(const SplitBound& b, const char* option) const
    {
        if (b.hasTimeOfDay && !intraday_)
            throw SplitError(std::string(option) + " " + b.text +
                             ": a date-time is only allowed for intraday data; give YYYYMMDD");
        if (before(b, times_[cleanStart_]))
            throw SplitError(std::string(option) + " " + b.text + " is before the clean start (bar " +
                             std::to_string(cleanStart_) + ", " + bar(cleanStart_) + ")");
        if (after(b, times_.back()))
            throw SplitError(std::string(option) + " " + b.text + " is after the last bar (" +
                             bar(times_.size() - 1) + ")");
    }

    std::vector<ptime> times_;
    std::size_t cleanStart_;
    bool intraday_;
};
} // namespace

SplitBound parseSplitBound(const std::string& text, const std::string& option)
{
    SplitBound bound;
    bound.text = text;
    try {
        if (text.size() == 8 && allDigits(text)) {
            bound.time = ptime(boost::gregorian::from_undelimited_string(text));
        } else if (text.size() == 15 && text[8] == 'T' && allDigits(text.substr(0, 8)) &&
                   allDigits(text.substr(9))) {
            bound.time = boost::posix_time::from_iso_string(text);
            bound.hasTimeOfDay = true;
        } else {
            throw std::invalid_argument("");
        }
        if (bound.time.is_not_a_date_time())
            throw std::invalid_argument("");
    } catch (const std::exception&) {
        throw std::invalid_argument(option + " " + text + ": expected YYYYMMDD or YYYYMMDDTHHMMSS");
    }
    return bound;
}

SplitPlan planSplit(const mkc_timeseries::OHLCTimeSeries<Num>& series, std::size_t cleanStartIndex,
                    const SetupConfiguration& config)
{
    const SplitSpecification& spec = config.getSplitSpecification();
    const bool intraday = config.getTimeFrameStr() == "Intraday";
    const Planner p(series, cleanStartIndex, intraday);

    SplitPlan plan;
    plan.reservedEnd = p.size();
    plan.inSampleFirst = spec.inSampleStart ? p.snapStart(*spec.inSampleStart, "--is-start") : cleanStartIndex;
    const std::size_t usable = plan.reservedEnd - plan.inSampleFirst;

    if (!spec.byDate()) {
        if (spec.outOfSampleEnd)
            throw SplitError("--oos-end needs --is-end (a percentage split sets the out-of-sample size)");
        const std::size_t inSample = percentOf(usable, config.getInsamplePercent());
        const std::size_t reserved = percentOf(usable, config.getReservedPercent());
        const std::size_t outOfSample = usable > inSample + reserved ? usable - inSample - reserved : 0;
        plan.inSampleEnd = plan.inSampleFirst + inSample;
        plan.outOfSampleEnd = plan.inSampleEnd + outOfSample;
    } else {
        const std::size_t isLast = p.snapEnd(*spec.inSampleEnd, "--is-end");
        if (isLast < plan.inSampleFirst)
            throw SplitError("--is-end " + spec.inSampleEnd->text + " (bar " + p.bar(isLast) +
                             ") is before the in-sample start (" + p.bar(plan.inSampleFirst) + ")");
        plan.inSampleEnd = isLast + 1;

        if (spec.outOfSampleEnd) {
            const std::size_t oosLast = p.snapEnd(*spec.outOfSampleEnd, "--oos-end");
            if (oosLast < plan.inSampleEnd)
                throw SplitError("--oos-end " + spec.outOfSampleEnd->text + " is on or before the in-sample end (" +
                                 p.bar(isLast) + "): the out-of-sample period would be empty");
            plan.outOfSampleEnd = oosLast + 1;
        } else {
            const std::size_t reserved = percentOf(usable, spec.reservedPercent);
            plan.outOfSampleEnd = plan.reservedEnd - reserved;
            if (plan.outOfSampleEnd <= plan.inSampleEnd)
                throw SplitError(plan.inSampleEnd == plan.reservedEnd
                    ? "--is-end " + spec.inSampleEnd->text + " leaves no bars for the out-of-sample period"
                    : "The out-of-sample period is empty: the " + std::to_string(reserved) +
                      " reserved bars start at or before the in-sample end (" + p.bar(isLast) + ")");
        }
    }

    auto warnIfShort = [&](const char* period, std::size_t bars, std::size_t minimum, const char* option) {
        if (bars < minimum)
            plan.warnings.push_back(std::string(period) + " period has " + std::to_string(bars) +
                                    " bars, fewer than the minimum " + std::to_string(minimum) +
                                    " (" + option + ")");
    };
    warnIfShort("In-sample", plan.inSampleBars(), spec.minInSampleBars, "--min-is-bars");
    warnIfShort("Out-of-sample", plan.outOfSampleBars(), spec.minOutOfSampleBars, "--min-oos-bars");
    return plan;
}

std::string describeSplitMethod(const SetupConfiguration& config)
{
    const SplitSpecification& spec = config.getSplitSpecification();
    std::ostringstream out;
    if (!spec.byDate()) {
        out << config.getInsamplePercent() << "% / " << config.getOutOfSamplePercent() << "% / "
            << config.getReservedPercent() << "%";
    } else {
        out << "by date: --is-end " << spec.inSampleEnd->text;
        if (spec.outOfSampleEnd)
            out << ", --oos-end " << spec.outOfSampleEnd->text << " (the rest is reserved)";
        else
            out << ", reserve " << spec.reservedPercent << "%";
    }
    if (spec.inSampleStart)
        out << ", --is-start " << spec.inSampleStart->text;
    return out.str();
}

} // namespace mkc_palsetup
