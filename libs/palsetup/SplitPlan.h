#pragma once

// SplitPlan.h - where the in-sample, out-of-sample and reserved periods start and end
// (DESIGN.md 9.1, step 9c). One plan drives the split, the setup summary and the settings file.

#include "PalSetupTypes.h"
#include <stdexcept>
#include <string>
#include <vector>

namespace mkc_palsetup
{

/// A split that cannot be made (date outside the data, start after end, empty period).
class SplitError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/**
 * @brief Where each period of the split starts and ends, as bar indices into the whole series
 *        (each period is [first, end)), with the warnings the split gave. Made by planSplit(); the
 *        split itself, the summary and the settings file all follow this one plan.
 */
struct SplitPlan
{
    std::size_t inSampleFirst = 0;
    std::size_t inSampleEnd = 0;         ///< = out-of-sample first
    std::size_t outOfSampleEnd = 0;      ///< = reserved first
    std::size_t reservedEnd = 0;         ///< = number of bars
    std::vector<std::string> warnings;   ///< periods shorter than the configured minimums

    std::size_t inSampleBars() const { return inSampleEnd - inSampleFirst; }
    std::size_t outOfSampleBars() const { return outOfSampleEnd - inSampleEnd; }
    std::size_t reservedBars() const { return reservedEnd - outOfSampleEnd; }
    /// Bars from the in-sample start to the end (what the percentages are of).
    std::size_t usableBars() const { return reservedEnd - inSampleFirst; }
};

/// Parses YYYYMMDD or YYYYMMDDTHHMMSS. `option` names the option in the error message.
/// @throws std::invalid_argument if malformed
SplitBound parseSplitBound(const std::string& text, const std::string& option);

/**
 * @brief Plans the split of `series` from `cleanStartIndex`, per the configuration's
 *        SplitSpecification (the configuration's own percentages are only what gets printed).
 *
 * Percent split (no in-sample end): of the bars from the in-sample start
 * (the clean start unless --is-start is given): in-sample and reserved sizes are floored, the
 * out-of-sample period gets the rest.
 *
 * Date split: the in-sample period runs from its start to the last bar on or before the in-sample
 * end (a date means that whole day); the out-of-sample period from the next bar to the last bar on
 * or before the out-of-sample end, after which everything is reserved; without an out-of-sample end
 * the reserved percentage of the specification (of the usable bars, floored) is taken from the end.
 *
 * @throws SplitError for a date before the clean start or after the last bar, a date-time on
 *         non-intraday data, a start after its end, or an empty in-sample or out-of-sample period
 *         in a date split
 */
SplitPlan planSplit(const mkc_timeseries::OHLCTimeSeries<Num>& series, std::size_t cleanStartIndex,
                    const SetupConfiguration& config);

/// One line describing the method, for the setup summary: "60% / 40% / 0%" or "by date: ...".
std::string describeSplitMethod(const SetupConfiguration& config);

} // namespace mkc_palsetup
