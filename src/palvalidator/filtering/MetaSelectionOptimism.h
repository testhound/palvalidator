#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iomanip>
#include <limits>
#include <numeric>
#include <ostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/io/ios_state.hpp>

#include "RngUtils.h"

/**
 * @file MetaSelectionOptimism.h
 * @brief How much the final selection stage flatters the level-0 meta-strategy (DESIGN.md 9.12).
 *
 * The estimate is reported, not gated on. The candidates are the permutation survivors; the
 * final stage selected some of them on the out-of-sample data. Each replicate resamples the
 * out-of-sample period in calendar blocks (each candidate keeps its whole trades that enter in a
 * drawn block), selects the same number of candidates with a fixed statistic, merges them into a
 * level-0 meta-strategy, and takes that meta's annualized geometric mean on the replicate minus
 * the same meta's on the original data. The mean over replicates is the bootstrap estimate of
 * the optimism. Since the permutation stage's own selection is not repeated, it is a lower limit
 * on the selection bias.
 */

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      /// Replicates of the optimism estimate.
      inline constexpr std::size_t kOptimismReplicates = 500;
      /// Months in one calendar block.
      inline constexpr unsigned int kOptimismBlockMonths = 3;
      /// The fewest trades a candidate needs to be selectable.
      inline constexpr std::size_t kOptimismMinTrades = 5;
      /// One-sided 95% normal quantile of the selection statistic's lower bound.
      inline constexpr double kOptimismZ = 1.6448536269514722;

      /**
       * @brief One closed out-of-sample trade of a candidate strategy.
       *
       * @param candidate The candidate's position in the candidate list (its pattern order).
       * @param isLong Whether the trade is long.
       * @param entryDay Entry date as a day number (boost::gregorian::date::day_number()).
       * @param exitDay Exit date as a day number.
       * @param sumLog Sum of log(1 + r) over the trade's position-bars, net of costs.
       */
      class CandidateTrade
      {
      public:
        CandidateTrade(std::size_t candidate, bool isLong, long entryDay, long exitDay, double sumLog)
          : mCandidate(candidate), mIsLong(isLong), mEntryDay(entryDay), mExitDay(exitDay), mSumLog(sumLog)
        {
        }

        /// @brief The candidate's position in the candidate list. @return The index.
        std::size_t getCandidate() const { return mCandidate; }
        /// @brief Whether the trade is long. @return true for a long trade.
        bool isLong() const { return mIsLong; }
        /// @brief Entry date. @return Day number.
        long getEntryDay() const { return mEntryDay; }
        /// @brief Exit date. @return Day number.
        long getExitDay() const { return mExitDay; }
        /// @brief Log growth of the trade, net of costs. @return Sum of log(1 + r).
        double getSumLog() const { return mSumLog; }

        /**
         * @brief The same trade moved in time (a calendar block placed elsewhere).
         * @param days Days to add to the entry and exit dates.
         * @return The shifted trade.
         */
        CandidateTrade shifted(long days) const
        {
          return CandidateTrade(mCandidate, mIsLong, mEntryDay + days, mExitDay + days, mSumLog);
        }

      private:
        std::size_t mCandidate;
        bool mIsLong;
        long mEntryDay;
        long mExitDay;
        double mSumLog;
      };

      /**
       * @brief The selection statistic of each candidate: the 95% normal-approximation lower bound
       *        of its mean log trade return.
       *
       * A candidate with fewer than kOptimismMinTrades trades, or a profit factor not above 1,
       * scores -infinity and is never selected.
       *
       * @param trades Trades of all candidates.
       * @param numCandidates Number of candidates.
       * @return One score per candidate.
       * @throws std::invalid_argument if a trade names a candidate outside the list.
       */
      inline std::vector<double> selectionScores(const std::vector<CandidateTrade>& trades,
                                                 std::size_t numCandidates)
      {
        std::vector<double> n(numCandidates, 0.0), sum(numCandidates, 0.0), sumSq(numCandidates, 0.0);
        std::vector<double> gains(numCandidates, 0.0), losses(numCandidates, 0.0);
        for (const auto& t : trades)
          {
            const std::size_t c = t.getCandidate();
            if (c >= numCandidates)
              throw std::invalid_argument("selectionScores: trade of an unknown candidate");
            const double x = t.getSumLog();
            n[c] += 1.0;
            sum[c] += x;
            sumSq[c] += x * x;
            const double r = std::expm1(x);
            if (r > 0.0)
              gains[c] += r;
            else
              losses[c] -= r;
          }

        std::vector<double> scores(numCandidates, -std::numeric_limits<double>::infinity());
        for (std::size_t c = 0; c < numCandidates; ++c)
          {
            const bool profitable = losses[c] > 0.0 ? gains[c] / losses[c] > 1.0 : gains[c] > 0.0;
            if (n[c] < static_cast<double>(kOptimismMinTrades) || !profitable)
              continue;
            const double mean = sum[c] / n[c];
            const double var = std::max(0.0, (sumSq[c] - n[c] * mean * mean) / (n[c] - 1.0));
            scores[c] = mean - kOptimismZ * std::sqrt(var / n[c]);
          }
        return scores;
      }

      /**
       * @brief Selects the k highest-scoring candidates (lower position first on ties).
       * @param scores One score per candidate; -infinity is never selected.
       * @param k How many to select.
       * @return A flag per candidate; fewer than k are set when fewer are selectable.
       */
      inline std::vector<bool> selectTopK(const std::vector<double>& scores, std::size_t k)
      {
        std::vector<std::size_t> order(scores.size());
        std::iota(order.begin(), order.end(), std::size_t{0});
        std::stable_sort(order.begin(), order.end(),
                         [&](std::size_t a, std::size_t b) { return scores[a] > scores[b]; });
        std::vector<bool> selected(scores.size(), false);
        for (std::size_t i = 0; i < order.size() && i < k; ++i)
          if (std::isfinite(scores[order[i]]))
            selected[order[i]] = true;
        return selected;
      }

      /**
       * @brief The level-0 meta-strategy of the selected candidates: one position at a time.
       *
       * Trades are taken in entry order, the lower candidate first on the same day (the meta's
       * first pattern wins). The meta is flat from the day after an exit; on a day when a
       * selected long and a selected short both enter, the meta stands aside.
       *
       * @param trades Trades of all candidates.
       * @param selected A flag per candidate.
       * @return Positions in trades of the meta's trades, in entry order.
       */
      inline std::vector<std::size_t> mergeLevelZero(const std::vector<CandidateTrade>& trades,
                                                     const std::vector<bool>& selected)
      {
        std::vector<std::size_t> idx;
        for (std::size_t i = 0; i < trades.size(); ++i)
          {
            const std::size_t c = trades[i].getCandidate();
            if (c < selected.size() && selected[c])
              idx.push_back(i);
          }
        std::stable_sort(idx.begin(), idx.end(), [&](std::size_t a, std::size_t b) {
          if (trades[a].getEntryDay() != trades[b].getEntryDay())
            return trades[a].getEntryDay() < trades[b].getEntryDay();
          return trades[a].getCandidate() < trades[b].getCandidate();
        });

        std::vector<std::size_t> meta;
        long lastExit = std::numeric_limits<long>::min();
        std::size_t i = 0;
        while (i < idx.size())
          {
            const long day = trades[idx[i]].getEntryDay();
            std::size_t j = i;
            bool anyLong = false, anyShort = false;
            while (j < idx.size() && trades[idx[j]].getEntryDay() == day)
              {
                (trades[idx[j]].isLong() ? anyLong : anyShort) = true;
                ++j;
              }
            if (day > lastExit && !(anyLong && anyShort))
              {
                meta.push_back(idx[i]);
                lastExit = trades[idx[i]].getExitDay();
              }
            i = j;
          }
        return meta;
      }

      /**
       * @brief Annualized geometric mean of trades' total log growth over a period.
       * @param sumLog Total log growth.
       * @param years Length of the period.
       * @return exp(sumLog / years) - 1.
       * @throws std::invalid_argument if years is not positive.
       */
      inline double annualizedGeoMean(double sumLog, double years)
      {
        if (!(years > 0.0))
          throw std::invalid_argument("annualizedGeoMean: years must be positive");
        return std::expm1(sumLog / years);
      }

      /**
       * @brief Annualized geometric mean of a set of trades.
       * @param trades The trades.
       * @param positions Positions in trades to include.
       * @param years Length of the period.
       * @return exp(sum of their log growth / years) - 1.
       */
      inline double annualizedGeoMean(const std::vector<CandidateTrade>& trades,
                                      const std::vector<std::size_t>& positions, double years)
      {
        double sumLog = 0.0;
        for (std::size_t p : positions)
          sumLog += trades[p].getSumLog();
        return annualizedGeoMean(sumLog, years);
      }

      /**
       * @brief The out-of-sample period cut into consecutive calendar blocks.
       *
       * Blocks start on the first day of every monthsPerBlock-th month counted from the first
       * date's month; the first block starts on the first date and the last ends on the last date.
       *
       * @param first First date of the period.
       * @param last Last date of the period.
       * @param monthsPerBlock Months in one block.
       * @throws std::invalid_argument if last is before first or monthsPerBlock is 0.
       */
      class CalendarBlocks
      {
      public:
        CalendarBlocks(const boost::gregorian::date& first, const boost::gregorian::date& last,
                       unsigned int monthsPerBlock)
        {
          if (last < first || monthsPerBlock == 0)
            throw std::invalid_argument("CalendarBlocks: empty period or zero block length");
          boost::gregorian::date start(first.year(), first.month(), 1);
          while (start <= last)
            {
              mStarts.push_back(std::max(start, first).day_number());
              start += boost::gregorian::months(monthsPerBlock);
            }
          for (std::size_t k = 0; k < mStarts.size(); ++k)
            mEnds.push_back(k + 1 < mStarts.size() ? mStarts[k + 1] - 1 : last.day_number());
        }

        /// @brief Number of blocks. @return The count.
        std::size_t size() const { return mStarts.size(); }
        /// @brief First day of a block. @param k Block. @return Day number.
        long getStart(std::size_t k) const { return mStarts.at(k); }
        /// @brief Last day of a block. @param k Block. @return Day number.
        long getEnd(std::size_t k) const { return mEnds.at(k); }

        /**
         * @brief The block a day falls in.
         * @param day Day number.
         * @return The block, or size() if the day is outside the period.
         */
        std::size_t blockOf(long day) const
        {
          if (mStarts.empty() || day < mStarts.front() || day > mEnds.back())
            return mStarts.size();
          const auto it = std::upper_bound(mStarts.begin(), mStarts.end(), day);
          return static_cast<std::size_t>(it - mStarts.begin()) - 1;
        }

      private:
        std::vector<long> mStarts;
        std::vector<long> mEnds;
      };

      /**
       * @brief The distribution of the optimism over the replicates.
       *
       * Built by SelectionOptimismEstimator::estimate().
       *
       * @param optimism One optimism per replicate (decimal, e.g. 0.12 = 12 points).
       */
      class OptimismDistribution
      {
      public:
        explicit OptimismDistribution(std::vector<double> optimism)
          : mOptimism(std::move(optimism))
        {
          if (mOptimism.empty())
            throw std::invalid_argument("OptimismDistribution: no replicates");
          std::sort(mOptimism.begin(), mOptimism.end());
        }

        /// @brief Number of replicates. @return The count.
        std::size_t getReplicates() const { return mOptimism.size(); }

        /// @brief Mean optimism, the bootstrap estimate. @return Decimal.
        double getMean() const
        {
          return std::accumulate(mOptimism.begin(), mOptimism.end(), 0.0) / static_cast<double>(mOptimism.size());
        }

        /// @brief Sample standard deviation over replicates. @return Decimal; 0 for one replicate.
        double getStdDev() const
        {
          if (mOptimism.size() < 2)
            return 0.0;
          const double m = getMean();
          double ss = 0.0;
          for (double x : mOptimism)
            ss += (x - m) * (x - m);
          return std::sqrt(ss / static_cast<double>(mOptimism.size() - 1));
        }

        /**
         * @brief A quantile of the optimism (Hyndman-Fan type 7).
         * @param p Probability in [0, 1].
         * @return Decimal.
         */
        double getQuantile(double p) const
        {
          const double h = (static_cast<double>(mOptimism.size()) - 1.0) * std::clamp(p, 0.0, 1.0);
          const std::size_t lo = static_cast<std::size_t>(std::floor(h));
          const std::size_t hi = std::min(lo + 1, mOptimism.size() - 1);
          return mOptimism[lo] + (h - static_cast<double>(lo)) * (mOptimism[hi] - mOptimism[lo]);
        }

      private:
        std::vector<double> mOptimism;
      };

      /**
       * @brief The bootstrap estimate of the final selection stage's optimism.
       *
       * Each replicate draws as many calendar blocks as the period has, with replacement, and
       * lays them end to end; each candidate keeps its trades that enter in a drawn block, moved
       * with the block (a trade stays whole and concurrent trades stay together). The replicate
       * selects the k candidates with the highest selectionScores(), merges them
       * (mergeLevelZero) and takes that meta's annualized geometric mean minus the same meta's on
       * the original trades.
       *
       * @tparam Rng Random number generator (one engine, used sequentially).
       *
       * Constructor:
       * @param numReplicates Replicates.
       * @param monthsPerBlock Months in one calendar block.
       * @throws std::invalid_argument if either is 0.
       */
      template <class Rng>
      class SelectionOptimismEstimator
      {
      public:
        SelectionOptimismEstimator(std::size_t numReplicates, unsigned int monthsPerBlock)
          : mNumReplicates(numReplicates), mMonthsPerBlock(monthsPerBlock)
        {
          if (numReplicates == 0 || monthsPerBlock == 0)
            throw std::invalid_argument("SelectionOptimismEstimator: zero replicates or block length");
        }

        /**
         * @brief Estimates the optimism.
         * @param trades Out-of-sample trades of every candidate.
         * @param numCandidates Number of candidates.
         * @param k Candidates each replicate selects (the real selection's count).
         * @param first First date of the out-of-sample period.
         * @param last Last date of the out-of-sample period.
         * @param years Length of the period in years (the annualization).
         * @param rng Random number generator.
         * @return The optimism of each replicate.
         * @throws std::invalid_argument if years is not positive or the period is empty.
         */
        OptimismDistribution estimate(const std::vector<CandidateTrade>& trades, std::size_t numCandidates,
                                      std::size_t k, const boost::gregorian::date& first,
                                      const boost::gregorian::date& last, double years, Rng& rng) const
        {
          const CalendarBlocks blocks(first, last, mMonthsPerBlock);
          const std::size_t K = blocks.size();
          std::vector<std::vector<std::size_t>> members(K);
          for (std::size_t i = 0; i < trades.size(); ++i)
            {
              const std::size_t b = blocks.blockOf(trades[i].getEntryDay());
              if (b < K)
                members[b].push_back(i);
            }

          std::vector<double> optimism;
          optimism.reserve(mNumReplicates);
          std::vector<CandidateTrade> replicate;
          for (std::size_t r = 0; r < mNumReplicates; ++r)
            {
              replicate.clear();
              long slotStart = blocks.getStart(0);
              for (std::size_t slot = 0; slot < K; ++slot)
                {
                  const std::size_t b = mkc_timeseries::rng_utils::get_random_index(rng, K);
                  const long shift = slotStart - blocks.getStart(b);
                  for (std::size_t i : members[b])
                    replicate.push_back(trades[i].shifted(shift));
                  slotStart += blocks.getEnd(b) - blocks.getStart(b) + 1;
                }

              const auto selected = selectTopK(selectionScores(replicate, numCandidates), k);
              const double onReplicate = annualizedGeoMean(replicate, mergeLevelZero(replicate, selected), years);
              const double onOriginal = annualizedGeoMean(trades, mergeLevelZero(trades, selected), years);
              optimism.push_back(onReplicate - onOriginal);
            }
          return OptimismDistribution(std::move(optimism));
        }

      private:
        std::size_t mNumReplicates;
        unsigned int mMonthsPerBlock;
      };

      /**
       * @brief The reported selection-optimism figure of a meta-strategy analysis.
       *
       * Either an estimate next to the level-0 bound and hurdle, or why there is none.
       *
       * @param distribution The optimism over the replicates.
       * @param numCandidates Candidates (permutation survivors).
       * @param numTrades Their out-of-sample trades.
       * @param numSelected Candidates each replicate selected (the accepted count).
       * @param monthsPerBlock Months in one calendar block.
       * @param levelZeroBound The level-0 annualized lower bound (decimal).
       * @param hurdle The larger of level 0's base and stress hurdles (decimal).
       */
      class SelectionOptimism
      {
      public:
        SelectionOptimism(OptimismDistribution distribution, std::size_t numCandidates, std::size_t numTrades,
                          std::size_t numSelected, unsigned int monthsPerBlock,
                          double levelZeroBound, double hurdle)
          : SelectionOptimism(std::move(distribution), numCandidates, numTrades, numSelected, monthsPerBlock,
                              levelZeroBound, hurdle, std::string())
        {
        }

        /**
         * @brief No estimate, and why.
         * @param reason The reason.
         * @return An object for which isSkipped() is true.
         */
        static SelectionOptimism skipped(std::string reason)
        {
          return SelectionOptimism(OptimismDistribution(std::vector<double>{0.0}), 0, 0, 0, 0, 0.0, 0.0,
                                   std::move(reason));
        }

        /// @brief Whether there is no estimate. @return true when skipped.
        bool isSkipped() const { return !mSkipReason.empty(); }
        /// @brief Why there is no estimate. @return The reason; empty otherwise.
        const std::string& getSkipReason() const { return mSkipReason; }
        /// @brief The optimism over the replicates. @return The distribution.
        const OptimismDistribution& getDistribution() const { return mDistribution; }
        /// @brief Candidates. @return The count.
        std::size_t getNumCandidates() const { return mNumCandidates; }
        /// @brief The candidates' out-of-sample trades. @return The count.
        std::size_t getNumTrades() const { return mNumTrades; }
        /// @brief Candidates selected per replicate. @return The count.
        std::size_t getNumSelected() const { return mNumSelected; }
        /// @brief Months per block. @return The count.
        unsigned int getMonthsPerBlock() const { return mMonthsPerBlock; }
        /// @brief The level-0 annualized lower bound. @return Decimal.
        double getLevelZeroBound() const { return mLevelZeroBound; }
        /// @brief The hurdle it is compared with. @return Decimal.
        double getHurdle() const { return mHurdle; }
        /// @brief The level-0 bound minus the mean optimism. @return Decimal.
        double getCorrectedBound() const { return mLevelZeroBound - mDistribution.getMean(); }

      private:
        SelectionOptimism(OptimismDistribution distribution, std::size_t numCandidates, std::size_t numTrades,
                          std::size_t numSelected, unsigned int monthsPerBlock,
                          double levelZeroBound, double hurdle, std::string skipReason)
          : mDistribution(std::move(distribution)),
            mNumCandidates(numCandidates),
            mNumTrades(numTrades),
            mNumSelected(numSelected),
            mMonthsPerBlock(monthsPerBlock),
            mLevelZeroBound(levelZeroBound),
            mHurdle(hurdle),
            mSkipReason(std::move(skipReason))
        {
        }

        OptimismDistribution mDistribution;
        std::size_t mNumCandidates;
        std::size_t mNumTrades;
        std::size_t mNumSelected;
        unsigned int mMonthsPerBlock;
        double mLevelZeroBound;
        double mHurdle;
        std::string mSkipReason;
      };

      /**
       * @brief Writes the selection-optimism figure (run log and meta-strategy report).
       * @param s The figure.
       * @param os The stream; its formatting is restored.
       * @param indent Prefix of each line.
       */
      inline void writeSelectionOptimism(const SelectionOptimism& s, std::ostream& os, const char* indent)
      {
        const boost::io::ios_all_saver guard(os);
        os << indent << "Selection optimism (reported, not a gate; a lower limit on the selection bias, "
           << "excluding the permutation stage):\n";
        if (s.isSkipped())
          {
            os << indent << "  Not estimated: " << s.getSkipReason() << "\n";
            return;
          }
        const auto& d = s.getDistribution();
        os << std::fixed << std::setprecision(2);
        os << indent << "  Candidates: " << s.getNumCandidates() << " permutation survivors (" << s.getNumTrades()
           << " out-of-sample trades); each replicate selects "
           << s.getNumSelected() << " (the accepted count) by the 95% normal lower bound of the mean log trade "
           << "return (at least " << kOptimismMinTrades << " trades, PF > 1)\n";
        os << indent << "  Resampling: " << s.getMonthsPerBlock() << "-month calendar blocks, " << d.getReplicates()
           << " replicates; level-0 merge (flat from the day after an exit, both sides skipped)\n";
        os << indent << "  Optimism of the level-0 annualized geometric mean: " << 100.0 * d.getMean()
           << " pts (sd " << 100.0 * d.getStdDev() << "; 5%/50%/95%: " << 100.0 * d.getQuantile(0.05) << " / "
           << 100.0 * d.getQuantile(0.50) << " / " << 100.0 * d.getQuantile(0.95) << ")\n";
        os << indent << "  Corrected level-0 bound: " << 100.0 * s.getLevelZeroBound() << "% - "
           << 100.0 * d.getMean() << " = " << 100.0 * s.getCorrectedBound() << "% vs hurdle "
           << 100.0 * s.getHurdle() << "% (" << (s.getCorrectedBound() > s.getHurdle() ? "above" : "below") << ")\n";
      }
    }
  }
}
