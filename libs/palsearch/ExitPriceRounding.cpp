// ExitPriceRounding.cpp

#include "ExitPriceRounding.h"

#include <stdexcept>

#include "DecimalConstants.h"
#include "PercentNumber.h"
#include "PriceTickPolicies.h"
#include "ProfitTarget.h"
#include "SecurityAttributesFactory.h"
#include "StopLoss.h"

namespace mkc_palsearch
{
  using Num = ExitPriceRounding::Num;

  ExitPriceRounding::ExitPriceRounding(const std::string& symbol)
    : mSymbol(symbol)
  {
    auto& factory = mkc_timeseries::SecurityAttributesFactory<Num>::instance();
    auto it = factory.getSecurityAttributes(symbol);
    if (it == factory.endSecurityAttributes())
      throw std::invalid_argument("no security attributes (tick) for symbol '" + symbol + "'");
    mAttributes = it->second;
  }

  // StrategyBroker::computeExecutionTick, for the broker type BacktesterStrategy uses
  // (NysePre2001Fractions, Rule612SubPenny, prices split-adjusted).
  Num ExitPriceRounding::executionTick(const boost::gregorian::date& orderDate, const Num& entry) const
  {
    Num tick = mAttributes->getTick();
    if (mAttributes->isEquitySecurity())
      {
        tick = mkc_timeseries::NysePre2001Fractions<Num>::apply(orderDate, mAttributes, tick);
        tick = mkc_timeseries::Rule612SubPenny<Num, true>::apply(entry, mAttributes, tick);
      }
    return tick;
  }

  // StrategyBroker::Exit{Long,Short}AllUnitsAt{Limit,Stop}: the price from the percentage, before
  // rounding.
  Num ExitPriceRounding::unroundedTarget(Side side, const Num& entry, const Num& targetPercent)
  {
    const auto pct = mkc_timeseries::PercentNumber<Num>::createPercentNumber(targetPercent);
    return side == Side::Long ? mkc_timeseries::LongProfitTarget<Num>(entry, pct).getProfitTarget()
                              : mkc_timeseries::ShortProfitTarget<Num>(entry, pct).getProfitTarget();
  }

  Num ExitPriceRounding::unroundedStop(Side side, const Num& entry, const Num& stopPercent)
  {
    const auto pct = mkc_timeseries::PercentNumber<Num>::createPercentNumber(stopPercent);
    return side == Side::Long ? Num(mkc_timeseries::LongStopLoss<Num>(entry, pct).getStopLoss())
                              : Num(mkc_timeseries::ShortStopLoss<Num>(entry, pct).getStopLoss());
  }

  // StrategyBroker::roundToExecutionTick: tickDiv2 is the attributes' value when the tick was not
  // changed by a policy, otherwise tick / 2.
  Num ExitPriceRounding::round(const Num& price, const Num& tick) const
  {
    const Num tickDiv2 = (tick == mAttributes->getTick())
                           ? mAttributes->getTickDiv2()
                           : tick / mkc_timeseries::DecimalConstants<Num>::DecimalTwo;
    return num::Round2Tick(price, tick, tickDiv2);
  }
} // namespace mkc_palsearch
