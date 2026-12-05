// AcceptanceFilter.h
//
// PAL's acceptance filters for one side (DESIGN.md 3.7, 5.5): minimum profitability (win %),
// minimum trades and maximum consecutive losers.

#pragma once

#include <cstdint>

#include "PalTradeSimulator.h"

namespace mkc_palsearch
{
  /**
   * @brief palsetup's minimum profitability for a side, in percent: 100 * Pf / (Pf + T/S).
   *
   * In production the value comes from palsetup; this helper computes it the same way (and the
   * same way as the reference generator, reference/pal_ref.py min_profitability).
   */
  inline double profitabilityThreshold(double targetPct, double stopPct, double profitFactor = 2.0)
  {
    return 100.0 * profitFactor / (profitFactor + targetPct / stopPct);
  }

  struct AcceptanceFilter
  {
    /// Tolerance of the win % comparison with the threshold. It matches the reference generator
    /// (`w >= threshold - 1e-9`) so the two agree exactly at the boundary.
    static constexpr double kTolerance = 1e-9;

    double minWinPercent = 0.0;
    std::uint32_t minTrades = 9;
    std::uint32_t maxConsecutiveLosses = 4;

    bool passes(const TradeStatistics& s) const
    {
      return s.trades >= minTrades &&
             s.maxConsecutiveLosses <= maxConsecutiveLosses &&
             s.winPercent() >= minWinPercent - kTolerance;
    }
  };
} // namespace mkc_palsearch
