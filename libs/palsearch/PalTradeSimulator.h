// PalTradeSimulator.h
//
// Delay-aware, one-position-at-a-time trade simulation (DESIGN.md 3.6 rules 6-7, 5.4).
//
// A pattern with delay d fires on signal bar t exactly when its undelayed ranking holds on the
// formation bar f = t - d. Whether the signal is taken after the previous trade's exit bar e
// depends on the delay-blocking rule (DelayBlockingRule.h, DESIGN.md 8.6):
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
#include <limits>
#include <vector>

#include "DelayBlockingRule.h"
#include "OutcomeTable.h"

namespace mkc_palsearch
{
  /**
   * @brief A pattern's in-sample results at one delay: PAL's statistics plus the time exits.
   *
   * PAL reports three numbers per pattern: Trades (the resolved trades), the win % of the traded
   * side (PL for a long pattern, PS for a short one; see PalPercent.h) and CL (the longest run of
   * consecutive losing trades). `trades`, `wins` and `maxConsecutiveLosses` give them. The
   * time-exit fields are non-zero only with a maximum holding period; nominalWinPercent() and
   * profitFactor() then count each time exit by what it actually returned.
   */
  struct TradeStatistics
  {
    std::uint32_t trades = 0;               ///< counted (resolved) trades
    std::uint32_t wins = 0;                 ///< trades with a positive return (target, or a time exit)
    std::uint32_t maxConsecutiveLosses = 0; ///< PAL's CL

    /// Time exits among the wins and losses, and their summed profit in nominal units
    /// (OutcomeTable::profitUnits: return / T for a gain, |return| / S for a loss).
    std::uint32_t timeExitWins = 0;
    std::uint32_t timeExitLosses = 0;
    double timeExitGainUnits = 0.0;
    double timeExitLossUnits = 0.0;

    std::uint32_t losses() const { return trades - wins; }
    std::uint32_t timeExits() const { return timeExitWins + timeExitLosses; }

    /// Percentage of winning trades, computed as 100.0 * wins / trades (0 if no trades).
    double winPercent() const
    {
      return trades == 0 ? 0.0 : 100.0 * static_cast<double>(wins) / static_cast<double>(trades);
    }

    /// Gains in units of T: one per target exit, plus the time exits' gains.
    double gainUnits() const { return static_cast<double>(wins - timeExitWins) + timeExitGainUnits; }

    /// Losses in units of S: one per stop exit, plus the time exits' losses.
    double lossUnits() const { return static_cast<double>(losses() - timeExitLosses) + timeExitLossUnits; }

    /**
     * @brief The win % the profitability threshold is compared with (DESIGN.md 3.7, owner decision
     *        8.6): 100 * gainUnits / (gainUnits + lossUnits). The threshold Pf / (Pf + T/S) is the
     *        win % at which wins at +T and losses at -S give profit factor Pf; this measure counts a
     *        time exit by what it actually returned, so passing it means a nominal profit factor of
     *        at least Pf. Without time exits it equals winPercent(), bit for bit.
     */
    double nominalWinPercent() const
    {
      const double gain = gainUnits(), total = gain + lossUnits();
      return total > 0.0 ? 100.0 * gain / total : 0.0;
    }

    /// Nominal profit factor (gainUnits * T) / (lossUnits * S), given payoffRatio = T / S;
    /// infinite with no losses. Without time exits: wins * T / (losses * S).
    double profitFactor(double payoffRatio) const
    {
      const double loss = lossUnits();
      if (loss <= 0.0)
        return std::numeric_limits<double>::infinity();
      return gainUnits() * payoffRatio / loss;
    }

    friend bool operator==(const TradeStatistics& a, const TradeStatistics& b)
    {
      return a.trades == b.trades && a.wins == b.wins &&
             a.maxConsecutiveLosses == b.maxConsecutiveLosses && a.timeExitWins == b.timeExitWins &&
             a.timeExitLosses == b.timeExitLosses && a.timeExitGainUnits == b.timeExitGainUnits &&
             a.timeExitLossUnits == b.timeExitLossUnits;
    }
  };

  /**
   * @brief Plays out one pattern's trades over the history, one position at a time.
   *
   * Input: the bars on which the pattern formed (a RankingGroup's bars), its delay, and the
   * OutcomeTable of its side. The simulator walks the signals in time order. A signal is skipped
   * while the previous trade is still open (DelayBlockingRule says what that means for a delayed
   * pattern); otherwise the trade's outcome is read from the table. The result is a
   * TradeStatistics.
   *
   * About delay: PAL can shift a pattern into the past. A pattern with delay d has every offset
   * increased by d ("CLOSE OF 3 BARS AGO" instead of "CLOSE OF 0 BARS AGO"), so it fires on bar
   * t = f + d when its undelayed ordering formed on bar f, and its trade enters at Open[t+1]. Each
   * delay is a different pattern with different statistics: the engine simulates delays
   * 0 .. maxDelay and the DelayPolicy picks one.
   *
   * Stateless: call the static simulate().
   */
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
          const bool timeExit = table.exitKind(signalBar) == ExitKind::Time;
          if (outcome == TradeOutcome::Win)
            {
              ++stats.wins;
              lossRun = 0;
              if (timeExit)
                {
                  ++stats.timeExitWins;
                  stats.timeExitGainUnits += table.profitUnits(signalBar);
                }
            }
          else
            {
              if (++lossRun > stats.maxConsecutiveLosses)
                stats.maxConsecutiveLosses = lossRun;
              if (timeExit)
                {
                  ++stats.timeExitLosses;
                  stats.timeExitLossUnits -= table.profitUnits(signalBar);
                }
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
