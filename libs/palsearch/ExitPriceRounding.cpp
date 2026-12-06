// ExitPriceRounding.cpp

#include "ExitPriceRounding.h"

#include <stdexcept>

#include "BacktesterStrategy.h"
#include "PercentNumber.h"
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

  // StrategyBroker::computeExecutionTick, with the policy choices of the broker BacktesterStrategy
  // uses.
  ExitPriceRounding::Tick ExitPriceRounding::executionTick(const boost::gregorian::date& orderDate,
                                                           const Num& entry) const
  {
    using Rules = mkc_timeseries::BacktesterStrategy<Num>::BrokerTickRules;
    return Rules::compute<Num>(mAttributes, orderDate, entry);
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

  // StrategyBroker::roundToExecutionTick.
  Num ExitPriceRounding::round(const Num& price, const Tick& tick)
  {
    return num::Round2Tick(price, tick.tick, tick.tickDiv2);
  }
} // namespace mkc_palsearch
