// OutcomeTable.cpp

#include "OutcomeTable.h"

#include <limits>
#include <stdexcept>

namespace mkc_palsearch
{
  OutcomeTable::OutcomeTable(const PriceMatrix& prices, Side side, double targetPct, double stopPct)
    : mSide(side),
      mTargetPct(targetPct),
      mStopPct(stopPct),
      mOutcome(prices.size(), static_cast<std::int8_t>(TradeOutcome::Unresolved)),
      mExitBar(prices.size(), static_cast<std::uint32_t>(prices.size()))
  {
    if (!(targetPct > 0.0) || !(stopPct > 0.0))
      throw std::invalid_argument("OutcomeTable: target and stop percentages must be positive");

    const std::size_t n = prices.size();
    if (n >= std::numeric_limits<std::uint32_t>::max())
      throw std::invalid_argument("OutcomeTable: too many bars");

    const double* open = prices.fieldData(PriceField::Open);
    const double* high = prices.fieldData(PriceField::High);
    const double* low = prices.fieldData(PriceField::Low);
    const bool isLong = (side == Side::Long);

    // The arithmetic below mirrors reference/pal_ref.py (OutcomeTable) operation for operation,
    // so that target and stop prices are bit-identical to the reference.
    for (std::size_t t = 0; t + 1 < n; ++t)
      {
        const double entry = open[t + 1];
        double target, stop;
        if (isLong)
          {
            target = entry * (1.0 + targetPct / 100.0);
            stop = entry * (1.0 - stopPct / 100.0);
          }
        else
          {
            target = entry * (1.0 - targetPct / 100.0);
            stop = entry * (1.0 + stopPct / 100.0);
          }

        for (std::size_t k = t + 1; k < n; ++k)
          {
            const bool stopHit = isLong ? (low[k] <= stop) : (high[k] >= stop);
            const bool targetHit = isLong ? (high[k] >= target) : (low[k] <= target);

            // Stop is checked first: both on the same bar counts as a loss (rule 4).
            if (stopHit)
              {
                mOutcome[t] = static_cast<std::int8_t>(TradeOutcome::Loss);
                mExitBar[t] = static_cast<std::uint32_t>(k);
                break;
              }
            if (targetHit)
              {
                mOutcome[t] = static_cast<std::int8_t>(TradeOutcome::Win);
                mExitBar[t] = static_cast<std::uint32_t>(k);
                break;
              }
          }
      }
  }
} // namespace mkc_palsearch
