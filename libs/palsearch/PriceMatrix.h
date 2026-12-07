// PriceMatrix.h
//
// Contiguous, read-only OHLC price arrays for the search engine.
//
// Prices are stored as double. The conversion from the project's decimal type is exact in the
// sense that matters for PAL (DESIGN.md N3): dec::decimal<8>::getAsDouble() divides the scaled
// integer by 1e8, which yields the double nearest to the decimal value -- the same value Python's
// float() produces for the same text, so comparisons match the reference implementation.

#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <vector>

#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>

#include "PalSearchTypes.h"
#include "TimeSeries.h"
#include "number.h"

namespace mkc_palsearch
{
  /**
   * @brief The price data a search runs on: one market's bars as four contiguous arrays of
   *        doubles (Open, High, Low, Close) plus their timestamps.
   *
   * Bars are numbered 0 .. size()-1 in time order, and every other class of the search refers to a
   * bar by that number ("bar t"). The search reads prices millions of times, so they are kept as
   * plain arrays rather than the project's time-series objects.
   *
   * In a search it holds the in-sample period only: the patterns are found on it, and the
   * out-of-sample period is left for validation. Build it with fromTimeSeries() (or take a period
   * of a larger matrix with between()).
   *
   * Immutable; it can be shared between threads. PatternSearchEngine keeps a reference to it, so it
   * must outlive the engine.
   */
  class PriceMatrix
  {
  public:
    /**
     * @brief Builds a matrix from parallel arrays.
     * @param intraday  true for intraday bars: Index Dates then carry the time of day.
     * @throws std::invalid_argument if the arrays differ in length or the timestamps are not
     *         strictly increasing.
     */
    PriceMatrix(std::vector<boost::posix_time::ptime> timestamps,
                std::vector<double> open,
                std::vector<double> high,
                std::vector<double> low,
                std::vector<double> close,
                bool intraday = false);

    /// Builds a matrix from a time series (bars in time order).
    template <class Decimal>
    static PriceMatrix fromTimeSeries(const mkc_timeseries::OHLCTimeSeries<Decimal>& series)
    {
      const std::size_t n = series.getNumEntries();
      std::vector<boost::posix_time::ptime> timestamps;
      std::vector<double> open, high, low, close;
      timestamps.reserve(n);
      open.reserve(n);
      high.reserve(n);
      low.reserve(n);
      close.reserve(n);

      for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
        {
          timestamps.push_back(it->getDateTime());
          open.push_back(num::to_double(it->getOpenValue()));
          high.push_back(num::to_double(it->getHighValue()));
          low.push_back(num::to_double(it->getLowValue()));
          close.push_back(num::to_double(it->getCloseValue()));
        }

      return PriceMatrix(std::move(timestamps), std::move(open), std::move(high),
                         std::move(low), std::move(close),
                         series.getTimeFrame() == mkc_timeseries::TimeFrame::INTRADAY);
    }

    std::size_t size() const { return mTimestamps.size(); }

    double value(PriceField field, std::size_t bar) const
    {
      return mFields[static_cast<std::size_t>(field)][bar];
    }

    /// Pointer to the contiguous array of one field (size() elements).
    const double* fieldData(PriceField field) const
    {
      return mFields[static_cast<std::size_t>(field)].data();
    }

    double open(std::size_t bar) const { return value(PriceField::Open, bar); }
    double high(std::size_t bar) const { return value(PriceField::High, bar); }
    double low(std::size_t bar) const { return value(PriceField::Low, bar); }
    double close(std::size_t bar) const { return value(PriceField::Close, bar); }

    const boost::posix_time::ptime& timestamp(std::size_t bar) const { return mTimestamps[bar]; }

    /// True for intraday bars.
    bool isIntraday() const { return mIntraday; }

    /// Index of the first bar whose timestamp falls on `date`, if any.
    std::optional<std::size_t> findFirstBarOnDate(const boost::gregorian::date& date) const;

    /// Index of the bar with exactly this timestamp, if any.
    std::optional<std::size_t> findBar(const boost::posix_time::ptime& timestamp) const;

    /// The bars with first <= timestamp <= last (e.g. the in-sample period of a full data file).
    PriceMatrix between(const boost::posix_time::ptime& first, const boost::posix_time::ptime& last) const;

  private:
    std::vector<boost::posix_time::ptime> mTimestamps;
    std::array<std::vector<double>, kNumPriceFields> mFields;
    bool mIntraday;
  };
} // namespace mkc_palsearch
