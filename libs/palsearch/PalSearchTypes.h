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

  /// A price point: one field of the bar `offset` bars before the evaluation bar (0 = that bar).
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

  /// The condition `lhs > rhs` (strict), as used in PAL patterns.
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
