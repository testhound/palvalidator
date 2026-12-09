// TradeCostModel.h - the trading cost of each fill, as a fraction of the fill price.
//
// A cost model gives the cost of one side of a trade: the entry, or the exit. The returns that
// carry costs (ClosedPositionHistory::getTradeLevelReturns, getHighResBarReturns and their
// BackTester wrappers) move the entry price and the exit price against the trade by that
// fraction, once per side.
//
// Two models:
//   - TickAtrCostModel (the default in palvalidator): one tick on entries and on time exits, none
//     on profit targets, and a fixed allowance on stops, by default 5% of the in-sample average
//     true range;
//   - FixedPerSideCostModel: the same fraction on every side, profit targets optionally exempt
//     (palvalidator's earlier 0.10% per side).

#pragma once

#include <cmath>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>

#include "DateRange.h"
#include "DecimalConstants.h"
#include "OrderType.h"
#include "TimeSeries.h"
#include "TradingPosition.h"
#include "number.h"

namespace mkc_timeseries
{
  /// How a position was closed, from its exit order.
  enum class TradeExitKind
  {
    kProfitTarget,   ///< SELL_AT_LIMIT, COVER_AT_LIMIT
    kStop,           ///< SELL_AT_STOP, COVER_AT_STOP
    kTime,           ///< MARKET_ON_OPEN_SELL, MARKET_ON_OPEN_COVER (maximum holding period)
    kOther           ///< any other exit order, or none recorded
  };

  /**
   * @brief Classifies an exit order type.
   * @param exitOrderType The order that closed the position.
   * @return The kind of exit.
   */
  inline TradeExitKind classifyExitOrder(OrderType exitOrderType)
  {
    switch (exitOrderType)
      {
      case OrderType::SELL_AT_LIMIT:
      case OrderType::COVER_AT_LIMIT:
        return TradeExitKind::kProfitTarget;
      case OrderType::SELL_AT_STOP:
      case OrderType::COVER_AT_STOP:
        return TradeExitKind::kStop;
      case OrderType::MARKET_ON_OPEN_SELL:
      case OrderType::MARKET_ON_OPEN_COVER:
        return TradeExitKind::kTime;
      default:
        return TradeExitKind::kOther;
      }
  }

  /**
   * @class TradeCostModel
   * @brief The cost of each side of a trade, as a fraction of its fill price.
   *
   * Subclasses say what one side costs (entryCost, exitCost). The model then gives the prices a
   * trade is valued at net of costs: a long pays more on entry and receives less on exit, a short
   * receives less on entry and pays more on exit. Cost models hold no state that changes; one
   * instance can be shared by every backtest of a run.
   *
   * @tparam Decimal The price type.
   */
  template <class Decimal> class TradeCostModel
  {
  public:
    virtual ~TradeCostModel() = default;

    /**
     * @brief The cost of the entry fill.
     * @param position The position, open or closed.
     * @return The cost as a fraction of the entry price, in [0, 1).
     */
    virtual Decimal entryCost(const TradingPosition<Decimal>& position) const = 0;

    /**
     * @brief The cost of the exit fill.
     * @param position A closed position.
     * @return The cost as a fraction of the exit price, in [0, 1).
     */
    virtual Decimal exitCost(const TradingPosition<Decimal>& position) const = 0;

    /**
     * @brief The model and its parameters in one line, for the reports.
     * @return For example "tick/ATR by exit type (tick 0.01, stop allowance 0.0752%)".
     */
    virtual std::string describe() const = 0;

    /**
     * @brief The entry price net of the entry cost.
     * @param position The position, open or closed.
     * @return entry × (1 + c) for a long, entry × (1 − c) for a short.
     */
    Decimal effectiveEntryPrice(const TradingPosition<Decimal>& position) const
    {
      const Decimal one = DecimalConstants<Decimal>::DecimalOne;
      const Decimal c = entryCost(position);
      const Decimal raw = position.getEntryPrice();
      return position.isShortPosition() ? raw * (one - c) : raw * (one + c);
    }

    /**
     * @brief The exit price net of the exit cost.
     * @param position A closed position.
     * @return exit × (1 − c) for a long, exit × (1 + c) for a short.
     */
    Decimal effectiveExitPrice(const TradingPosition<Decimal>& position) const
    {
      const Decimal one = DecimalConstants<Decimal>::DecimalOne;
      const Decimal c = exitCost(position);
      const Decimal raw = position.getExitPrice();
      return position.isShortPosition() ? raw * (one + c) : raw * (one - c);
    }

    /**
     * @brief The cost of both sides of a closed trade.
     * @param position A closed position.
     * @return entryCost + exitCost, a fraction.
     */
    Decimal roundTripCost(const TradingPosition<Decimal>& position) const
    {
      return entryCost(position) + exitCost(position);
    }
  };

  /**
   * @class FixedPerSideCostModel
   * @brief The same cost on every side of every trade (palvalidator's earlier model, 0.10%).
   *
   * Profit-target exits can be exempt: a limit order is filled at its price when the market
   * comes to it, with no spread paid.
   *
   * @tparam Decimal The price type.
   */
  template <class Decimal> class FixedPerSideCostModel : public TradeCostModel<Decimal>
  {
  public:
    /**
     * @brief Creates the model.
     * @param costPerSide The cost of one side, a fraction (0.001 = 0.10%).
     * @param exemptProfitTargets Whether profit-target (limit) exits cost nothing.
     * @throws std::domain_error if costPerSide is not in [0, 1).
     */
    explicit FixedPerSideCostModel(const Decimal& costPerSide, bool exemptProfitTargets = true)
      : mCostPerSide(costPerSide),
        mExemptProfitTargets(exemptProfitTargets)
    {
      if (costPerSide < DecimalConstants<Decimal>::DecimalZero || costPerSide >= DecimalConstants<Decimal>::DecimalOne)
        throw std::domain_error("FixedPerSideCostModel: costPerSide must be in [0, 1).");
    }

    /**
     * @brief The entry cost: the fixed fraction.
     * @param position Not used.
     * @return The cost per side.
     */
    Decimal entryCost(const TradingPosition<Decimal>&) const override
    {
      return mCostPerSide;
    }

    /**
     * @brief The exit cost: the fixed fraction, or nothing for an exempt profit target.
     * @param position A closed position.
     * @return The cost per side, or zero.
     */
    Decimal exitCost(const TradingPosition<Decimal>& position) const override
    {
      if (mExemptProfitTargets && classifyExitOrder(position.getExitOrderType()) == TradeExitKind::kProfitTarget)
        return DecimalConstants<Decimal>::DecimalZero;
      return mCostPerSide;
    }

    /**
     * @brief Describes the model.
     * @return For example "fixed 0.1% per side (profit targets exempt)".
     */
    std::string describe() const override
    {
      std::ostringstream os;
      os << "fixed " << num::to_double(mCostPerSide) * 100.0 << "% per side"
         << (mExemptProfitTargets ? " (profit targets exempt)" : "");
      return os.str();
    }

    /**
     * @brief The cost of one side.
     * @return The fraction given to the constructor.
     */
    const Decimal& getCostPerSide() const
    {
      return mCostPerSide;
    }

  private:
    Decimal mCostPerSide;
    bool mExemptProfitTargets;
  };

  /**
   * @class TickAtrCostModel
   * @brief Costs by exit type: one tick on entries and time exits, none on profit targets, and a
   *        fixed allowance on stops.
   *
   * Entries and time exits are market orders at the open: they pay one tick, as a fraction of
   * their fill price. A profit target is a limit order filled at its price, and pays nothing. A
   * stop is filled at its price or at a gapped open (TradingOrderManager), and pays the stop
   * allowance: by default 5% of the in-sample average true range, for the slippage of a stop in a
   * moving market.
   *
   * @tparam Decimal The price type.
   */
  template <class Decimal> class TickAtrCostModel : public TradeCostModel<Decimal>
  {
  public:
    /// The default stop allowance, as a fraction of the in-sample average true range.
    static constexpr double kDefaultStopAllowanceAtrFraction = 0.05;

    /**
     * @brief Creates the model.
     * @param tick The security's tick, in price units (0.01).
     * @param stopAllowance The cost of a stop exit, a fraction of the fill price.
     * @throws std::domain_error if tick is not positive or stopAllowance is not in [0, 1).
     */
    TickAtrCostModel(const Decimal& tick, const Decimal& stopAllowance)
      : mTick(tick),
        mStopAllowance(stopAllowance)
    {
      if (tick <= DecimalConstants<Decimal>::DecimalZero)
        throw std::domain_error("TickAtrCostModel: tick must be positive.");
      if (stopAllowance < DecimalConstants<Decimal>::DecimalZero ||
          stopAllowance >= DecimalConstants<Decimal>::DecimalOne)
        throw std::domain_error("TickAtrCostModel: stopAllowance must be in [0, 1).");
    }

    /**
     * @brief The model with the default stop allowance, estimated from the in-sample bars.
     * @param series The security's prices.
     * @param inSample The in-sample dates.
     * @param tick The security's tick.
     * @return The model with stop allowance kDefaultStopAllowanceAtrFraction × the in-sample
     *         average true range (averageTrueRangeFraction).
     * @throws std::domain_error if the in-sample range has fewer than two bars.
     */
    template <class LookupPolicy>
    static TickAtrCostModel fromInSample(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
                                         const DateRange& inSample, const Decimal& tick)
    {
      const double atr = averageTrueRangeFraction(series, inSample);
      return TickAtrCostModel(tick, Decimal(kDefaultStopAllowanceAtrFraction * atr));
    }

    /**
     * @brief The average true range as a fraction of the previous close, over a date range.
     *
     * For every bar in the range after its first: TR = max(high, previous close) − min(low,
     * previous close), divided by the previous close. The mean of these.
     *
     * @param series The security's prices.
     * @param range The dates.
     * @return The mean of TR / previous close (0.015 = 1.5%).
     * @throws std::domain_error if the range has fewer than two bars.
     */
    template <class LookupPolicy>
    static double averageTrueRangeFraction(const OHLCTimeSeries<Decimal, LookupPolicy>& series,
                                           const DateRange& range)
    {
      double sum = 0.0;
      std::size_t count = 0;
      bool havePrevious = false;
      double previousClose = 0.0;
      for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it)
        {
          const auto when = it->getDateTime();
          if (when < range.getFirstDateTime() || when > range.getLastDateTime())
            {
              havePrevious = false;
              continue;
            }
          const double high = num::to_double(it->getHighValue());
          const double low = num::to_double(it->getLowValue());
          const double close = num::to_double(it->getCloseValue());
          if (havePrevious && previousClose > 0.0)
            {
              sum += (std::max(high, previousClose) - std::min(low, previousClose)) / previousClose;
              ++count;
            }
          previousClose = close;
          havePrevious = true;
        }
      if (count == 0)
        throw std::domain_error("TickAtrCostModel: the in-sample range needs at least two bars.");
      return sum / static_cast<double>(count);
    }

    /**
     * @brief The entry cost: one tick as a fraction of the entry price.
     * @param position The position.
     * @return tick / entry price.
     */
    Decimal entryCost(const TradingPosition<Decimal>& position) const override
    {
      return tickFraction(position.getEntryPrice());
    }

    /**
     * @brief The exit cost by exit type: none for a profit target, the stop allowance for a stop,
     *        one tick (as a fraction of the exit price) otherwise.
     * @param position A closed position.
     * @return The cost of the exit.
     */
    Decimal exitCost(const TradingPosition<Decimal>& position) const override
    {
      switch (classifyExitOrder(position.getExitOrderType()))
        {
        case TradeExitKind::kProfitTarget:
          return DecimalConstants<Decimal>::DecimalZero;
        case TradeExitKind::kStop:
          return mStopAllowance;
        default:
          return tickFraction(position.getExitPrice());
        }
    }

    /**
     * @brief Describes the model.
     * @return For example "tick/ATR by exit type (tick 0.01 on entries and time exits, none on
     *         profit targets, stop allowance 0.0752%)".
     */
    std::string describe() const override
    {
      std::ostringstream os;
      os << "tick/ATR by exit type (tick " << mTick << " on entries and time exits, none on profit targets, "
         << "stop allowance " << num::to_double(mStopAllowance) * 100.0 << "%)";
      return os.str();
    }

    /**
     * @brief The tick.
     * @return The tick given to the constructor.
     */
    const Decimal& getTick() const
    {
      return mTick;
    }

    /**
     * @brief The cost of a stop exit.
     * @return The stop allowance, a fraction of the fill price.
     */
    const Decimal& getStopAllowance() const
    {
      return mStopAllowance;
    }

  private:
    Decimal tickFraction(const Decimal& price) const
    {
      if (price <= DecimalConstants<Decimal>::DecimalZero)
        throw std::domain_error("TickAtrCostModel: fill price must be positive.");
      return mTick / price;
    }

    Decimal mTick;
    Decimal mStopAllowance;
  };
}
