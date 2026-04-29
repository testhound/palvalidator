// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file MetastrategyComposer.h
 *
 * @brief Composes per-pattern dated return series into a single daily
 *        metastrategy return series, using equal-weight position averaging.
 *
 * On each trading day in the OOS period, the metastrategy return is the
 * arithmetic mean of the in-position patterns' individual daily returns.
 * Days with no patterns in position have a return of zero.
 *
 * Two composers run independently, one per HP. The composer for the
 * baseline-HP run consumes the per-pattern returns from those backtests;
 * the composer for the candidate-HP run consumes the candidate ones.
 * The two resulting daily series are then aligned by date into a paired
 * series (PairedDailyReturn) for the bootstrap.
 *
 * Why per-pattern backtests rather than aggregating into PalMetaStrategy:
 * see the holding period optimization design document, Section 6.2.
 */

#ifndef __METASTRATEGY_COMPOSER_H
#define __METASTRATEGY_COMPOSER_H 1

#include <map>
#include <stdexcept>
#include <utility>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "PairedDailyReturn.h"
#include "number.h"

namespace palholdinganalysis
{
  /**
   * @brief A single pattern's dated return series for the OOS period.
   *
   * The pairs are (bar timestamp, return at that bar). Only in-position
   * bars are present — this matches what BackTester::getAllHighResReturnsWithDates
   * produces. A pattern with no OOS trades has an empty pairs vector.
   *
   * Position membership on a given date is implicit: if (date, return)
   * appears in the vector, the pattern was in position that bar.
   */
  using PatternDatedReturns = std::vector<std::pair<boost::posix_time::ptime, Decimal>>;

  /**
   * @class DailyMetastrategySeries
   * @brief Output of a single composition pass: a date-indexed sequence
   *        of daily metastrategy returns, with the per-day count of
   *        patterns that contributed (for diagnostic purposes).
   *
   * Constructed by MetastrategyComposer; immutable from the public surface.
   */
  class DailyMetastrategySeries
  {
  public:
    /**
     * @class Entry
     * @brief One day's row.
     */
    class Entry
    {
    public:
      Entry(const boost::posix_time::ptime& date,
            const Decimal& metastrategyReturn,
            unsigned long patternsInPosition)
        : mDate(date),
          mMetastrategyReturn(metastrategyReturn),
          mPatternsInPosition(patternsInPosition)
      {}

      const boost::posix_time::ptime& getDate()               const { return mDate; }
      const Decimal&                  getMetastrategyReturn() const { return mMetastrategyReturn; }
      unsigned long                   getPatternsInPosition() const { return mPatternsInPosition; }

    private:
      boost::posix_time::ptime mDate;
      Decimal                  mMetastrategyReturn;
      unsigned long            mPatternsInPosition;
    };

    using EntryVec       = std::vector<Entry>;
    using const_iterator = EntryVec::const_iterator;

    DailyMetastrategySeries() = default;

    DailyMetastrategySeries(const DailyMetastrategySeries&)            = default;
    DailyMetastrategySeries& operator=(const DailyMetastrategySeries&) = default;
    DailyMetastrategySeries(DailyMetastrategySeries&&)                 = default;
    DailyMetastrategySeries& operator=(DailyMetastrategySeries&&)      = default;

    size_t size()  const { return mEntries.size(); }
    bool   empty() const { return mEntries.empty(); }

    const_iterator begin() const { return mEntries.begin(); }
    const_iterator end()   const { return mEntries.end(); }

    const Entry& at(size_t index) const
    {
      if (index >= mEntries.size())
        throw std::out_of_range("DailyMetastrategySeries::at: index out of range");
      return mEntries[index];
    }

    /**
     * Test-only factory. Production code constructs the series via
     * MetastrategyComposer::compose.
     */
    static DailyMetastrategySeries buildForTesting(EntryVec entries)
    {
      DailyMetastrategySeries s;
      s.mEntries = std::move(entries);
      return s;
    }

  private:
    friend class MetastrategyComposer;

    void appendEntry(Entry e)        { mEntries.push_back(std::move(e)); }
    void reserveEntries(size_t n)    { mEntries.reserve(n); }

    EntryVec mEntries;
  };

  /**
   * @class MetastrategyComposer
   * @brief Composes per-pattern dated returns into a single daily
   *        metastrategy series.
   *
   * The composition rule is equal-weight position averaging: on each date
   * where at least one pattern is in position, the metastrategy return is
   * the simple arithmetic mean of those patterns' returns on that date.
   * Days with no patterns in position have a return of zero and are
   * included in the output series with patternsInPosition = 0.
   *
   * The output series is sorted by date ascending. Every date that appears
   * in any pattern's dated returns will appear in the output. Dates with
   * no patterns in position are *not* synthesized — the caller is
   * responsible for aligning the two HP-specific series by date when
   * pairing them, since not every date is present in both.
   */
  class MetastrategyComposer
  {
  public:
    /**
     * @param perPatternReturns  One entry per pattern. Each entry is a
     *                           PatternDatedReturns vector containing
     *                           the (date, return) pairs for that pattern's
     *                           in-position bars over the OOS period.
     */
    explicit MetastrategyComposer(std::vector<PatternDatedReturns> perPatternReturns)
      : mPerPatternReturns(std::move(perPatternReturns))
    {}

    MetastrategyComposer(const MetastrategyComposer&)            = delete;
    MetastrategyComposer& operator=(const MetastrategyComposer&) = delete;

    /**
     * Run the composition and return the resulting daily series.
     */
    DailyMetastrategySeries compose() const;

  private:
    std::vector<PatternDatedReturns> mPerPatternReturns;
  };

  /**
   * @brief Align two daily metastrategy series (baseline and candidate)
   *        into a paired series for the bootstrap.
   *
   * For every date that appears in *either* series, produce one row in
   * the output containing the baseline return, the candidate return, and
   * the differential. A date missing from one side is treated as zero
   * return on that side (no patterns in position that day).
   *
   * The output is sorted by date ascending.
   */
  std::vector<PairedDailyReturn>
  pairSeries(const DailyMetastrategySeries& baseline,
             const DailyMetastrategySeries& candidate);

  /**
   * @brief Write a paired series to CSV with columns:
   *        date, baseline_return, candidate_return, differential
   *
   * @throws std::runtime_error if csvPath cannot be opened for writing.
   */
  void writePairedSeriesCsv(const std::vector<PairedDailyReturn>& paired,
                            const std::string& csvPath);

} // namespace palholdinganalysis

#endif // __METASTRATEGY_COMPOSER_H
