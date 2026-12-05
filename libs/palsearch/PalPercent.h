// PalPercent.h
//
// PAL's rounding of win percentages (DESIGN.md 3.6 rule 7, 3.9).
//
// PAL prints the traded side's win percentage with two decimals, rounding an exact half UP
// (25 wins of 32 trades = 78.125% is printed 78.13), and prints the other side as 100 minus the
// ROUNDED value (21.87). C's "%.2f" and Python's format() round such ties to even (78.12), so
// they must not be used. The computation here is exact integer arithmetic on wins and trades.
// Verified on the DIA and UNG fixtures (13 patterns with 25/32 wins).

#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>

namespace mkc_palsearch
{
  /// Win percentage in hundredths of a percent, rounded half up: 25/32 -> 7813.
  inline std::uint32_t palWinPercentHundredths(std::uint32_t wins, std::uint32_t trades)
  {
    if (trades == 0)
      return 0;
    if (wins > trades)
      throw std::invalid_argument("palWinPercentHundredths: wins exceed trades");
    // round(10000 * wins / trades) with ties up == floor((20000 * wins + trades) / (2 * trades))
    const std::uint64_t num = 20000ULL * wins + trades;
    const std::uint64_t den = 2ULL * trades;
    return static_cast<std::uint32_t>(num / den);
  }

  /**
   * @brief Formats hundredths of a percent as PAL does.
   * @param hundredths      e.g. 7813
   * @param trimZeros       false: always two decimals ("78.13", "76.00");
   *                        true:  trailing zeros and a bare point removed ("24", "21.87", "23.8")
   */
  inline std::string formatPalPercent(std::uint32_t hundredths, bool trimZeros)
  {
    std::string s = std::to_string(hundredths / 100) + ".";
    const std::uint32_t frac = hundredths % 100;
    s += static_cast<char>('0' + frac / 10);
    s += static_cast<char>('0' + frac % 10);
    if (trimZeros)
      {
        while (s.back() == '0')
          s.pop_back();
        if (s.back() == '.')
          s.pop_back();
      }
    return s;
  }
} // namespace mkc_palsearch
