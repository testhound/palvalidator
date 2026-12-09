#pragma once

#include "filtering/FilteringTypes.h"
#include "filtering/TradingHurdleCalculator.h"
#include <ostream>

namespace palvalidator::filtering::stages
{
  using namespace palvalidator::filtering;

  /**
   * @brief Calculates the single-strategy cost hurdle (DESIGN.md 9.7).
   *
   * The hurdle is trades per year × the mean round-trip cost of the strategy's closed trades under
   * the context's trade cost model (StrategyAnalysisContext::costModel). The bootstrap returns are
   * already net of these costs, so the hurdle is a cost-stress margin; only the advisory stages
   * use it.
   *
   * @param calc The hurdle calculator.
   */
  class HurdleAnalysisStage
  {
  public:
    explicit HurdleAnalysisStage(const TradingHurdleCalculator& calc);

    /**
     * @brief Calculates the hurdle for the context's backtest and logs its components.
     *
     * @param ctx The strategy analysis context, after the backtest (backtester and cloned
     *        strategy set); without them, λ and the mean round trip are zero.
     * @param os The output stream for logging.
     * @return The trades per year, the mean round-trip cost and the hurdle.
     */
    HurdleAnalysisResult execute(const StrategyAnalysisContext& ctx,
                                 std::ostream& os) const;

  private:
    TradingHurdleCalculator mHurdleCalculator;
  };

} // namespace palvalidator::filtering::stages
