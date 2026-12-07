// DelayBlockingRule.h
//
// When the search takes a delayed signal after the previous trade exits (DESIGN.md 8.6).
//
// A pattern with delay d (its smallest bar offset) fires on signal bar t; its undelayed ranking
// holds on the formation bar t - d. The previous trade exited on bar e. With one position at a time:
//
//   SignalBar        the signal is taken if t >= e: flat on the signal bar. This is how the
//                    backtester (libs/backtesting, PalStrategy) and the generated strategy code
//                    (WealthLab 8; TradeStation with pyramiding off) trade a pattern, so the search's
//                    statistics equal palvalidator's backtest (acceptance test 10). Production
//                    default.
//   PalFormationBar  the signal is taken if t - d >= e: Price Action Lab's rule (DESIGN.md 3.6
//                    rule 6). Stricter for delayed patterns. Used by --pal-compatible, to compare
//                    with PAL's exports and the Python reference; the backtester does not
//                    implement it.
//
// For d = 0 the two rules are the same; in both, a signal on the exit bar itself is allowed (the
// entry is on the next open).

#pragma once

#include <stdexcept>
#include <string>

namespace mkc_palsearch
{
  /// When a delayed pattern's next signal may be taken after its previous trade exits; see the
  /// comment at the top of this file.
  enum class DelayBlockingRule
  {
    SignalBar,
    PalFormationBar
  };

  /// The production default (owner decision, DESIGN.md 8.6).
  constexpr DelayBlockingRule defaultDelayBlockingRule = DelayBlockingRule::SignalBar;

  inline const char* delayBlockingRuleName(DelayBlockingRule rule)
  {
    return rule == DelayBlockingRule::PalFormationBar ? "PalFormationBar" : "SignalBar";
  }

  /// "SignalBar" or "PalFormationBar". @throws std::invalid_argument for anything else.
  inline DelayBlockingRule parseDelayBlockingRule(const std::string& name)
  {
    if (name == "SignalBar")
      return DelayBlockingRule::SignalBar;
    if (name == "PalFormationBar")
      return DelayBlockingRule::PalFormationBar;
    throw std::invalid_argument("unknown delay blocking rule '" + name +
                                "' (expected SignalBar or PalFormationBar)");
  }
} // namespace mkc_palsearch
