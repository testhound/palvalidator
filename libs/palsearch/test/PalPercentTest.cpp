// PalPercentTest.cpp - PAL's half-up rounding of win percentages.

#include <catch2/catch_test_macros.hpp>

#include "PalPercent.h"

using namespace mkc_palsearch;

TEST_CASE("palWinPercentHundredths rounds exact halves up", "[PalPercent]")
{
  REQUIRE(palWinPercentHundredths(25, 32) == 7813);   // 78.125 -> 78.13 (printf would give 78.12)
  REQUIRE(palWinPercentHundredths(7, 32) == 2188);    // 21.875 -> 21.88
  REQUIRE(palWinPercentHundredths(32, 42) == 7619);   // 76.190476...
  REQUIRE(palWinPercentHundredths(1, 3) == 3333);
  REQUIRE(palWinPercentHundredths(2, 3) == 6667);
  REQUIRE(palWinPercentHundredths(5, 5) == 10000);
  REQUIRE(palWinPercentHundredths(0, 5) == 0);
  REQUIRE(palWinPercentHundredths(0, 0) == 0);
  REQUIRE_THROWS_AS(palWinPercentHundredths(6, 5), std::invalid_argument);
}

TEST_CASE("formatPalPercent", "[PalPercent]")
{
  REQUIRE(formatPalPercent(7813, false) == "78.13");
  REQUIRE(formatPalPercent(2187, false) == "21.87");
  REQUIRE(formatPalPercent(7600, false) == "76.00");
  REQUIRE(formatPalPercent(7600, true) == "76");
  REQUIRE(formatPalPercent(2380, true) == "23.8");
  REQUIRE(formatPalPercent(5, false) == "0.05");
  REQUIRE(formatPalPercent(10000, true) == "100");
}
