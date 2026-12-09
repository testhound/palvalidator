#include "TradingHurdleCalculator.h"

namespace palvalidator
{
  namespace filtering
  {
    Num TradingHurdleCalculator::calculateTradingCostHurdle(const Num& annualizedTrades,
                                                            const Num& meanRoundTripCost) const
    {
      return annualizedTrades * meanRoundTripCost;
    }
  } // namespace filtering
} // namespace palvalidator
