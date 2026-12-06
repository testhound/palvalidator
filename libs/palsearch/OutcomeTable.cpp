// OutcomeTable.cpp

#include "OutcomeTable.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace mkc_palsearch
{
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

    /// PAL's prices: unrounded, in double. The arithmetic mirrors reference/pal_ref.py
    /// (OutcomeTable) operation for operation, so target and stop are bit-identical to the
    /// reference.
    class UnroundedLevels
    {
    public:
      UnroundedLevels(const double* open, bool isLong, double targetPct, double stopPct)
        : mOpen(open), mIsLong(isLong), mTargetPct(targetPct), mStopPct(stopPct)
      {}

      void start(std::size_t t)
      {
        const double entry = mOpen[t + 1];
        if (mIsLong)
          {
            mTarget = entry * (1.0 + mTargetPct / 100.0);
            mStop = entry * (1.0 - mStopPct / 100.0);
          }
        else
          {
            mTarget = entry * (1.0 - mTargetPct / 100.0);
            mStop = entry * (1.0 + mStopPct / 100.0);
          }
      }

      std::pair<double, double> at(std::size_t, std::size_t) const { return {mTarget, mStop}; }

    private:
      const double* mOpen;
      bool mIsLong;
      double mTargetPct, mStopPct;
      double mTarget = 0.0, mStop = 0.0;
    };

    /// The backtester's prices: computed in decimal<8> from the entry and rounded to the execution
    /// tick of the bar the exit order is placed on (ExitPriceRounding).
    class RoundedLevels
    {
    public:
      using Num = num::DefaultNumber;

      RoundedLevels(const PriceMatrix& prices, Side side, const Num& targetPct, const Num& stopPct,
                    const ExitPriceRounding& rounding, bool sameDayExits)
        : mPrices(prices), mOpen(prices.fieldData(PriceField::Open)), mSide(side), mTargetPct(targetPct),
          mStopPct(stopPct), mRounding(rounding), mSameDayExits(sameDayExits)
      {}

      void start(std::size_t t)
      {
        mEntry = decimalPrice(mOpen[t + 1]);
        mRawTarget = ExitPriceRounding::unroundedTarget(mSide, mEntry, mTargetPct);
        mRawStop = ExitPriceRounding::unroundedStop(mSide, mEntry, mStopPct);
        mTick.tick = Num(-1);
      }

      std::pair<double, double> at(std::size_t t, std::size_t k)
      {
        // Orders active on the entry bar (same-day exits) are placed on it; any other order that
        // can fill on bar k is placed while processing bar k - 1.
        const std::size_t orderBar = (mSameDayExits && k == t + 1) ? k : k - 1;
        const ExitPriceRounding::Tick barTick = mRounding.executionTick(mPrices.timestamp(orderBar).date(), mEntry);
        if (barTick.tick != mTick.tick)
          {
            // Recomputed only when the tick changes (the fractional-pricing regime can change
            // while a trade is open). The half tick follows from the tick.
            mTick = barTick;
            mTarget = num::to_double(ExitPriceRounding::round(mRawTarget, mTick));
            mStop = num::to_double(ExitPriceRounding::round(mRawStop, mTick));
          }
        return {mTarget, mStop};
      }

    private:
      const PriceMatrix& mPrices;
      const double* mOpen;
      Side mSide;
      Num mTargetPct, mStopPct;
      const ExitPriceRounding& mRounding;
      bool mSameDayExits;
      Num mEntry, mRawTarget, mRawStop;
      ExitPriceRounding::Tick mTick;
      double mTarget = 0.0, mStop = 0.0;
    };
  } // namespace

  template <class Levels>
  void OutcomeTable::build(const PriceMatrix& prices, Levels& levels)
  {
    const std::size_t n = prices.size();
    if (n >= std::numeric_limits<std::uint32_t>::max())
      throw std::invalid_argument("OutcomeTable: too many bars");

    mOutcome.assign(n, static_cast<std::int8_t>(TradeOutcome::Unresolved));
    mExitKind.assign(n, static_cast<std::int8_t>(ExitKind::None));
    mExitBar.assign(n, static_cast<std::uint32_t>(n));
    mProfitUnits.assign(n, 0.0);

    const double* open = prices.fieldData(PriceField::Open);
    const double* high = prices.fieldData(PriceField::High);
    const double* low = prices.fieldData(PriceField::Low);
    const bool isLong = (mSide == Side::Long);
    const std::size_t holding = mRules.maxHoldingPeriod;

    auto resolve = [&](std::size_t t, std::size_t k, ExitKind kind, bool win, double units) {
      mOutcome[t] = static_cast<std::int8_t>(win ? TradeOutcome::Win : TradeOutcome::Loss);
      mExitKind[t] = static_cast<std::int8_t>(kind);
      mExitBar[t] = static_cast<std::uint32_t>(k);
      mProfitUnits[t] = units;
    };

    for (std::size_t t = 0; t + 1 < n; ++t)
      {
        levels.start(t);

        // Bars on which the stop and target are active: from the entry bar (same-day exits) or
        // the bar after it, to the last bar of the holding period or of the data.
        const std::size_t firstBar = t + (mRules.sameDayExits ? 1 : 2);
        const std::size_t lastBar = holding > 0 ? std::min(t + 1 + holding, n - 1) : n - 1;

        bool closed = false;
        for (std::size_t k = firstBar; k <= lastBar; ++k)
          {
            const auto [target, stop] = levels.at(t, k);
            const bool stopHit = isLong ? (low[k] <= stop) : (high[k] >= stop);
            const bool targetHit = isLong ? (high[k] >= target) : (low[k] <= target);

            // Stop is checked first: both on the same bar counts as a loss (rule 4).
            if (stopHit)
              {
                resolve(t, k, ExitKind::Stop, false, -1.0);
                closed = true;
                break;
              }
            if (targetHit)
              {
                resolve(t, k, ExitKind::Target, true, 1.0);
                closed = true;
                break;
              }
          }

        // Time exit at the open after the holding period, if that bar exists (rule 5).
        const std::size_t timeExitBar = t + 2 + holding;
        if (!closed && holding > 0 && timeExitBar < n)
          {
            const double entry = open[t + 1];
            const double exit = open[timeExitBar];
            // The sign of a double subtraction is exact, so "return > 0" is decided exactly as the
            // backtester decides it in decimal.
            const double returnPct = (isLong ? exit - entry : entry - exit) / entry * 100.0;
            const bool win = returnPct > 0.0;
            resolve(t, timeExitBar, ExitKind::Time, win, returnPct / (win ? mTargetPct : mStopPct));
          }
      }
  }

  OutcomeTable::OutcomeTable(const PriceMatrix& prices, Side side, double targetPct, double stopPct,
                             ExitRules rules)
    : mSide(side),
      mTargetPct(targetPct),
      mStopPct(stopPct),
      mRules(rules)
  {
    if (!(targetPct > 0.0) || !(stopPct > 0.0))
      throw std::invalid_argument("OutcomeTable: target and stop percentages must be positive");
    UnroundedLevels levels(prices.fieldData(PriceField::Open), side == Side::Long, targetPct, stopPct);
    build(prices, levels);
  }

  OutcomeTable::OutcomeTable(const PriceMatrix& prices, Side side, const num::DefaultNumber& targetPct,
                             const num::DefaultNumber& stopPct, const ExitPriceRounding& rounding,
                             ExitRules rules)
    : mSide(side),
      mTargetPct(num::to_double(targetPct)),
      mStopPct(num::to_double(stopPct)),
      mRules(rules)
  {
    using Num = num::DefaultNumber;
    if (!(targetPct > Num(0)) || !(stopPct > Num(0)))
      throw std::invalid_argument("OutcomeTable: target and stop percentages must be positive");
    RoundedLevels levels(prices, side, targetPct, stopPct, rounding, rules.sameDayExits);
    build(prices, levels);
  }
} // namespace mkc_palsearch
