// PriceMatrix.cpp

#include "PriceMatrix.h"

#include <algorithm>

namespace mkc_palsearch
{
  PriceMatrix::PriceMatrix(std::vector<boost::posix_time::ptime> timestamps,
                           std::vector<double> open,
                           std::vector<double> high,
                           std::vector<double> low,
                           std::vector<double> close,
                           bool intraday)
    : mTimestamps(std::move(timestamps)),
      mFields{std::move(open), std::move(high), std::move(low), std::move(close)},
      mIntraday(intraday)
  {
    const std::size_t n = mTimestamps.size();
    for (const auto& field : mFields)
      {
        if (field.size() != n)
          throw std::invalid_argument("PriceMatrix: price arrays and timestamps differ in length");
      }

    for (std::size_t i = 1; i < n; ++i)
      {
        if (!(mTimestamps[i - 1] < mTimestamps[i]))
          throw std::invalid_argument("PriceMatrix: timestamps must be strictly increasing");
      }
  }

  std::optional<std::size_t>
  PriceMatrix::findFirstBarOnDate(const boost::gregorian::date& date) const
  {
    const boost::posix_time::ptime startOfDay(date);
    auto it = std::lower_bound(mTimestamps.begin(), mTimestamps.end(), startOfDay);
    if (it == mTimestamps.end() || it->date() != date)
      return std::nullopt;
    return static_cast<std::size_t>(it - mTimestamps.begin());
  }

  std::optional<std::size_t>
  PriceMatrix::findBar(const boost::posix_time::ptime& timestamp) const
  {
    auto it = std::lower_bound(mTimestamps.begin(), mTimestamps.end(), timestamp);
    if (it == mTimestamps.end() || *it != timestamp)
      return std::nullopt;
    return static_cast<std::size_t>(it - mTimestamps.begin());
  }
} // namespace mkc_palsearch
