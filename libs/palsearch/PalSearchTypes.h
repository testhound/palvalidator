// PalSearchTypes.h
//
// Basic value types shared by the PAL replacement search engine
// (docs/pal-replacement/DESIGN.md).

#pragma once

#include <cstddef>
#include <cstdint>

namespace mkc_palsearch
{
  /// Trade direction of a pattern.
  enum class Side : std::uint8_t
  {
    Long,
    Short
  };

  /// Price field of a bar. The numeric values index PriceMatrix's field arrays.
  enum class PriceField : std::uint8_t
  {
    Open = 0,
    High = 1,
    Low = 2,
    Close = 3
  };

  /// Number of PriceField values.
  constexpr std::size_t kNumPriceFields = 4;

  /**
   * @brief One price in a pattern: a field of a bar, counted back from the bar being evaluated.
   *
   * PAL patterns compare the prices of recent bars, written like "CLOSE OF 3 BARS AGO". That price
   * is PricePoint{PriceField::Close, 3}. Offset 0 is the bar the pattern is evaluated on, the
   * signal bar: its close is the last price known before the trade enters at the next bar's open.
   * On bar t the point's price is `PriceMatrix::value(field, t - offset)`.
   */
  struct PricePoint
  {
    PriceField field;
    std::uint32_t offset;

    friend bool operator==(const PricePoint& a, const PricePoint& b)
    {
      return a.field == b.field && a.offset == b.offset;
    }

    friend bool operator!=(const PricePoint& a, const PricePoint& b)
    {
      return !(a == b);
    }
  };

  /**
   * @brief One condition of a pattern: `lhs > rhs`, strictly.
   *
   * "CLOSE OF 3 BARS AGO > CLOSE OF 4 BARS AGO" is {{Close, 3}, {Close, 4}}. A PAL pattern is the
   * AND of its conditions. The patterns this search produces are always *chains*, in which each
   * condition's rhs is the next condition's lhs (P1 > P2, P2 > P3, ...), so a pattern is a strict
   * ordering of its price points. Equal prices never satisfy a condition.
   */
  struct GreaterThanCondition
  {
    PricePoint lhs;
    PricePoint rhs;

    friend bool operator==(const GreaterThanCondition& a, const GreaterThanCondition& b)
    {
      return a.lhs == b.lhs && a.rhs == b.rhs;
    }
  };
} // namespace mkc_palsearch
