#pragma once

#include "number.h"

namespace palvalidator
{
  namespace filtering
  {
    using Num = num::DefaultNumber;

    /**
     * @brief The single-strategy cost hurdle (DESIGN.md 9.7): the annualized cost of a
     *        strategy's trades under the run's trade cost model.
     *
     * The hurdle is trades per year × the mean round-trip cost of the strategy's own trades
     * (TradeCostModel::roundTripCost). The bootstrap returns are already net of one round of
     * these costs, so a lower bound above the hurdle covers the costs twice: a cost-stress
     * margin, used by the advisory stages only.
     *
     * The calculator has no parameters; the costs come from the cost model through the mean
     * round trip.
     */
    class TradingHurdleCalculator
    {
    public:
      /**
       * @brief The annualized trading cost hurdle.
       * @param annualizedTrades Trades per year (λ).
       * @param meanRoundTripCost The mean round-trip cost of the strategy's trades, a fraction.
       * @return annualizedTrades × meanRoundTripCost.
       */
      Num calculateTradingCostHurdle(const Num& annualizedTrades, const Num& meanRoundTripCost) const;
    };
  } // namespace filtering
} // namespace palvalidator
