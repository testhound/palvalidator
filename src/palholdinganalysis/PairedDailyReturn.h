// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file PairedDailyReturn.h
 *
 * @brief One day's row in a paired metastrategy daily return series:
 *        the date, the baseline-HP metastrategy return on that date,
 *        the candidate-HP metastrategy return, and the differential
 *        (candidate - baseline).
 *
 * Days where neither metastrategy holds positions are still represented
 * with all-zero returns; the bootstrap will resample paired days, and
 * preserving every OOS trading day in the series is the cleanest way
 * to keep the date alignment unambiguous.
 *
 * The differential is stored explicitly rather than computed on demand
 * because it is the bootstrap statistic's primary input and is referenced
 * throughout the OOS validation. Storing it makes downstream code clearer
 * and avoids re-deriving the same value in multiple places.
 */

#ifndef __PAIRED_DAILY_RETURN_H
#define __PAIRED_DAILY_RETURN_H 1

#include <stdexcept>
#include <boost/date_time/posix_time/posix_time.hpp>

#include "number.h"

namespace palholdinganalysis
{
  using Decimal = num::DefaultNumber;

  /**
   * @class PairedDailyReturn
   * @brief One day's row in a paired metastrategy daily return series.
   *
   * Constructor enforces internal consistency: differential must equal
   * candidateReturn - baselineReturn within a small tolerance. This catches
   * simple arithmetic errors in the producer of the series.
   *
   * A default constructor is provided producing a benign zero-state with
   * not-a-date-time, zero returns, and zero differential. The invariant
   * (differential == candidate - baseline) holds trivially in this state
   * (0 == 0 - 0). The default constructor exists solely to satisfy
   * std::vector<PairedDailyReturn>(n) allocations performed by
   * StationaryBlockResampler, which immediately overwrites each
   * default-constructed element via std::copy_n. External code should
   * always use the validating constructor.
   */
  class PairedDailyReturn
  {
  public:
    /// Default constructor for container allocation. Not for application use.
    PairedDailyReturn()
      : mDate(boost::posix_time::not_a_date_time),
        mBaselineReturn(),
        mCandidateReturn(),
        mDifferential()
    {}

    PairedDailyReturn(const boost::posix_time::ptime& date,
                      const Decimal& baselineReturn,
                      const Decimal& candidateReturn,
                      const Decimal& differential)
      : mDate(date),
        mBaselineReturn(baselineReturn),
        mCandidateReturn(candidateReturn),
        mDifferential(differential)
    {
      // Validate that differential matches candidate - baseline.
      // We use a tight Decimal tolerance because both sides come from
      // arithmetic on the same underlying values.
      const Decimal expected = candidateReturn - baselineReturn;
      const Decimal delta    = (differential > expected) ?
                               (differential - expected) :
                               (expected - differential);
      const Decimal tolerance = num::fromString<Decimal>("0.00000001");
      if (delta > tolerance)
        throw std::invalid_argument(
            "PairedDailyReturn: differential must equal candidate - baseline");
    }

    PairedDailyReturn(const PairedDailyReturn&)            = default;
    PairedDailyReturn& operator=(const PairedDailyReturn&) = default;
    PairedDailyReturn(PairedDailyReturn&&)                 = default;
    PairedDailyReturn& operator=(PairedDailyReturn&&)      = default;

    const boost::posix_time::ptime& getDate()            const { return mDate; }
    const Decimal&                  getBaselineReturn()  const { return mBaselineReturn; }
    const Decimal&                  getCandidateReturn() const { return mCandidateReturn; }
    const Decimal&                  getDifferential()    const { return mDifferential; }

  private:
    boost::posix_time::ptime mDate;
    Decimal                  mBaselineReturn;
    Decimal                  mCandidateReturn;
    Decimal                  mDifferential;
  };

} // namespace palholdinganalysis

#endif // __PAIRED_DAILY_RETURN_H
