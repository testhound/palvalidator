// AcceptanceFilter.h
//
// PAL's acceptance filters for one side (DESIGN.md 3.7, 5.5): minimum profitability (win %),
// minimum trades, maximum consecutive losers and (optionally) minimum profit factor.
//
// With a maximum holding period some trades end at neither the target nor the stop. The
// profitability test then uses the nominal win % (TradeStatistics::nominalWinPercent): each time
// exit counts what it returned, in units of T or S, so passing still means a profit factor of at
// least Pf (owner decision, option C nominal, DESIGN.md 8.6). Without time exits it is exactly
// PAL's win % test.

#pragma once

#include <cstdint>
#include <limits>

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

  /**
   * @brief The test a pattern must pass to be reported, for one side: PAL's filters.
   *
   * - minWinPercent, the *profitability threshold*: palsetup's 100 * Pf / (Pf + T/S) with Pf = 2.
   *   When wins pay T and losses cost S, the profit factor reaches Pf exactly at this win %;
   *   with T = S it is 66.67%.
   * - minTrades (default 9): enough trades for the statistics to mean something.
   * - maxConsecutiveLosses (default 4): PAL's limit on CL.
   * - minProfitFactor: optional, off by default.
   *
   * PatternSearchEngine builds one per side from the SearchConfiguration; the DelayPolicy applies
   * it to each delay's TradeStatistics.
   */
  struct AcceptanceFilter
  {
    /// Tolerance of the win % comparison with the threshold. It matches the reference generator
    /// (`w >= threshold - 1e-9`) so the two agree exactly at the boundary.
    static constexpr double kTolerance = 1e-9;

    double minWinPercent = 0.0;
    std::uint32_t minTrades = 9;
    std::uint32_t maxConsecutiveLosses = 4;

    /// Minimum profit factor; 0 = off (DESIGN.md 5.7). The profit factor is nominal
    /// (TradeStatistics::profitFactor: wins * T / (losses * S) without time exits), so the
    /// profitability threshold already implies PF >= Pf (2): a setting at or below 2 does not bind.
    double minProfitFactor = 0.0;

    /// T / S of the side, for the profit factor.
    double payoffRatio = 1.0;

    /// The nominal profit factor; infinite with no losses.
    double profitFactor(const TradeStatistics& s) const { return s.profitFactor(payoffRatio); }

    bool passes(const TradeStatistics& s) const
    {
      return s.trades >= minTrades &&
             s.maxConsecutiveLosses <= maxConsecutiveLosses &&
             s.nominalWinPercent() >= minWinPercent - kTolerance &&
             (minProfitFactor <= 0.0 || profitFactor(s) >= minProfitFactor - kTolerance);
    }
  };
} // namespace mkc_palsearch
