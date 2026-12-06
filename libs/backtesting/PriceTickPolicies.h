// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//

#ifndef MKC_PRICE_TICK_POLICIES_H_
#define MKC_PRICE_TICK_POLICIES_H_

#include <algorithm>
#include <memory>
#include <boost/date_time/gregorian/gregorian.hpp>
#include "number.h"
#include "SecurityAttributes.h"
#include "DecimalConstants.h"

namespace mkc_timeseries
{
  // ---------------------------------------------------------------------------
  // Tick computation policies
  //
  // Each policy answers: "what tick should be used for this (date, attrs, price)?"
  // Composable, header-only, zero runtime cost via static dispatch.
  //
  // These are consumed by:
  //   - StrategyBroker, when rounding order prices to a realistic execution grid
  //     (through computeExecutionTick, below)
  //   - SecurityAttributesAwareRounding (RoundingPolicies.h), when snapping raw
  //     OHLC prices read from CSV files to the same grid
  //
  // Using the same tick rules in both consumers keeps backtest data and order
  // prices on a single, self-consistent price grid.
  // ---------------------------------------------------------------------------

  /**
   * @brief No-op fractional policy (default).
   * Leaves the tick unchanged.
   */
  template <class Decimal>
  struct NoFractions
  {
    static Decimal apply(const boost::gregorian::date&,
                         const std::shared_ptr<SecurityAttributes<Decimal>>&,
                         Decimal tickIn)
    {
      return tickIn;
    }
  };

  /**
   * @brief NYSE-style pre-2001 fractional grid.
   * - < 1997-06-01 : 1/8
   * - < 2001-04-09 : 1/16
   * - >= 2001-04-09: decimal ticks
   * Applies only to equities.
   */
  template <class Decimal>
  struct NysePre2001Fractions
  {
    static Decimal apply(const boost::gregorian::date& d,
                         const std::shared_ptr<SecurityAttributes<Decimal>>& attrs,
                         Decimal tickIn)
    {
      if (!attrs || !attrs->isEquitySecurity())
        return tickIn;

      using boost::gregorian::date;

      const date cut_1_8 (1997, 6, 1);
      const date cut_1_16(2001, 4, 9);
      const Decimal eighth    = num::fromString<Decimal>("0.125");
      const Decimal sixteenth = num::fromString<Decimal>("0.0625");

      if (d < cut_1_8)
        return std::max(tickIn, eighth);

      if (d < cut_1_16)
        return std::max(tickIn, sixteenth);

      return tickIn;
    }
  };

  /**
   * @brief SEC Rule 612 sub-penny policy.
   *
   * If PricesAreSplitAdjusted==true (typical for adjusted historical series),
   * sub-pennies for < $1 are DISABLED (to avoid spurious sub-$1 from split adjustments).
   * If PricesAreSplitAdjusted==false (unadjusted quotes), allows $0.0001 when refPrice < $1.
   * Always enforces a minimum of $0.01 for refPrice >= $1 for equities.
   *
   * You do not want Rule612SubPenny to modify the tick if prices are split-adjusted,
   * because with split-adjusted histories the number you see on a given day is not the
   * price traders actually quoted that day. A $50 stock in 2000 may appear as $0.25 after
   * later splits. If we blindly apply Rule 612 ("< $1 may quote in $0.0001") to that
   * adjusted $0.25, we would allow sub-penny orders that were impossible in the real
   * market, biasing fills and P&L.
   *
   * Why sub-pennies + split-adjusted prices is risky:
   *
   * False <$1 triggers. Split adjustment can push historic prices below $1 even when the
   * contemporaneous price was $10, $50, etc. Treating those as sub-$1 will:
   *   - let you place tighter stops/targets,
   *   - round to a finer grid ($0.0001) than the market allowed,
   *   - create optimistic, non-realistic fills.
   *
   * Historical rules mismatch. Before 2001 you had fractions (1/8, 1/16 ...), later cents,
   * and only much later (Rule 612) sub-pennies for true <$1 quotes. Split-adjusted levels
   * blur those regime boundaries.
   *
   * Conservative vs optimistic bias. Using coarser ticks than reality (e.g., always $0.01)
   * is conservative (harder to fill); using finer ticks than reality (allowing $0.0001 due
   * to artificial < $1) is optimistic (easier to fill). For backtests, we would rather
   * avoid the optimistic error.
   */
  template <class Decimal, bool PricesAreSplitAdjusted = true>
  struct Rule612SubPenny
  {
    static Decimal apply(const Decimal& refPrice,
                         const std::shared_ptr<SecurityAttributes<Decimal>>& attrs,
                         Decimal tickIn)
    {
      if (!attrs || !attrs->isEquitySecurity())
        return tickIn;

      const Decimal one  = DecimalConstants<Decimal>::DecimalOne;
      const Decimal cent = DecimalConstants<Decimal>::EquityTick;        // 0.01
      const Decimal subp = num::fromString<Decimal>("0.0001");

      // >= $1: at least a cent
      Decimal tick = std::max(tickIn, cent);

      // < $1: only enable sub-pennies if NOT split-adjusted
      if constexpr (!PricesAreSplitAdjusted)
      {
        if (refPrice < one)
          tick = std::min(tick, subp);
      }

      return tick;
    }
  };

  // ---------------------------------------------------------------------------
  // The execution tick: the tick policies combined
  //
  // The one place that combines the policies for order prices. StrategyBroker
  // (computeExecutionTick) and the search's ExitPriceRounding (libs/palsearch)
  // both call it, with the broker's policy choices (ExecutionTickRules), so the
  // search rounds its exits exactly as the backtester does (DESIGN.md 8.12).
  //
  // SecurityAttributesAwareRounding (RoundingPolicies.h) does not use it: its
  // differences for data-file prices are deliberate.
  // ---------------------------------------------------------------------------

  /// An execution tick and its half, as num::Round2Tick takes them.
  template <class Decimal>
  struct ExecutionTick
  {
    Decimal tick;
    Decimal tickDiv2;
  };

  /**
   * @brief The execution tick for an order placed on `orderDate` near `refPrice`.
   *
   * Starts from the security's tick; for equities only, applies the fractional
   * policy (by date), then the sub-penny policy (by reference price). The half
   * tick is the attributes' precomputed value when no policy changed the tick,
   * otherwise tick / 2.
   */
  template <class Decimal,
            template<class> class FractionPolicy,
            template<class, bool> class SubPennyPolicy,
            bool PricesAreSplitAdjusted>
  ExecutionTick<Decimal> computeExecutionTick(const std::shared_ptr<SecurityAttributes<Decimal>>& attrs,
                                              const boost::gregorian::date& orderDate,
                                              const Decimal& refPrice)
  {
    const Decimal baseTick = attrs->getTick();
    Decimal execTick = baseTick;

    if (attrs->isEquitySecurity())
    {
      execTick = FractionPolicy<Decimal>::apply(orderDate, attrs, execTick);
      execTick = SubPennyPolicy<Decimal, PricesAreSplitAdjusted>::apply(refPrice, attrs, execTick);
    }

    ExecutionTick<Decimal> out;
    out.tick = execTick;
    out.tickDiv2 = (execTick == baseTick) ? attrs->getTickDiv2()
                                          : execTick / DecimalConstants<Decimal>::DecimalTwo;
    return out;
  }

  /**
   * @brief A set of policy choices for computeExecutionTick.
   *
   * StrategyBroker exposes its own as StrategyBroker::TickRules, and
   * BacktesterStrategy its broker's as BacktesterStrategy::BrokerTickRules, so
   * other code can round as the broker does without naming the policies.
   */
  template <template<class> class FractionPolicy,
            template<class, bool> class SubPennyPolicy,
            bool PricesAreSplitAdjusted>
  struct ExecutionTickRules
  {
    static constexpr bool kPricesAreSplitAdjusted = PricesAreSplitAdjusted;

    template <class Decimal>
    static ExecutionTick<Decimal> compute(const std::shared_ptr<SecurityAttributes<Decimal>>& attrs,
                                          const boost::gregorian::date& orderDate,
                                          const Decimal& refPrice)
    {
      return computeExecutionTick<Decimal, FractionPolicy, SubPennyPolicy, PricesAreSplitAdjusted>(
        attrs, orderDate, refPrice);
    }
  };

} // namespace mkc_timeseries

#endif // MKC_PRICE_TICK_POLICIES_H_
