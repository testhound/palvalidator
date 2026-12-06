#pragma once

// MicroTargetSlippage.h - the meta-strategy stage's slippage-floor auto-tune for micro-target
// strategies (MetaStrategyAnalyzer::determineEffectiveSlippageFloor).
//
// Units: a pattern's profit target (PriceActionLabPattern::getProfitTargetAsDecimal) is in
// PERCENT: PROFIT TARGET 0.457369 means 0.457369%. The threshold below is in percent too. The
// slippage floor, the configured slippage and the OOS spread statistics are FRACTIONS
// (0.001 = 10 bps).

#include <memory>
#include <optional>
#include <ostream>
#include <vector>

#include "filtering/FilteringTypes.h"

namespace palvalidator
{
  namespace filtering
  {
    /// Strategies whose average profit target is below this many percent are micro-target
    /// (low-volatility) strategies.
    inline const Num kMicroTargetThresholdPercent = Num("0.75");

    /// The average profit target of the strategies with a pattern, in percent; none if no
    /// strategy has one.
    std::optional<Num> averageProfitTargetPercent(const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies);

    /**
     * @brief The slippage floor (a fraction) the meta-strategy's cost hurdles use.
     *
     * A micro-target strategy (average target below kMicroTargetThresholdPercent) gets 0 when OOS
     * spread statistics exist (the actual spread then drives the cost), otherwise 2 bps; the choice
     * is reported on `out`. Any other strategy, or no average target, keeps `configuredSlippage`
     * and prints nothing.
     */
    std::optional<Num> effectiveSlippageFloor(const std::optional<Num>& averageTargetPercent,
                                              const std::optional<Num>& configuredSlippage,
                                              const std::optional<OOSSpreadStats>& oosSpreadStats,
                                              std::ostream& out);
  }
}
