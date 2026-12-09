#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "BiasCorrectedBootstrap.h"
#include "RngUtils.h"

/**
 * @file TradeRegimeMix.h
 * @brief The pieces of the meta-strategy's trade-level regime-mix gate (DESIGN.md 9.11).
 *
 * The gate labels each closed trade with the volatility regime of its entry date and, for each
 * regime mix, resamples trades within regimes in the mix's proportions. Trades stay whole: no
 * bar of one trade is joined to a bar of another.
 */

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      /// A regime the out-of-sample period visits needs at least this many trades, or the gate is
      /// skipped (DESIGN.md 9.11).
      inline constexpr std::size_t kMinTradesPerRegime = 10;

      /**
       * @brief The name of a volatility regime label (0 = low, 1 = mid, 2 = high).
       * @param label The regime label.
       * @return "low", "mid", "high", or "regime <label>" for any other label.
       */
      inline std::string regimeName(int label)
      {
        switch (label)
          {
          case 0: return "low";
          case 1: return "mid";
          case 2: return "high";
          default: return "regime " + std::to_string(label);
          }
      }

      /**
       * @brief Regime labels of trades, taken from their entry dates.
       *
       * Built by labelTradesByEntryDate(). It holds one label per trade and how many trades were
       * labeled from an exact date match or from the prior labeled bar.
       *
       * @param labels One regime label per trade, in the trades' order.
       * @param exactMatches Trades whose entry date had a label.
       * @param fallbackMatches Trades labeled with the closest prior (or first) labeled bar.
       */
      class TradeRegimeLabels
      {
      public:
        TradeRegimeLabels(std::vector<int> labels, std::size_t exactMatches, std::size_t fallbackMatches)
          : mLabels(std::move(labels)),
            mExactMatches(exactMatches),
            mFallbackMatches(fallbackMatches)
        {
        }

        /**
         * @brief The trades' regime labels.
         * @return One label per trade.
         */
        const std::vector<int>& getLabels() const { return mLabels; }

        /**
         * @brief The number of trades whose entry date had a label.
         * @return The count.
         */
        std::size_t getExactMatches() const { return mExactMatches; }

        /**
         * @brief The number of trades labeled from the prior (or first) labeled bar.
         * @return The count.
         */
        std::size_t getFallbackMatches() const { return mFallbackMatches; }

      private:
        std::vector<int> mLabels;
        std::size_t mExactMatches;
        std::size_t mFallbackMatches;
      };

      /**
       * @brief Labels each trade with the regime of its entry date.
       *
       * A trade whose entry date has no label takes the label of the closest prior labeled bar,
       * or of the first labeled bar if it entered before all of them.
       *
       * @param dateToLabel Regime label of each labeled bar.
       * @param entryDates The trades' entry dates, in the trades' order.
       * @return The labels and the match counts.
       * @throws std::invalid_argument if dateToLabel is empty.
       */
      inline TradeRegimeLabels
      labelTradesByEntryDate(const std::map<boost::posix_time::ptime, int>& dateToLabel,
                             const std::vector<boost::posix_time::ptime>& entryDates)
      {
        if (dateToLabel.empty())
          throw std::invalid_argument("labelTradesByEntryDate: no labeled bars");

        std::vector<int> labels;
        labels.reserve(entryDates.size());
        std::size_t exact = 0;
        std::size_t fallback = 0;
        for (const auto& entry : entryDates)
          {
            const auto it = dateToLabel.find(entry);
            if (it != dateToLabel.end())
              {
                labels.push_back(it->second);
                ++exact;
                continue;
              }
            auto prior = dateToLabel.lower_bound(entry);
            if (prior != dateToLabel.begin())
              --prior;
            labels.push_back(prior->second);
            ++fallback;
          }
        return TradeRegimeLabels(std::move(labels), exact, fallback);
      }

      /**
       * @brief Finds a regime the period visits that has too few trades for the gate.
       *
       * Thin regimes are not dropped, since dropping one removes the stress the mixes put on it:
       * the gate is skipped instead (DESIGN.md 9.11).
       *
       * @param tradeLabels The trades' regime labels.
       * @param periodLabels The labels of the period's bars; every label among them is a regime
       *                     the period visits.
       * @param minTrades The fewest trades a visited regime needs.
       * @return The skip reason naming the first thin regime, or nothing if every visited regime
       *         has enough trades.
       */
      inline std::optional<std::string>
      findThinRegime(const std::vector<int>& tradeLabels,
                     const std::vector<int>& periodLabels,
                     std::size_t minTrades)
      {
        std::map<int, std::size_t> counts;
        for (int label : periodLabels)
          counts.emplace(label, 0);
        for (int label : tradeLabels)
          ++counts[label];
        for (const auto& [label, count] : counts)
          {
            if (count < minTrades)
              return regimeName(label) + "-volatility regime has " + std::to_string(count)
                + " trades, fewer than " + std::to_string(minTrades);
          }
        return std::nullopt;
      }

      /**
       * @brief Splits n draws among regimes in proportion to a mix's weights.
       *
       * Weights are renormalized over the regimes that have trades; each such regime gets the
       * floor of its exact share, and the draws left over go to the largest remainders (the lower
       * regime first on ties). Regimes without trades get none.
       *
       * @param weights The mix's weight for each regime.
       * @param regimeSizes The number of trades in each regime (same length as weights).
       * @param n The total number of draws.
       * @return The number of draws for each regime; they sum to n when any regime with trades has
       *         a positive weight.
       * @throws std::invalid_argument if the two vectors differ in length.
       */
      inline std::vector<std::size_t>
      allocateRegimeQuotas(const std::vector<double>& weights,
                           const std::vector<std::size_t>& regimeSizes,
                           std::size_t n)
      {
        if (weights.size() != regimeSizes.size())
          throw std::invalid_argument("allocateRegimeQuotas: weights/regime sizes length mismatch");

        double total = 0.0;
        for (std::size_t s = 0; s < weights.size(); ++s)
          if (regimeSizes[s] > 0)
            total += weights[s];

        std::vector<std::size_t> quotas(weights.size(), 0);
        if (total <= 0.0)
          return quotas;

        std::vector<std::pair<double, std::size_t>> remainders;
        std::size_t used = 0;
        for (std::size_t s = 0; s < weights.size(); ++s)
          {
            if (regimeSizes[s] == 0 || weights[s] <= 0.0)
              continue;
            const double exact = weights[s] / total * static_cast<double>(n);
            quotas[s] = static_cast<std::size_t>(std::floor(exact));
            used += quotas[s];
            remainders.emplace_back(exact - std::floor(exact), s);
          }
        std::stable_sort(remainders.begin(), remainders.end(),
                         [](const auto& a, const auto& b) { return a.first > b.first; });
        for (std::size_t k = 0; used < n && !remainders.empty(); ++k, ++used)
          ++quotas[remainders[k % remainders.size()].second];
        return quotas;
      }

      /**
       * @brief Resamples trades within volatility regimes, in a mix's proportions.
       *
       * The resampling policy of the trade-level regime-mix gate, for BCaBootStrap. Each regime
       * gets its quota of the n draws (allocateRegimeQuotas) and draws them i.i.d. from its own
       * trades. The jackknife is the delete-one jackknife over all trades.
       *
       * @tparam T The trade type.
       * @tparam Rng The random number generator type.
       *
       * Constructor:
       * @param labels The regime label (0..S-1) of each trade, in the order of the sample the
       *               bootstrap is given.
       * @param weights The mix's weight for each of the S regimes.
       */
      template <class T, class Rng>
      class TradeRegimeResampler
      {
      public:
        TradeRegimeResampler(std::vector<int> labels, std::vector<double> weights)
          : mLabels(std::move(labels)),
            mWeights(std::move(weights))
        {
          for (int label : mLabels)
            if (label < 0 || static_cast<std::size_t>(label) >= mWeights.size())
              throw std::invalid_argument("TradeRegimeResampler: label outside the mix's regimes");
        }

        /**
         * @brief Draws n trades, each regime's quota from its own trades.
         * @param x The trades (one per label).
         * @param n The number of draws.
         * @param rng The random number generator.
         * @return The drawn trades, grouped by regime.
         * @throws std::invalid_argument if x and the labels differ in length.
         */
        std::vector<T> operator()(const std::vector<T>& x, std::size_t n, Rng& rng) const
        {
          if (x.size() != mLabels.size())
            throw std::invalid_argument("TradeRegimeResampler: trades/labels size mismatch");

          std::vector<std::vector<std::size_t>> pools(mWeights.size());
          for (std::size_t i = 0; i < x.size(); ++i)
            pools[static_cast<std::size_t>(mLabels[i])].push_back(i);

          std::vector<std::size_t> sizes;
          sizes.reserve(pools.size());
          for (const auto& pool : pools)
            sizes.push_back(pool.size());
          const auto quotas = allocateRegimeQuotas(mWeights, sizes, n);

          std::vector<T> y;
          y.reserve(n);
          for (std::size_t s = 0; s < pools.size(); ++s)
            for (std::size_t j = 0; j < quotas[s]; ++j)
              y.push_back(x[pools[s][mkc_timeseries::rng_utils::get_random_index(rng, pools[s].size())]]);
          return y;
        }

        /**
         * @brief In-place form of the resampling call.
         * @param x The trades.
         * @param y Output: the drawn trades.
         * @param n The number of draws.
         * @param rng The random number generator.
         * @throws std::invalid_argument if x and the labels differ in length.
         */
        void operator()(const std::vector<T>& x, std::vector<T>& y, std::size_t n, Rng& rng) const
        {
          y = (*this)(x, n, rng);
        }

        /**
         * @brief The block length: trades are drawn singly.
         * @return 1.
         */
        std::size_t getL() const { return 1; }

        /**
         * @brief The delete-one jackknife over all trades, for the BCa acceleration.
         * @param x The trades.
         * @param stat The statistic.
         * @return One value of the statistic per left-out trade.
         * @throws std::invalid_argument if x has fewer than 2 trades.
         */
        template <class StatFunc>
        auto jackknife(const std::vector<T>& x, const StatFunc& stat) const
        {
          return mkc_timeseries::IIDResampler<T, Rng>{}.jackknife(x, stat);
        }

      private:
        std::vector<int> mLabels;
        std::vector<double> mWeights;
      };
    }
  }
}
