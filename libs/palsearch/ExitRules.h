// ExitRules.h
//
// How a trade's exits are managed, beyond its target and stop (DESIGN.md 3.6, 8.6): whether the stop
// and target are active on the entry bar, and an optional maximum holding period. The backtester
// (libs/backtesting, PalStrategy) takes the same two settings (palvalidator's "same day exits" and
// "max holding period" answers; StrategyOptions), and the search applies them exactly as it does:
//
//   For a signal on bar t (entry at Open[t+1]) and a maximum holding period of N bars (N > 0):
//   - the stop and target are active on bars t+2 .. t+1+N, and also on the entry bar t+1 with
//     same-day exits;
//   - a trade still open after bar t+1+N exits at the open of bar t+2+N (the backtester places a
//     market-on-open exit instead of the stop and target while processing bar t+1+N). It wins if
//     that open is beyond the entry price in the trade's direction (return > 0); an exit at exactly
//     the entry price is a loss, as in the backtester;
//   - if bar t+2+N is past the end of the data, the trade is unresolved.
//   N = 0: no holding period; the trade runs until the stop or target is hit.
//
// Production (owner decision, DESIGN.md 8.6): no same-day exits, 8 bars on each side, which is
// palvalidator's default and how the generated WealthLab 8 code trades. PAL (--pal-compatible):
// same-day exits and no holding period.

#pragma once

#include <cstdint>

namespace mkc_palsearch
{
  /// The production default maximum holding period, in bars, for each side.
  constexpr std::uint32_t kDefaultMaxHoldingPeriod = 8;

  struct ExitRules
  {
    /// Stop and target active on the entry bar.
    bool sameDayExits = false;

    /// Maximum holding period in bars; 0 = none.
    std::uint32_t maxHoldingPeriod = kDefaultMaxHoldingPeriod;

    /// PAL's rules: exits checked from the entry bar, no time limit (DESIGN.md 3.6).
    static constexpr ExitRules pal() { return ExitRules{true, 0}; }

    friend bool operator==(const ExitRules& a, const ExitRules& b)
    {
      return a.sameDayExits == b.sameDayExits && a.maxHoldingPeriod == b.maxHoldingPeriod;
    }
  };
} // namespace mkc_palsearch
