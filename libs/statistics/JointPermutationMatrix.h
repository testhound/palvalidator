#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

#include "BackTester.h"
#include "DateRange.h"
#include "MonteCarloTestPolicy.h"
#include "PalStrategy.h"
#include "ParallelExecutors.h"
#include "ParallelFor.h"
#include "Portfolio.h"
#include "RandomMersenne.h"
#include "RngUtils.h"
#include "Security.h"
#include "StatUtils.h"
#include "SyntheticCache.h"
#include "SyntheticNullModel.h"
#include "TimeSeries.h"

namespace mkc_timeseries
{
  /// The tag after the master seed in a joint permutation's key ("JOINTPRM"): permutation j of a
  /// joint matrix is drawn from (master seed, kJointPermutationDomain, j), shared by every pattern.
  inline constexpr std::uint64_t kJointPermutationDomain = 0x4a4f494e5450524dull;

  /// The statistics a joint permutation matrix records for each backtest.
  enum class JointStatistic
  {
    kLogProfitFactor = 0,   ///< RegularizedLogProfitFactorPolicy's statistic (0 below its minimum)
    kTotalLogReturn = 1,    ///< TotalLogReturnPolicy's statistic
    kTradeTStatistic = 2,   ///< mean closed-trade log return / its standard error (NaN if undefined)
    kLogProfitFactorAnyTrades = 3   ///< the same log profit factor with no trade minimum (0 without bars)
  };

  /// The number of JointStatistic values.
  inline constexpr std::size_t kJointStatisticCount = 4;

  /**
   * @brief One backtest's bar returns and closed trades, kept so that its statistics can be
   *        computed again with a planted edge (romano-wolf-design-study.md, E2).
   *
   * The bar returns are those of BackTester::getAllHighResReturns(): the closed trades' bars in
   * order, then any open position's. The closed trades occupy the first bars; trade k ends before
   * index getClosedTradeEnds()[k]. Built once, then only read.
   *
   * @param barReturns The bar returns, as fractions.
   * @param closedTradeEnds The end index (exclusive) of each closed trade's bars.
   * @param trades BackTester::getNumTrades() for the backtest.
   */
  class JointBacktestDetail
  {
  public:
    /// An empty detail (no bars, no trades).
    JointBacktestDetail() : mTrades(0) {}

    /**
     * @brief Holds the detail.
     * @param barReturns The bar returns.
     * @param closedTradeEnds Each closed trade's end index.
     * @param trades The backtest's trade count.
     * @throws std::invalid_argument if the trade ends are not increasing or pass the bars.
     */
    JointBacktestDetail(std::vector<double> barReturns, std::vector<std::uint32_t> closedTradeEnds, std::uint32_t trades)
      : mBarReturns(std::move(barReturns)), mClosedTradeEnds(std::move(closedTradeEnds)), mTrades(trades)
    {
      std::uint32_t previous = 0;
      for (std::uint32_t end : mClosedTradeEnds)
        {
          if (end <= previous || end > mBarReturns.size())
            throw std::invalid_argument("JointBacktestDetail: closed trade ends must increase within the bars");
          previous = end;
        }
    }

    /**
     * @brief The bar returns.
     * @return Fractions, closed trades first.
     */
    const std::vector<double>& getBarReturns() const { return mBarReturns; }

    /**
     * @brief Each closed trade's end index (exclusive) in the bar returns.
     * @return The ends, increasing.
     */
    const std::vector<std::uint32_t>& getClosedTradeEnds() const { return mClosedTradeEnds; }

    /**
     * @brief The backtest's trade count (BackTester::getNumTrades()).
     * @return The count.
     */
    std::uint32_t getTrades() const { return mTrades; }

  private:
    std::vector<double> mBarReturns;
    std::vector<std::uint32_t> mClosedTradeEnds;
    std::uint32_t mTrades;
  };

  /**
   * @brief The statistics of one backtest, as the permutation policies compute them.
   *
   * Built once, then only read. compute() is the one place they are computed, from the bar
   * returns, so that a matrix cell and its planted-edge recomputation agree.
   *
   * @param logProfitFactor RegularizedLogProfitFactorPolicy's value.
   * @param totalLogReturn TotalLogReturnPolicy's value.
   * @param tradeTStatistic The closed trades' t statistic, or NaN if undefined.
   * @param logProfitFactorAnyTrades The log profit factor with no trade minimum.
   */
  template <class Decimal>
  class JointBacktestStatistics
  {
  public:
    /**
     * @brief Holds the statistics.
     * @param logProfitFactor The log profit factor.
     * @param totalLogReturn The total log return.
     * @param tradeTStatistic The trade t statistic.
     * @param logProfitFactorAnyTrades The log profit factor with no trade minimum.
     */
    JointBacktestStatistics(double logProfitFactor, double totalLogReturn, double tradeTStatistic,
                            double logProfitFactorAnyTrades)
      : mValues{logProfitFactor, totalLogReturn, tradeTStatistic, logProfitFactorAnyTrades}
    {
    }

    /**
     * @brief Computes the statistics of a backtest.
     *
     * The log profit factor and total log return are those of RegularizedLogProfitFactorPolicy
     * and TotalLogReturnPolicy on the bar returns (the log profit factor is 0 with fewer than 9
     * trades or 10 bars, as the policy returns). The t statistic is the closed trades' mean log
     * return divided by its standard error; NaN with fewer than 2 closed trades or no spread.
     *
     * With a shift, each closed trade's log return grows by shiftPerTrade, spread evenly over its
     * bars: each bar's return r becomes (1 + r) exp(shift / bars) - 1. Open positions' bars do not
     * change.
     * @param barReturns The bar returns, closed trades first.
     * @param closedTradeEnds Each closed trade's end index.
     * @param trades The backtest's trade count.
     * @param shiftPerTrade The planted log return per closed trade (0 for none).
     * @return The statistics.
     */
    static JointBacktestStatistics compute(const std::vector<Decimal>& barReturns,
                                           const std::vector<std::uint32_t>& closedTradeEnds, std::uint32_t trades,
                                           double shiftPerTrade = 0.0)
    {
      std::vector<Decimal> bars = barReturns;
      std::vector<double> tradeLogReturns;
      tradeLogReturns.reserve(closedTradeEnds.size());
      std::uint32_t start = 0;
      for (std::uint32_t end : closedTradeEnds)
        {
          const double perBar = shiftPerTrade / static_cast<double>(end - start);
          double logReturn = 0.0;
          for (std::uint32_t b = start; b < end; ++b)
            {
              if (shiftPerTrade != 0.0)
                bars[b] = Decimal((1.0 + num::to_double(bars[b])) * std::exp(perBar) - 1.0);
              logReturn += std::log(std::max(1.0 + num::to_double(bars[b]), StatUtils<Decimal>::DefaultRuinEps));
            }
          tradeLogReturns.push_back(logReturn);
          start = end;
        }

      const double anyTrades = bars.empty() ? 0.0
                                            : num::to_double(StatUtils<Decimal>::computeLogProfitFactorRobust_LogPF(
                                                  bars, StatUtils<Decimal>::DefaultRuinEps,
                                                  StatUtils<Decimal>::DefaultDenomFloor, 0.01));
      const bool aboveMinimum = trades >= RegularizedLogProfitFactorPolicy<Decimal>::getMinStrategyTrades() &&
                                bars.size() >= RegularizedLogProfitFactorPolicy<Decimal>::getMinBarSeriesSize();
      const double logProfitFactor = aboveMinimum ? anyTrades : 0.0;
      const double totalLogReturn = TotalLogReturnPolicy<Decimal>::totalLogReturn(bars);
      return JointBacktestStatistics(logProfitFactor, totalLogReturn, tStatistic(tradeLogReturns), anyTrades);
    }

    /**
     * @brief Computes the statistics of a kept detail, optionally with a planted edge.
     * @param detail The backtest's detail.
     * @param shiftPerTrade The planted log return per closed trade.
     * @return The statistics.
     */
    static JointBacktestStatistics compute(const JointBacktestDetail& detail, double shiftPerTrade = 0.0)
    {
      std::vector<Decimal> bars;
      bars.reserve(detail.getBarReturns().size());
      for (double r : detail.getBarReturns())
        bars.push_back(Decimal(r));
      return compute(bars, detail.getClosedTradeEnds(), detail.getTrades(), shiftPerTrade);
    }

    /**
     * @brief One statistic.
     * @param statistic Which.
     * @return Its value.
     */
    double get(JointStatistic statistic) const { return mValues[static_cast<std::size_t>(statistic)]; }

  private:
    static double tStatistic(const std::vector<double>& x)
    {
      if (x.size() < 2)
        return std::numeric_limits<double>::quiet_NaN();
      double mean = 0.0;
      for (double v : x)
        mean += v;
      mean /= static_cast<double>(x.size());
      double ss = 0.0;
      for (double v : x)
        ss += (v - mean) * (v - mean);
      const double sd = std::sqrt(ss / static_cast<double>(x.size() - 1));
      if (!(sd > 0.0))
        return std::numeric_limits<double>::quiet_NaN();
      return mean / (sd / std::sqrt(static_cast<double>(x.size())));
    }

    double mValues[kJointStatisticCount];
  };

  /**
   * @brief Every pattern scored on every one of the same synthetic markets: the matrix a
   *        family-wise (step-down) permutation test reads (romano-wolf-design-study.md).
   *
   * The security's series is first cut to the backtest range, as palvalidator's permutation test
   * does (FilterTimeSeries), so the null is built from the range's own bars. Column j > 0 (or
   * every column, without the real one) is one synthetic market, an N1 (by default) permutation
   * of the cut series drawn from (master seed, kJointPermutationDomain, j). Every pattern is
   * backtested on it over the range, so the columns carry the dependence between patterns. With
   * includeRealColumn, column 0 is the cut series itself. N1's draws depend only on the number of
   * bars, so securities cut to ranges with the same bars, given the same master seed, get the same
   * reordering in every column (a synchronized permutation across markets).
   *
   * Each cell records the backtest's trade count and its four statistics. For the first
   * detailColumns columns the bar returns and closed trades are also kept (for planted edges).
   * Columns are computed in parallel; the result does not depend on the number of threads.
   * Built once by the constructor, then only read.
   *
   * @tparam Decimal The numeric type.
   * @tparam NullModel The synthetic null model.
   * @tparam Executor The executor the columns are computed on.
   * @param strategies The patterns' strategies, each with its options; they are cloned.
   * @param security The security.
   * @param range The backtest range.
   * @param numPermutations The number of synthetic columns.
   * @param masterSeed The permutations' master seed.
   * @param includeRealColumn Whether column 0 is the real security.
   * @param detailColumns How many leading columns keep their bar detail.
   */
  template <class Decimal, SyntheticNullModel NullModel = SyntheticNullModel::N1_MaxDestruction,
            class Executor = concurrency::ThreadPoolExecutor<>>
  class JointPermutationMatrix
  {
  public:
    using StrategyPtr = std::shared_ptr<PalStrategy<Decimal>>;

    /**
     * @brief Backtests every pattern on every column.
     * @param strategies The strategies.
     * @param security The security.
     * @param range The backtest range.
     * @param numPermutations The synthetic columns.
     * @param masterSeed The master seed.
     * @param includeRealColumn Whether column 0 is the real security.
     * @param detailColumns The leading columns that keep their detail.
     * @throws std::invalid_argument without strategies, without columns, with fewer than two bars
     *         in the range, or with a trade count above 65,535.
     */
    JointPermutationMatrix(const std::vector<StrategyPtr>& strategies, std::shared_ptr<Security<Decimal>> security,
                           const DateRange& range, std::uint32_t numPermutations, std::uint64_t masterSeed,
                           bool includeRealColumn, std::uint32_t detailColumns = 0)
      : mPatterns(strategies.size()),
        mColumns(numPermutations + (includeRealColumn ? 1u : 0u)),
        mIncludesReal(includeRealColumn),
        mDetailColumns(std::min<std::uint32_t>(detailColumns, numPermutations + (includeRealColumn ? 1u : 0u)))
    {
      if (strategies.empty())
        throw std::invalid_argument("JointPermutationMatrix: no strategies");
      if (mColumns == 0)
        throw std::invalid_argument("JointPermutationMatrix: no columns");
      const auto cut = FilterTimeSeries<Decimal>(*security->getTimeSeries(), range);
      if (cut.getNumEntries() < 2)
        throw std::invalid_argument("JointPermutationMatrix: fewer than two bars in the range");
      const std::shared_ptr<Security<Decimal>> rangeSecurity =
          security->clone(std::make_shared<OHLCTimeSeries<Decimal>>(cut));
      const std::size_t cells = mPatterns * mColumns;
      mTrades.assign(cells, 0);
      for (auto& values : mStatistics)
        values.assign(cells, 0.0f);
      mDetails.resize(mPatterns * mDetailColumns);

      const rng_utils::CRNKey key(masterSeed, std::vector<std::uint64_t>{kJointPermutationDomain});
      const unsigned hardware = std::thread::hardware_concurrency();
      const std::uint32_t workers = std::min<std::uint32_t>(hardware ? hardware : 2u, mColumns);
      Executor executor{};
      std::vector<std::string> errors(workers);
      concurrency::parallel_for(workers, executor, [&](std::uint32_t worker) {
        try
          {
            SyntheticCache<Decimal, LogNLookupPolicy<Decimal>, NoRounding, NullModel> cache(rangeSecurity);
            auto portfolio = std::make_shared<Portfolio<Decimal>>("Joint permutation portfolio");
            portfolio->addSecurity(rangeSecurity);
            auto bt = BackTesterFactory<Decimal>::getBackTester(rangeSecurity->getTimeSeries()->getTimeFrame(), range);
            RandomMersenne rng;
            for (std::uint32_t column = worker; column < mColumns; column += workers)
              {
                if (mIncludesReal && column == 0)
                  portfolio->replaceSecurity(rangeSecurity);
                else
                  {
                    const std::uint32_t permutation = mIncludesReal ? column - 1 : column;
                    rng.seed_u64(key.make_seed_for(permutation));
                    portfolio->replaceSecurity(cache.shuffleAndRebuild(rng));
                  }
                for (std::size_t pattern = 0; pattern < mPatterns; ++pattern)
                  scoreCell(*strategies[pattern], portfolio, bt, pattern, column);
              }
          }
        catch (const std::exception& e)
          {
            errors[worker] = e.what();
          }
      });
      for (const auto& error : errors)
        if (!error.empty())
          throw std::runtime_error("JointPermutationMatrix: " + error);
    }

    /** @brief The number of patterns. @return K. */
    std::size_t getPatternCount() const { return mPatterns; }
    /** @brief The number of columns. @return C. */
    std::size_t getColumnCount() const { return mColumns; }
    /** @brief Whether column 0 is the real security. @return true if so. */
    bool includesRealColumn() const { return mIncludesReal; }
    /** @brief The number of leading columns with detail. @return The count. */
    std::size_t getDetailColumnCount() const { return mDetailColumns; }

    /**
     * @brief A cell's trade count.
     * @param pattern The pattern's index.
     * @param column The column.
     * @return BackTester::getNumTrades() for the backtest.
     */
    std::uint32_t getTrades(std::size_t pattern, std::size_t column) const
    {
      return mTrades[index(pattern, column)];
    }

    /**
     * @brief A cell's statistic.
     * @param pattern The pattern's index.
     * @param column The column.
     * @param statistic Which statistic.
     * @return Its value (single precision; the t statistic may be NaN).
     */
    double getStatistic(std::size_t pattern, std::size_t column, JointStatistic statistic) const
    {
      return mStatistics[static_cast<std::size_t>(statistic)][index(pattern, column)];
    }

    /**
     * @brief A cell's detail.
     * @param pattern The pattern's index.
     * @param column The column, below getDetailColumnCount().
     * @return The bar returns and closed trades.
     * @throws std::out_of_range for a column without detail.
     */
    const JointBacktestDetail& getDetail(std::size_t pattern, std::size_t column) const
    {
      if (column >= mDetailColumns)
        throw std::out_of_range("JointPermutationMatrix: no detail kept for this column");
      return mDetails[column * mPatterns + pattern];
    }

  private:
    std::size_t index(std::size_t pattern, std::size_t column) const { return column * mPatterns + pattern; }

    void scoreCell(const PalStrategy<Decimal>& strategy, const std::shared_ptr<Portfolio<Decimal>>& portfolio,
                   const std::shared_ptr<BackTester<Decimal>>& bt, std::size_t pattern, std::size_t column)
    {
      auto clone = strategy.clone_shallow(portfolio);
      bt->setSingleStrategy(clone);
      bt->backtest();
      const std::uint32_t trades = bt->getNumTrades();
      if (trades > std::numeric_limits<std::uint16_t>::max())
        throw std::invalid_argument("JointPermutationMatrix: more than 65,535 trades in one backtest");
      const std::vector<Decimal> bars = bt->getAllHighResReturns(clone.get());
      std::vector<std::uint32_t> closedTradeEnds;
      std::uint32_t end = 0;
      for (const auto& trade : clone->getStrategyBroker().getClosedPositionHistory().getTradeLevelReturns())
        {
          end += static_cast<std::uint32_t>(trade.getDuration());
          closedTradeEnds.push_back(end);
        }
      if (end > bars.size())
        throw std::logic_error("JointPermutationMatrix: the closed trades have more bars than the backtest");

      const auto statistics = JointBacktestStatistics<Decimal>::compute(bars, closedTradeEnds, trades);
      const std::size_t cell = index(pattern, column);
      mTrades[cell] = static_cast<std::uint16_t>(trades);
      for (std::size_t s = 0; s < kJointStatisticCount; ++s)
        mStatistics[s][cell] = static_cast<float>(statistics.get(static_cast<JointStatistic>(s)));
      if (column < mDetailColumns)
        {
          std::vector<double> barValues;
          barValues.reserve(bars.size());
          for (const auto& r : bars)
            barValues.push_back(num::to_double(r));
          mDetails[column * mPatterns + pattern] =
              JointBacktestDetail(std::move(barValues), std::move(closedTradeEnds), trades);
        }
    }

    std::size_t mPatterns;
    std::size_t mColumns;
    bool mIncludesReal;
    std::size_t mDetailColumns;
    std::vector<std::uint16_t> mTrades;
    std::vector<float> mStatistics[kJointStatisticCount];
    std::vector<JointBacktestDetail> mDetails;
  };
}
