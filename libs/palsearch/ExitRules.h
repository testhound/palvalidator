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
// The palsearch command searches with PAL's rules by default (owner decision, DESIGN.md 8.6):
// same-day exits and no holding period. The validation exit rules are chosen when palvalidator
// runs; its default (no same-day exits, 8 bars on each side) is how the generated WealthLab 8 code
// trades. ExitRules' own defaults below are that validation default (the library default; test 10
// gives its exit rules explicitly).

#pragma once

#include <cstdint>

namespace mkc_palsearch
{
  /// palvalidator's default maximum holding period, in bars, for each side (the library default; the
  /// palsearch command defaults to 0, as PAL).
  constexpr std::uint32_t kDefaultMaxHoldingPeriod = 8;

  /**
   * @brief The two exit settings besides the target and stop.
   *
   * - sameDayExits: may the stop or target fill on the entry bar itself? PAL: yes.
   *   palvalidator's default and the generated WealthLab code: no.
   * - maxHoldingPeriod: a trade still open after N bars exits at the next open; 0 = never.
   *   PAL: 0. palvalidator's default: 8.
   *
   * A pattern's statistics depend on these, so the search and the backtest that validates its
   * patterns agree only if they use the same rules (acceptance test 10). The defaults here are
   * palvalidator's; pal() gives PAL's, which is also the palsearch command's default.
   */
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
