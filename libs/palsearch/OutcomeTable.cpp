// OutcomeTable.cpp

#include "OutcomeTable.h"

#include <cmath>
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

  namespace
  {
    /// The decimal<8> value a PriceMatrix double was converted from (exact for prices below
    /// about 4.5e7; checked by converting back).
    num::DefaultNumber decimalPrice(double value)
    {
      num::DefaultNumber d;
      d.setUnbiased(static_cast<long long>(std::llround(value * 1e8)));
      if (num::to_double(d) != value)
        throw std::invalid_argument("OutcomeTable: price is not a decimal<8> value");
      return d;
    }
  }

  OutcomeTable::OutcomeTable(const PriceMatrix& prices, Side side, const num::DefaultNumber& targetPct,
                             const num::DefaultNumber& stopPct, const ExitPriceRounding& rounding)
    : mSide(side),
      mTargetPct(num::to_double(targetPct)),
      mStopPct(num::to_double(stopPct)),
      mOutcome(prices.size(), static_cast<std::int8_t>(TradeOutcome::Unresolved)),
      mExitBar(prices.size(), static_cast<std::uint32_t>(prices.size()))
  {
    using Num = num::DefaultNumber;
    if (!(targetPct > Num(0)) || !(stopPct > Num(0)))
      throw std::invalid_argument("OutcomeTable: target and stop percentages must be positive");

    const std::size_t n = prices.size();
    if (n >= std::numeric_limits<std::uint32_t>::max())
      throw std::invalid_argument("OutcomeTable: too many bars");

    const double* open = prices.fieldData(PriceField::Open);
    const double* high = prices.fieldData(PriceField::High);
    const double* low = prices.fieldData(PriceField::Low);
    const bool isLong = (side == Side::Long);

    for (std::size_t t = 0; t + 1 < n; ++t)
      {
        const Num entry = decimalPrice(open[t + 1]);
        const Num rawTarget = ExitPriceRounding::unroundedTarget(side, entry, targetPct);
        const Num rawStop = ExitPriceRounding::unroundedStop(side, entry, stopPct);

        // Rounded prices for the current tick; recomputed only when the tick changes (the
        // fractional-pricing regime can change while a trade is open).
        Num tick(-1);
        double target = 0.0, stop = 0.0;

        for (std::size_t k = t + 1; k < n; ++k)
          {
            const std::size_t orderBar = (k == t + 1) ? k : k - 1;
            const Num barTick = rounding.executionTick(prices.timestamp(orderBar).date(), entry);
            if (barTick != tick)
              {
                tick = barTick;
                target = num::to_double(rounding.round(rawTarget, tick));
                stop = num::to_double(rounding.round(rawStop, tick));
              }

            const bool stopHit = isLong ? (low[k] <= stop) : (high[k] >= stop);
            const bool targetHit = isLong ? (high[k] >= target) : (low[k] <= target);

            // The broker processes stops before limits: both on the same bar is a loss.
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
