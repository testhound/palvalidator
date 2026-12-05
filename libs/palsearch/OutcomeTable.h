// OutcomeTable.h
//
// Precomputed outcome of a trade for a signal on every bar (DESIGN.md 3.6 rules 1-5, 5.3).
//
// For a signal on bar t:
//   1. entry at Open[t+1];
//   2. long:  target = entry * (1 + T/100), stop = entry * (1 - S/100)
//      short: target = entry * (1 - T/100), stop = entry * (1 + S/100);
//   3. exits are checked from the entry bar (t+1) onward with each bar's High and Low:
//      long  stop hit if Low <= stop,  target hit if High >= target;
//      short stop hit if High >= stop, target hit if Low <= target;
//   4. if both are hit on the same bar the trade is a loss;
//   5. a trade with no exit by the last bar is unresolved (not counted).
//
// The outcome depends only on (side, T, S, t), so one table per side serves every pattern.
// The table is immutable after construction and safe to share between threads.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "PalSearchTypes.h"
#include "PriceMatrix.h"

namespace mkc_palsearch
{
  enum class TradeOutcome : std::int8_t
  {
    Unresolved = -1,
    Loss = 0,
    Win = 1
  };

  class OutcomeTable
  {
  public:
    /**
     * @param prices     Price data (read during construction only; not retained).
     * @param side       Trade direction.
     * @param targetPct  Profit target in percent of the entry price (> 0).
     * @param stopPct    Stop loss in percent of the entry price (> 0).
     * @throws std::invalid_argument if a percentage is not positive.
     */
    OutcomeTable(const PriceMatrix& prices, Side side, double targetPct, double stopPct);

    /// Number of bars (equals the PriceMatrix size).
    std::size_t size() const { return mOutcome.size(); }

    /// Outcome of a signal on `signalBar` (entry on the next bar's open).
    TradeOutcome outcome(std::size_t signalBar) const
    {
      return static_cast<TradeOutcome>(mOutcome[signalBar]);
    }

    /// Bar on which the trade for a signal on `signalBar` exits; size() if unresolved.
    std::uint32_t exitBar(std::size_t signalBar) const { return mExitBar[signalBar]; }

    Side side() const { return mSide; }
    double targetPercent() const { return mTargetPct; }
    double stopPercent() const { return mStopPct; }

  private:
    Side mSide;
    double mTargetPct;
    double mStopPct;
    std::vector<std::int8_t> mOutcome;
    std::vector<std::uint32_t> mExitBar;
  };
} // namespace mkc_palsearch
