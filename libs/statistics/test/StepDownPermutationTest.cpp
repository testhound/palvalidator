// StepDownPermutationTest.cpp - the joint permutation matrix and the single-pass step-down
// (romano-wolf-design-study.md).
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <random>
#include <vector>

#include "JointPermutationMatrix.h"
#include "MonteCarloTestPolicy.h"
#include "RandomMersenne.h"
#include "RngUtils.h"
#include "Security.h"
#include "StepDownPermutationTest.h"
#include "SyntheticCache.h"
#include "TestUtils.h"

using Catch::Approx;
using namespace mkc_timeseries;

namespace
{
  constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();

  /// The step-down done the slow way: at each step, the maximum over the patterns still active.
  std::vector<double> naiveStepDown(const StepDownValues& v)
  {
    const std::size_t K = v.getPatternCount();
    const std::size_t C = v.getColumnCount();
    const std::size_t r = v.getRealColumn();
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < K; ++i)
      if (v.isTested(i))
        active.push_back(i);
    std::stable_sort(active.begin(), active.end(), [&](auto a, auto b) { return v.get(a, r) > v.get(b, r); });
    std::vector<double> adjusted(K, kNaN);
    double previous = 0.0;
    for (std::size_t step = 0; step < active.size(); ++step)
      {
        const std::size_t s = active[step];
        std::uint32_t count = 0;
        for (std::size_t j = 0; j < C; ++j)
          {
            if (j == r)
              continue;
            double best = -std::numeric_limits<double>::infinity();
            bool any = false;
            for (std::size_t t = step; t < active.size(); ++t)
              {
                const double x = v.get(active[t], j);
                if (!std::isnan(x))
                  {
                    best = any ? std::max(best, x) : x;
                    any = true;
                  }
              }
            if (any && best >= v.get(s, r))
              ++count;
          }
        previous = std::max(previous, (1.0 + count) / static_cast<double>(C));
        adjusted[s] = previous;
      }
    return adjusted;
  }

  /// A small matrix stand-in for buildStepDownValues.
  class FakeMatrix
  {
  public:
    FakeMatrix(std::size_t patterns, std::size_t columns) : mK(patterns), mC(columns), mTrades(patterns * columns, 20),
                                                            mValues(patterns * columns, 0.0) {}
    std::size_t getPatternCount() const { return mK; }
    std::size_t getColumnCount() const { return mC; }
    std::uint32_t getTrades(std::size_t i, std::size_t j) const { return mTrades[j * mK + i]; }
    double getStatistic(std::size_t i, std::size_t j, JointStatistic) const { return mValues[j * mK + i]; }
    void set(std::size_t i, std::size_t j, std::uint32_t trades, double value)
    {
      mTrades[j * mK + i] = trades;
      mValues[j * mK + i] = value;
    }

  private:
    std::size_t mK, mC;
    std::vector<std::uint32_t> mTrades;
    std::vector<double> mValues;
  };
}

TEST_CASE("stepDownAdjustedPValues: a hand-computed family", "[StepDown]")
{
  // Two patterns, real column 0, three permutation columns.
  //            real  p1   p2   p3
  // pattern A   5.0  1.0  6.0  2.0
  // pattern B   3.0  4.0  1.0  2.0
  // A is ranked first: column maxima over {A, B} are 4, 6, 2 -> 1 of 3 >= 5: p = 2/4.
  // B: maxima over {B} are 4, 1, 2 -> 1 of 3 >= 3: p = 2/4; adjusted max(0.5, 0.5) = 0.5.
  const StepDownValues values({5.0, 3.0, 1.0, 4.0, 6.0, 1.0, 2.0, 2.0}, 2, 4, 0);
  const auto p = stepDownAdjustedPValues(values);
  REQUIRE(p[0] == Approx(0.5));
  REQUIRE(p[1] == Approx(0.5));

  // A pattern whose own permutation is left out still meets the maxima of those ranked below it.
  const StepDownValues withGap({5.0, 3.0, kNaN, 4.0, 6.0, kNaN, 2.0, 2.0}, 2, 4, 0);
  const auto q = stepDownAdjustedPValues(withGap);
  REQUIRE(q[0] == Approx(0.5));    // column 1: B's 4 < 5; column 2: A's 6; column 3: 2
  REQUIRE(q[1] == Approx(0.5));    // B: 4 >= 3 once
}

TEST_CASE("stepDownAdjustedPValues equals the step-by-step procedure", "[StepDown]")
{
  std::mt19937_64 rng(42);
  std::normal_distribution<double> normal;
  std::bernoulli_distribution leaveOut(0.15);
  for (int trial = 0; trial < 50; ++trial)
    {
      const std::size_t K = 2 + trial % 9;
      const std::size_t C = 5 + (trial * 7) % 40;
      const std::size_t r = static_cast<std::size_t>(trial) % C;
      std::vector<double> values(K * C);
      for (std::size_t j = 0; j < C; ++j)
        for (std::size_t i = 0; i < K; ++i)
          values[j * K + i] = leaveOut(rng) ? kNaN : std::round(normal(rng) * 4.0) / 4.0 + (j == r ? 0.5 * i : 0.0);
      const StepDownValues v(values, K, C, r);
      const auto fast = stepDownAdjustedPValues(v);
      const auto slow = naiveStepDown(v);
      for (std::size_t i = 0; i < K; ++i)
        {
          INFO("trial " << trial << " pattern " << i);
          REQUIRE(std::isnan(fast[i]) == std::isnan(slow[i]));
          if (!std::isnan(fast[i]))
            REQUIRE(fast[i] == Approx(slow[i]));
        }
    }
}

TEST_CASE("Scale policies", "[StepDown]")
{
  SECTION("Standardized: mean 0, standard deviation 1")
  {
    std::vector<double> x{1.0, 2.0, 3.0, 4.0, 5.0};
    REQUIRE(StandardizedScale::transform(x, {}, 0));
    REQUIRE(x[0] == Approx(-2.0 / std::sqrt(2.5)));
    REQUIRE(x[2] == Approx(0.0).margin(1e-12));
    std::vector<double> flat{2.0, 2.0, 2.0};
    REQUIRE_FALSE(StandardizedScale::transform(flat, {}, 0));
  }
  SECTION("Min-p: minus the share of values at or above, ties included")
  {
    std::vector<double> x{3.0, 1.0, 3.0, 2.0};
    REQUIRE(MinPScale::transform(x, {}, 0));
    REQUIRE(x[0] == Approx(-0.5));
    REQUIRE(x[1] == Approx(-1.0));
    REQUIRE(x[2] == Approx(-0.5));
    REQUIRE(x[3] == Approx(-0.75));
  }
}

TEST_CASE("StratifiedStandardizedScale: each cell against cells with a similar trade count", "[StepDown]")
{
  // 50 cells with 10 trades (values 0..49) and 50 with 40 trades (values 100..149): each group is
  // standardized on its own, so the same rank gets the same z in both.
  std::vector<double> values;
  std::vector<std::uint32_t> trades;
  for (int k = 0; k < 50; ++k)
    {
      values.push_back(k);
      trades.push_back(10);
    }
  for (int k = 0; k < 50; ++k)
    {
      values.push_back(100.0 + k);
      trades.push_back(40);
    }
  std::vector<double> z = values;
  REQUIRE(StratifiedStandardizedScale::transform(z, trades, 0));
  for (int k = 0; k < 50; ++k)
    REQUIRE(z[k] == Approx(z[50 + k]));
  REQUIRE(z[0] == Approx(-24.5 / std::sqrt(212.5)));

  SECTION("The real cell needs 40 others in its stratum")
  {
    std::vector<double> few(values.begin(), values.begin() + 41);
    std::vector<std::uint32_t> fewTrades(trades.begin(), trades.begin() + 41);
    std::vector<double> copy = few;
    REQUIRE(StratifiedStandardizedScale::transform(copy, fewTrades, 0));     // 40 others
    few.pop_back();
    fewTrades.pop_back();
    REQUIRE_FALSE(StratifiedStandardizedScale::transform(few, fewTrades, 0)); // 39 others
  }
}

TEST_CASE("buildStepDownValues: acceptance and testability", "[StepDown]")
{
  // Pattern 0: 20 real trades. Pattern 1: 5 real trades (not tested). 50 permutation columns.
  FakeMatrix m(2, 51);
  for (std::size_t j = 0; j < 51; ++j)
    {
      m.set(0, j, 20, static_cast<double>(j));
      m.set(1, j, 5, 1.0);
    }
  m.set(0, 1, 8, 100.0);    // below the minimum
  m.set(0, 2, 30, 100.0);   // above 20 * 1.25
  m.set(0, 3, 15, 100.0);   // below 20 / 1.25 = 16

  const auto lowest = buildStepDownValues<LowestBelowMinimumAcceptance, RawScale>(m, JointStatistic::kTotalLogReturn, 0);
  REQUIRE(lowest.isTested(0));
  REQUIRE_FALSE(lowest.isTested(1));
  REQUIRE(lowest.get(0, 1) == -std::numeric_limits<double>::infinity());
  REQUIRE(lowest.get(0, 2) == 100.0);   // the old counting keeps any count at or above 9
  REQUIRE(lowest.get(0, 3) == 100.0);

  const auto matched = buildStepDownValues<MatchedTradeCountAcceptance, RawScale>(m, JointStatistic::kTotalLogReturn, 0);
  REQUIRE(matched.isTested(0));
  REQUIRE(std::isnan(matched.get(0, 1)));
  REQUIRE(std::isnan(matched.get(0, 2)));
  REQUIRE(std::isnan(matched.get(0, 3)));
  REQUIRE(matched.get(0, 4) == 4.0);

  SECTION("A pattern with fewer than 40 counted permutations is not tested")
  {
    for (std::size_t j = 1; j <= 11; ++j)
      m.set(0, j, 40, 0.0);
    const auto few = buildStepDownValues<MatchedTradeCountAcceptance, RawScale>(m, JointStatistic::kTotalLogReturn, 0);
    REQUIRE_FALSE(few.isTested(0));   // 50 - 11 = 39 counted
  }
  SECTION("A real override replaces the real value only")
  {
    const auto planted = buildStepDownValues<MatchedTradeCountAcceptance, RawScale>(
        m, JointStatistic::kTotalLogReturn, 0, {{0, 7.5}});
    REQUIRE(planted.get(0, 0) == 7.5);
    REQUIRE(planted.get(0, 4) == 4.0);
  }
}

namespace
{
  std::vector<std::shared_ptr<PalStrategy<DecimalType>>> firstStrategies(std::size_t count,
                                                                         const std::shared_ptr<Security<DecimalType>>& security)
  {
    auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
    portfolio->addSecurity(security);
    std::vector<std::shared_ptr<PalStrategy<DecimalType>>> strategies;
    const auto patterns = getRandomPricePatterns();
    for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd() && strategies.size() < count; ++it)
      strategies.push_back(makePalStrategy<DecimalType>("s", *it, portfolio));
    return strategies;
  }
}

TEST_CASE("JointPermutationMatrix: cells match the permutation policies and are reproducible", "[StepDown]")
{
  auto security = std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", getRandomPriceSeries());
  const auto& ts = security->getTimeSeries();
  const DateRange range(ts->getFirstDate(), ts->getLastDate());
  const auto strategies = firstStrategies(6, security);
  const JointPermutationMatrix<DecimalType> matrix(strategies, security, range, 3, 777, true, 2);
  REQUIRE(matrix.getPatternCount() == 6);
  REQUIRE(matrix.getColumnCount() == 4);

  for (std::size_t i = 0; i < strategies.size(); ++i)
    {
      // The real column against a direct backtest and the policies.
      auto portfolio = std::make_shared<Portfolio<DecimalType>>("direct");
      portfolio->addSecurity(security);
      auto bt = BackTesterFactory<DecimalType>::getBackTester(ts->getTimeFrame(), range);
      bt->addStrategy(strategies[i]->clone(portfolio));
      bt->backtest();
      INFO("pattern " << i);
      REQUIRE(matrix.getTrades(i, 0) == bt->getNumTrades());
      REQUIRE(matrix.getStatistic(i, 0, JointStatistic::kTotalLogReturn) ==
              Approx(num::to_double(TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt))).epsilon(1e-6));
      REQUIRE(matrix.getStatistic(i, 0, JointStatistic::kLogProfitFactor) ==
              Approx(num::to_double(RegularizedLogProfitFactorPolicy<DecimalType>::getPermutationTestStatistic(bt)))
                  .epsilon(1e-6).margin(1e-6));

      // The kept detail gives the same statistics again, with no shift.
      for (std::size_t j = 0; j < 2; ++j)
        {
          const auto again = JointBacktestStatistics<DecimalType>::compute(matrix.getDetail(i, j));
          for (auto s : {JointStatistic::kLogProfitFactor, JointStatistic::kTotalLogReturn, JointStatistic::kTradeTStatistic,
                         JointStatistic::kLogProfitFactorAnyTrades})
            {
              const double stored = matrix.getStatistic(i, j, s);
              if (std::isnan(stored))
                REQUIRE(std::isnan(again.get(s)));
              else
                REQUIRE(static_cast<float>(again.get(s)) == static_cast<float>(stored));
            }
        }
    }
  REQUIRE_THROWS_AS(matrix.getDetail(0, 2), std::out_of_range);

  SECTION("The same seed gives the same matrix; another seed another")
  {
    const JointPermutationMatrix<DecimalType> same(strategies, security, range, 3, 777, true);
    const JointPermutationMatrix<DecimalType> other(strategies, security, range, 3, 778, true);
    bool differs = false;
    for (std::size_t i = 0; i < strategies.size(); ++i)
      for (std::size_t j = 0; j < 4; ++j)
        {
          REQUIRE(same.getTrades(i, j) == matrix.getTrades(i, j));
          REQUIRE(same.getStatistic(i, j, JointStatistic::kTotalLogReturn) ==
                  matrix.getStatistic(i, j, JointStatistic::kTotalLogReturn));
          differs = differs || (j > 0 && other.getStatistic(i, j, JointStatistic::kTotalLogReturn) !=
                                             matrix.getStatistic(i, j, JointStatistic::kTotalLogReturn));
        }
    REQUIRE(differs);
  }
  SECTION("A planted edge raises every statistic")
  {
    for (std::size_t i = 0; i < strategies.size(); ++i)
      {
        const auto& detail = matrix.getDetail(i, 0);
        if (detail.getClosedTradeEnds().size() < 9)
          continue;
        const auto base = JointBacktestStatistics<DecimalType>::compute(detail);
        const auto planted = JointBacktestStatistics<DecimalType>::compute(detail, 0.01);
        REQUIRE(planted.get(JointStatistic::kTotalLogReturn) ==
                Approx(base.get(JointStatistic::kTotalLogReturn) + 0.01 * detail.getClosedTradeEnds().size()).margin(1e-5)
                    .epsilon(1e-6));
        REQUIRE(planted.get(JointStatistic::kLogProfitFactor) > base.get(JointStatistic::kLogProfitFactor));
        REQUIRE(planted.get(JointStatistic::kTradeTStatistic) > base.get(JointStatistic::kTradeTStatistic));
      }
  }
}

TEST_CASE("JointPermutationMatrix: the null is built from the range's bars only", "[StepDown]")
{
  // A matrix over the second half of the series must not depend on the bars before the range: the
  // full security and one holding only the range's bars give the same matrix, column for column.
  auto full = std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", getRandomPriceSeries());
  const auto& ts = full->getTimeSeries();
  auto middle = ts->beginSortedAccess();
  std::advance(middle, ts->getNumEntries() / 2);
  const DateRange range(middle->getDateTime().date(), ts->getLastDate());
  const auto cut = std::make_shared<OHLCTimeSeries<DecimalType>>(FilterTimeSeries<DecimalType>(*ts, range));
  auto rangeOnly = std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", cut);
  REQUIRE(cut->getNumEntries() < ts->getNumEntries());

  const auto fromFull = JointPermutationMatrix<DecimalType>(firstStrategies(6, full), full, range, 4, 4242, true);
  const auto fromCut = JointPermutationMatrix<DecimalType>(firstStrategies(6, rangeOnly), rangeOnly, range, 4, 4242, true);
  bool anyTrades = false;
  for (std::size_t i = 0; i < 6; ++i)
    for (std::size_t j = 0; j < 5; ++j)
      {
        INFO("pattern " << i << ", column " << j);
        REQUIRE(fromFull.getTrades(i, j) == fromCut.getTrades(i, j));
        REQUIRE(fromFull.getStatistic(i, j, JointStatistic::kTotalLogReturn) ==
                fromCut.getStatistic(i, j, JointStatistic::kTotalLogReturn));
        anyTrades = anyTrades || fromFull.getTrades(i, j) > 0;
      }
  REQUIRE(anyTrades);
}
