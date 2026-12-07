// IndexDateTest.cpp - daily and intraday Index Dates.

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>

#include "IndexDate.h"

using namespace mkc_palsearch;
using boost::gregorian::date;
using boost::posix_time::ptime;
using boost::posix_time::time_duration;

TEST_CASE("Daily Index Date", "[IndexDate]")
{
  const auto d = IndexDate::fromDate(date(2017, 2, 15));
  REQUIRE(d.value() == 20170215ULL);
  REQUIRE_FALSE(d.isIntraday());
  REQUIRE(d.toString() == "20170215");
  REQUIRE(d.date() == date(2017, 2, 15));
  REQUIRE(d.timestamp() == ptime(date(2017, 2, 15)));
  REQUIRE(IndexDate::fromValue(20170215ULL) == d);
}

TEST_CASE("Intraday Index Date", "[IndexDate]")
{
  const auto t = IndexDate::fromTimestamp(ptime(date(2017, 2, 15), time_duration(9, 30, 0)));
  REQUIRE(t.value() == 20170215093000ULL);
  REQUIRE(t.isIntraday());
  REQUIRE(t.toString() == "20170215T093000");
  REQUIRE(t.date() == date(2017, 2, 15));
  REQUIRE(t.timestamp() == ptime(date(2017, 2, 15), time_duration(9, 30, 0)));
  REQUIRE(IndexDate::fromValue(20170215093000ULL) == t);

  SECTION("midnight is still intraday and keeps its zeros")
  {
    const auto m = IndexDate::fromTimestamp(ptime(date(2020, 1, 2)));
    REQUIRE(m.value() == 20200102000000ULL);
    REQUIRE(m.isIntraday());
    REQUIRE(m.toString() == "20200102T000000");
  }
}

TEST_CASE("Index Dates order chronologically within a form", "[IndexDate]")
{
  REQUIRE(IndexDate::fromValue(20170214) < IndexDate::fromValue(20170215));
  REQUIRE(IndexDate::fromValue(20170215093000ULL) < IndexDate::fromValue(20170215093100ULL));
}

TEST_CASE("Invalid Index Date values are rejected", "[IndexDate]")
{
  REQUIRE_THROWS_AS(IndexDate::fromValue(0), std::invalid_argument);
  REQUIRE_THROWS_AS(IndexDate::fromValue(2017021), std::invalid_argument);         // 7 digits
  REQUIRE_THROWS_AS(IndexDate::fromValue(20170230), std::invalid_argument);        // 30 February
  REQUIRE_THROWS_AS(IndexDate::fromValue(201702150930ULL), std::invalid_argument); // 12 digits
  REQUIRE_THROWS_AS(IndexDate::fromValue(20170215246000ULL), std::invalid_argument); // hour 24
  REQUIRE_THROWS_AS(IndexDate::fromValue(20170215096000ULL), std::invalid_argument); // minute 60
}
