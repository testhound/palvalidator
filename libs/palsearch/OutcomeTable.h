// OutcomeTable.h
//
// Precomputed outcome of a trade for a signal on every bar (DESIGN.md 3.6 rules 1-5, 5.3).
//
// For a signal on bar t:
//   1. entry at Open[t+1];
//   2. long:  target = entry * (1 + T/100), stop = entry * (1 - S/100)
//      short: target = entry * (1 - T/100), stop = entry * (1 + S/100);
//   3. exits are checked with each bar's High and Low, from the entry bar (t+1) with same-day exits,
//      otherwise from t+2 (ExitRules):
//      long  stop hit if Low <= stop,  target hit if High >= target;
//      short stop hit if High >= stop, target hit if Low <= target;
//   4. if both are hit on the same bar the trade is a loss;
//   5. with a maximum holding period N, a trade not closed by bar t+1+N exits at Open[t+2+N]
//      (a time exit; ExitRules.h);
//   6. a trade with no exit by the last bar is unresolved (not counted).
// PAL's rules (ExitRules::pal()) are same-day exits and no holding period.
//
// Besides win or loss, each trade has its profit in nominal units (profitUnits()): +1 for the
// target, -1 for the stop, and for a time exit its return divided by T (a gain) or by S (a loss).
// The acceptance filter uses them (AcceptanceFilter, DESIGN.md 3.7).
//
// Two price conventions:
//   - unrounded (PAL, --pal-compatible): target and stop in double, operation for operation as
//     reference/pal_ref.py computes them;
//   - rounded to the execution tick (production): target and stop exactly as the backtester's
//     broker computes and rounds them (ExitPriceRounding), so the outcome is the backtest's.
//
// The outcome depends only on (side, T, S, exit rules, t), so one table per side serves every
// pattern.
// The table is immutable after construction and safe to share between threads.

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "ExitPriceRounding.h"
#include "ExitRules.h"
#include "PalSearchTypes.h"
#include "PriceMatrix.h"
#include "number.h"

namespace mkc_palsearch
{
  enum class TradeOutcome : std::int8_t
  {
    Unresolved = -1,
    Loss = 0,
    Win = 1
  };

  /// How a trade ended.
  enum class ExitKind : std::int8_t
  {
    None = -1,   ///< unresolved
    Stop = 0,
    Target = 1,
    Time = 2     ///< maximum holding period reached: exit at the next open
  };

  /**
   * @brief The outcome of a trade signalled on each bar, for one side, target and stop: computed
   *        once, then looked up by every pattern.
   *
   * Every pattern of a side trades with the same entry, target and stop rules, so a trade's
   * outcome depends only on the bar it is signalled on, not on the pattern that signalled it.
   * Instead of simulating each pattern's trades price by price, the search builds this table once
   * per side (one entry per bar), and simulating a candidate becomes a series of O(1) lookups.
   * With hundreds of thousands of candidates, each at six delays, this is where most of the
   * search's speed comes from.
   *
   * For a signal on bar t the table holds the outcome (Win, Loss or Unresolved), the exit bar, the
   * exit kind (stop, target or time) and the profit in nominal units (used when a maximum holding
   * period ends trades at neither level). See the file comment for the trade rules.
   *
   * The constructor chooses the price convention:
   *   - double target and stop: PAL's unrounded prices (comparisons with PAL and the reference);
   *   - decimal target and stop with an ExitPriceRounding: production, the levels rounded to the
   *     tick as the backtester rounds them.
   *
   * Built by PatternSearchEngine, one per searched side. It does not keep the PriceMatrix.
   * Immutable; it can be shared between threads.
   */
  class OutcomeTable
  {
  public:
    /**
     * @param prices     Price data (read during construction only; not retained).
     * @param side       Trade direction.
     * @param targetPct  Profit target in percent of the entry price (> 0).
     * @param stopPct    Stop loss in percent of the entry price (> 0).
     * @param rules      Same-day exits and maximum holding period (default: PAL's).
     * @throws std::invalid_argument if a percentage is not positive.
     */
    OutcomeTable(const PriceMatrix& prices, Side side, double targetPct, double stopPct,
                 ExitRules rules = ExitRules::pal());

    /**
     * @brief Outcomes with target and stop rounded to the execution tick, as the backtester trades
     *        them: for a signal on bar t the entry is Open[t+1] (as a decimal<8>); the exit orders
     *        checked on the entry bar (same-day exits) are dated t+1, those checked on a later bar k
     *        are dated k-1.
     * @throws std::invalid_argument if a percentage is not positive, or a price in `prices` is not
     *         a decimal<8> value (prices must come from a decimal time series).
     */
    OutcomeTable(const PriceMatrix& prices, Side side, const num::DefaultNumber& targetPct,
                 const num::DefaultNumber& stopPct, const ExitPriceRounding& rounding, ExitRules rules);

    /// Number of bars (equals the PriceMatrix size).
    std::size_t size() const { return mOutcome.size(); }

    /// Outcome of a signal on `signalBar` (entry on the next bar's open).
    TradeOutcome outcome(std::size_t signalBar) const
    {
      return static_cast<TradeOutcome>(mOutcome[signalBar]);
    }

    /// Bar on which the trade for a signal on `signalBar` exits; size() if unresolved.
    std::uint32_t exitBar(std::size_t signalBar) const { return mExitBar[signalBar]; }

    /// How the trade for a signal on `signalBar` ended.
    ExitKind exitKind(std::size_t signalBar) const { return static_cast<ExitKind>(mExitKind[signalBar]); }

    /// The trade's profit in nominal units: +1 target, -1 stop; a time exit's return in percent
    /// divided by T if positive, by S otherwise. 0 if unresolved.
    double profitUnits(std::size_t signalBar) const { return mProfitUnits[signalBar]; }

    const ExitRules& exitRules() const { return mRules; }

    Side side() const { return mSide; }
    double targetPercent() const { return mTargetPct; }
    double stopPercent() const { return mStopPct; }

  private:
    Side mSide;
    double mTargetPct;
    double mStopPct;
    ExitRules mRules;
    std::vector<std::int8_t> mOutcome;
    std::vector<std::int8_t> mExitKind;
    std::vector<std::uint32_t> mExitBar;
    std::vector<double> mProfitUnits;

    /// Fills the table; `levels.start(t)` prepares signal t, `levels.at(t, k)` gives the target
    /// and stop active on bar k.
    template <class Levels>
    void build(const PriceMatrix& prices, Levels& levels);
  };
} // namespace mkc_palsearch
