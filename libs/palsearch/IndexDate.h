// IndexDate.h
//
// A pattern's Index Date: the latest bar in the candidate window on which its ranking formed
// (DESIGN.md 3.5). It is stored as one 64-bit integer, which is what the priceactionlab AST holds
// (PatternDescription::getIndexDate()):
//
//   daily data     YYYYMMDD         written in a PAL export as  20170215
//   intraday data  YYYYMMDDHHMMSS   written in a PAL export as  20170215T093000
//
// The two forms cannot be confused: a daily value is below 10^8 and an intraday value is at
// least 10^13.

#pragma once

#include <cstdint>
#include <string>

#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>

namespace mkc_palsearch
{
  /**
   * @brief A pattern's Index Date: the date (and time, for intraday data) of the last bar on which
   *        the pattern formed.
   *
   * PAL shows it so the user can see that a pattern is recent; the candidate window makes sure it
   * is. Create one with fromDate() or fromTimestamp() from a bar, or fromValue() from the integer
   * the AST stores; toString() gives the export's text.
   */
  class IndexDate
  {
  public:
    /// Index Date of a daily bar.
    static IndexDate fromDate(const boost::gregorian::date& date);

    /// Index Date of an intraday bar (to the second).
    static IndexDate fromTimestamp(const boost::posix_time::ptime& timestamp);

    /**
     * @brief Index Date from its integer form, as stored in the AST.
     * @throws std::invalid_argument if the value is not a valid YYYYMMDD or YYYYMMDDHHMMSS.
     */
    static IndexDate fromValue(std::uint64_t value);

    /// The integer form: YYYYMMDD or YYYYMMDDHHMMSS.
    std::uint64_t value() const { return mValue; }

    bool isIntraday() const { return mValue >= kIntradayMinimum; }

    boost::gregorian::date date() const;

    /// The bar's timestamp. For a daily Index Date this is midnight of its date.
    boost::posix_time::ptime timestamp() const;

    /// As written in a PAL export: "20170215" or "20170215T093000".
    std::string toString() const;

    friend bool operator==(const IndexDate& a, const IndexDate& b) { return a.mValue == b.mValue; }
    friend bool operator!=(const IndexDate& a, const IndexDate& b) { return a.mValue != b.mValue; }
    friend bool operator<(const IndexDate& a, const IndexDate& b) { return a.mValue < b.mValue; }

  private:
    explicit IndexDate(std::uint64_t value) : mValue(value) {}

    static constexpr std::uint64_t kIntradayMinimum = 10000000000000ULL;   // 10^13

    std::uint64_t mValue;
  };
} // namespace mkc_palsearch
