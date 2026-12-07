// IndexDate.cpp

#include "IndexDate.h"

#include <cstdio>
#include <stdexcept>

namespace mkc_palsearch
{
  namespace
  {
    std::uint64_t encodeDate(const boost::gregorian::date& d)
    {
      if (d.is_special())
        throw std::invalid_argument("IndexDate: not a valid date");
      return static_cast<std::uint64_t>(d.year()) * 10000ULL +
             static_cast<std::uint64_t>(d.month()) * 100ULL +
             static_cast<std::uint64_t>(d.day());
    }

    boost::gregorian::date decodeDate(std::uint64_t yyyymmdd)
    {
      const auto year = static_cast<unsigned short>(yyyymmdd / 10000);
      const auto month = static_cast<unsigned short>((yyyymmdd / 100) % 100);
      const auto day = static_cast<unsigned short>(yyyymmdd % 100);
      // Throws std::out_of_range (a std::logic_error) on an invalid date.
      return boost::gregorian::date(year, month, day);
    }
  } // namespace

  IndexDate IndexDate::fromDate(const boost::gregorian::date& date)
  {
    return IndexDate(encodeDate(date));
  }

  IndexDate IndexDate::fromTimestamp(const boost::posix_time::ptime& timestamp)
  {
    if (timestamp.is_special())
      throw std::invalid_argument("IndexDate: not a valid timestamp");
    const auto tod = timestamp.time_of_day();
    return IndexDate(encodeDate(timestamp.date()) * 1000000ULL +
                     static_cast<std::uint64_t>(tod.hours()) * 10000ULL +
                     static_cast<std::uint64_t>(tod.minutes()) * 100ULL +
                     static_cast<std::uint64_t>(tod.seconds()));
  }

  IndexDate IndexDate::fromValue(std::uint64_t value)
  {
    const bool daily = value >= 10000101ULL && value <= 99991231ULL;
    const bool intraday = value >= kIntradayMinimum && value <= 99991231235959ULL;
    if (!daily && !intraday)
      throw std::invalid_argument("IndexDate: " + std::to_string(value) +
                                  " is neither YYYYMMDD nor YYYYMMDDHHMMSS");

    IndexDate result(value);
    try
      {
        result.date();
      }
    catch (const std::exception&)
      {
        throw std::invalid_argument("IndexDate: " + std::to_string(value) + " has an invalid date");
      }
    if (intraday)
      {
        const std::uint64_t hhmmss = value % 1000000ULL;
        if (hhmmss / 10000 > 23 || (hhmmss / 100) % 100 > 59 || hhmmss % 100 > 59)
          throw std::invalid_argument("IndexDate: " + std::to_string(value) + " has an invalid time");
      }
    return result;
  }

  boost::gregorian::date IndexDate::date() const
  {
    return decodeDate(isIntraday() ? mValue / 1000000ULL : mValue);
  }

  boost::posix_time::ptime IndexDate::timestamp() const
  {
    if (!isIntraday())
      return boost::posix_time::ptime(date());
    const std::uint64_t hhmmss = mValue % 1000000ULL;
    return boost::posix_time::ptime(date(),
                                    boost::posix_time::hours(static_cast<long>(hhmmss / 10000)) +
                                    boost::posix_time::minutes(static_cast<long>((hhmmss / 100) % 100)) +
                                    boost::posix_time::seconds(static_cast<long>(hhmmss % 100)));
  }

  std::string IndexDate::toString() const
  {
    if (!isIntraday())
      return std::to_string(mValue);
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%08lluT%06llu",
                  static_cast<unsigned long long>(mValue / 1000000ULL),
                  static_cast<unsigned long long>(mValue % 1000000ULL));
    return buf;
  }
} // namespace mkc_palsearch
