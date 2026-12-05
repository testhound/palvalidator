// PalTradeSimulator.h
//
// Delay-aware, one-position-at-a-time trade simulation (DESIGN.md 3.6 rules 6-7, 5.4).
//
// A pattern with delay d fires on signal bar t exactly when its undelayed ranking holds on the
// formation bar f = t - d. Whether the signal is taken after the previous trade's exit bar e
// depends on the delay-blocking rule (libs/backtesting/DelayBlockingRule.h, DESIGN.md 8.6):
//   PalFormationBar  f >= e (PAL's rule 6). Unresolved trades (no exit before the end of data) are
//                    not counted and do not block later signals (PAL's rule 5).
//   SignalBar        t >= e, as the backtester and the generated strategy code trade it. An
//                    unresolved trade is not counted either, but the position stays open to the
//                    end of the data, so it blocks every later signal.
// In both, a signal on the exit bar itself is allowed (the entry is on the next open).
//
// The simulator takes FORMATION bars, which is what the search's ranking groups produce directly.
// For a parsed (delayed) pattern, formation bars are its firing bars minus its delay.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "DelayBlockingRule.h"
#include "OutcomeTable.h"

namespace mkc_palsearch
{
  /// Trade statistics as PAL reports them.
  struct TradeStatistics
  {
    std::uint32_t trades = 0;               ///< counted (resolved) trades
    std::uint32_t wins = 0;                 ///< trades that hit the target
    std::uint32_t maxConsecutiveLosses = 0; ///< PAL's CL

    std::uint32_t losses() const { return trades - wins; }

    /// Percentage of winning trades, computed as 100.0 * wins / trades (0 if no trades).
    double winPercent() const
    {
      return trades == 0 ? 0.0 : 100.0 * static_cast<double>(wins) / static_cast<double>(trades);
    }

    friend bool operator==(const TradeStatistics& a, const TradeStatistics& b)
    {
      return a.trades == b.trades && a.wins == b.wins &&
             a.maxConsecutiveLosses == b.maxConsecutiveLosses;
    }
  };

  class PalTradeSimulator
  {
  public:
    /**
     * @brief Simulates a pattern from its formation bars.
     * @param first, last  Formation bars, strictly increasing.
     * @param delay        The pattern's delay d (signal bar = formation bar + d).
     * @param table        Outcomes for the pattern's side, target and stop.
     * @param rule         When a signal may be taken after the previous exit.
     */
    static TradeStatistics simulate(const std::uint32_t* first,
                                    const std::uint32_t* last,
                                    std::uint32_t delay,
                                    const OutcomeTable& table,
                                    mkc_palsearch::DelayBlockingRule rule)
    {
      const bool palRule = (rule == mkc_palsearch::DelayBlockingRule::PalFormationBar);
      TradeStatistics stats;
      const std::size_t n = table.size();
      std::size_t busyUntil = 0;   // bars (formation or signal, by the rule) before this are blocked
      std::uint32_t lossRun = 0;

      for (const std::uint32_t* it = first; it != last; ++it)
        {
          const std::size_t formationBar = *it;
          const std::size_t signalBar = formationBar + delay;
          if (signalBar >= n)
            break;                          // bars are increasing: nothing later fits either
          if ((palRule ? formationBar : signalBar) < busyUntil)
            continue;                       // still in the previous trade

          const TradeOutcome outcome = table.outcome(signalBar);
          if (outcome == TradeOutcome::Unresolved)
            {
              if (palRule)
                continue;                   // not counted, does not block (PAL rule 5)
              break;                        // open to the end of the data: blocks the rest
            }

          ++stats.trades;
          if (outcome == TradeOutcome::Win)
            {
              ++stats.wins;
              lossRun = 0;
            }
          else if (++lossRun > stats.maxConsecutiveLosses)
            {
              stats.maxConsecutiveLosses = lossRun;
            }
          busyUntil = table.exitBar(signalBar);
        }
      return stats;
    }

    static TradeStatistics simulate(const std::vector<std::uint32_t>& formationBars,
                                    std::uint32_t delay,
                                    const OutcomeTable& table,
                                    mkc_palsearch::DelayBlockingRule rule)
    {
      return simulate(formationBars.data(), formationBars.data() + formationBars.size(), delay, table,
                      rule);
    }
  };
} // namespace mkc_palsearch
