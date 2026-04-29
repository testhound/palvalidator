// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file TradeClassification.h
 *
 * @brief Pure functions for classifying a closed trade's outcome:
 *        what kind of exit it was (profit target, stop loss, time stop)
 *        and what its terminal P&L percent was.
 *
 * These functions operate on raw entry/exit prices and pattern thresholds
 * with no dependency on the live backtester state. Keeping them in a
 * separate header lets them be exercised by unit tests without spinning
 * up real positions.
 */

#ifndef __TRADE_CLASSIFICATION_H
#define __TRADE_CLASSIFICATION_H 1

#include "TradeTrajectoryRecord.h"
#include "DecimalConstants.h"
#include "number.h"

namespace palholdinganalysis
{

/**
 * Classify the exit reason of a closed trade by comparing its realized
 * exit price to the pattern's profit target and stop loss thresholds.
 *
 * For a long: PT is hit if exit >= entry*(1+pt), SL is hit if exit <= entry*(1-sl).
 * For a short: PT is hit if exit <= entry*(1-pt), SL is hit if exit >= entry*(1+sl).
 * Otherwise the exit is classified as TimeStop.
 *
 * A small fractional tolerance (5 bps) is applied to the threshold compare
 * to absorb minor fill-price noise that does not affect the classification.
 *
 * @param entry                 The trade's entry price.
 * @param exit                  The trade's realized exit price.
 * @param profitTargetFraction  Profit target as positive decimal (e.g. 0.02 for 2%).
 * @param stopLossFraction      Stop loss as positive decimal (e.g. 0.01 for 1%).
 * @param isLong                Direction of the trade.
 */
inline ExitReason classifyExitReasonFromPrices(const Decimal& entry,
                                               const Decimal& exit,
                                               const Decimal& profitTargetFraction,
                                               const Decimal& stopLossFraction,
                                               bool isLong)
{
  using mkc_timeseries::DecimalConstants;
  const Decimal one       = DecimalConstants<Decimal>::DecimalOne;
  const Decimal tolerance = num::fromString<Decimal>("0.0005");

  if (isLong)
  {
    const Decimal ptThreshold = entry * (one + profitTargetFraction);
    const Decimal slThreshold = entry * (one - stopLossFraction);

    if (exit >= ptThreshold * (one - tolerance))
      return ExitReason::ProfitTarget;
    if (exit <= slThreshold * (one + tolerance))
      return ExitReason::StopLoss;
    return ExitReason::TimeStop;
  }
  else
  {
    const Decimal ptThreshold = entry * (one - profitTargetFraction);
    const Decimal slThreshold = entry * (one + stopLossFraction);

    if (exit <= ptThreshold * (one + tolerance))
      return ExitReason::ProfitTarget;
    if (exit >= slThreshold * (one - tolerance))
      return ExitReason::StopLoss;
    return ExitReason::TimeStop;
  }
}

/**
 * Compute the realized terminal P&L percent for a closed trade.
 *
 * Long:  (exit - entry) / entry * 100
 * Short: (entry - exit) / entry * 100
 *
 * No slippage adjustment — this is for signal-decay analysis, not
 * deployable PnL measurement.
 */
inline Decimal computeTerminalPnLPercentFromPrices(const Decimal& entry,
                                                   const Decimal& exit,
                                                   bool isLong)
{
  using mkc_timeseries::DecimalConstants;
  const Decimal hundred = DecimalConstants<Decimal>::DecimalOneHundred;

  if (isLong)
    return ((exit - entry) / entry) * hundred;
  else
    return ((entry - exit) / entry) * hundred;
}

} // namespace palholdinganalysis

#endif // __TRADE_CLASSIFICATION_H
