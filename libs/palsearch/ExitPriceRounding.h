// ExitPriceRounding.h
//
// Targets and stops rounded to the security's execution tick, exactly as the backtester's broker
// rounds its exit orders (DESIGN.md 8.6, acceptance test 10).
//
// The backtester (libs/backtesting, BacktesterStrategy<Decimal>::Broker) computes an exit price
// from the entry fill price with LongProfitTarget / LongStopLoss (or the Short versions), in
// decimal<8>, then rounds it with num::Round2Tick to the execution tick: the security's tick from
// SecurityAttributesFactory, adjusted for equities by the broker's tick policies (today
// NysePre2001Fractions: 1/8 before 1997-06-01, 1/16 before 2001-04-09; and Rule612SubPenny with
// split-adjusted prices). This class calls the same function, mkc_timeseries::computeExecutionTick,
// with the policy choices BacktesterStrategy<Decimal> exposes (BrokerTickRules); it does not name
// the policies itself, so a change to the backtester's broker reaches the search (DESIGN.md 8.12).
// The search's trade outcomes are therefore the ones palvalidator's backtest gets. Real orders
// fill at real ticks, so these are also the more truthful statistics.
//
// The tick regime depends on the date the exit order is placed: the entry bar for the stop and
// target active on the entry bar (same-day exits), and bar k - 1 for the orders that fill on a
// later bar k. OutcomeTable applies that.
//
// PAL (and --pal-compatible) uses unrounded prices; the search then does not use this class.

#pragma once

#include <memory>
#include <string>

#include <boost/date_time/gregorian/gregorian.hpp>

#include "PalSearchTypes.h"
#include "PriceTickPolicies.h"
#include "SecurityAttributes.h"
#include "number.h"

namespace mkc_palsearch
{
  /**
   * @brief Rounds a trade's target and stop to prices the market could trade, exactly as the
   *        backtester does.
   *
   * PAL computes target = entry * (1 + T/100) and treats it as an exact price. A real order, and
   * palvalidator's backtester, uses the security's tick grid: cents today, 1/16 or 1/8 of a dollar
   * for older equity data. Rounding moves a level by up to half a tick, which is enough to turn a
   * trade PAL counts as a win into a loss (ExitPriceRoundingTest has a DIA example). With this
   * class the search's trade outcomes equal the backtester's.
   *
   * It implements no rounding rule itself: it calls the backtester's own code (ProfitTarget and
   * StopLoss, and computeExecutionTick with BacktesterStrategy's BrokerTickRules), so a change to
   * the broker carries over to the search.
   *
   * Constructed from a symbol known to SecurityAttributesFactory
   * (SearchConfiguration::exitTickSymbol); used only by OutcomeTable.
   */
  class ExitPriceRounding
  {
  public:
    using Num = num::DefaultNumber;
    using Tick = mkc_timeseries::ExecutionTick<Num>;   ///< the tick and its half

    /// @throws std::invalid_argument if the symbol has no SecurityAttributes (the backtester
    ///         cannot trade it either).
    explicit ExitPriceRounding(const std::string& symbol);

    const std::string& symbol() const { return mSymbol; }

    /// The execution tick (and half tick) for an exit order placed on `orderDate` for a trade
    /// entered at `entry`: StrategyBroker::computeExecutionTick for BacktesterStrategy's broker.
    Tick executionTick(const boost::gregorian::date& orderDate, const Num& entry) const;

    /// Target and stop for a trade entered at `entry` (target/stop in percent of the entry),
    /// unrounded, as the broker computes them before rounding.
    static Num unroundedTarget(Side side, const Num& entry, const Num& targetPercent);
    static Num unroundedStop(Side side, const Num& entry, const Num& stopPercent);

    /// `price` rounded to `tick` as the broker rounds it (StrategyBroker::roundToExecutionTick).
    static Num round(const Num& price, const Tick& tick);

  private:
    std::string mSymbol;
    std::shared_ptr<mkc_timeseries::SecurityAttributes<Num>> mAttributes;
  };
} // namespace mkc_palsearch
