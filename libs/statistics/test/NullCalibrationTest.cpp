// NullCalibrationTest.cpp - end-to-end calibration of the Unadjusted method's permutation test on
// data with no edge (pal-validation-pipeline-assessment.md, section 3.8).
//
// Each "real" series is itself an N1 permutation of the QQQ test series, built by the same
// synthetic cache the permutation test uses, so no pattern has an edge on it and the real series
// is exchangeable with the permutations. Every pattern of the QQQ test file that the production
// test would test (at least 9 trades on the real series) goes through the production wiring: the
// total log return, trade-count-matched acceptance and sequential stopping with the default
// parameters (PolicyFactory::createUnadjustedMatchedValidation). The pooled p-values must be
// calibrated: P(p <= x) no larger than x, within sampling error.
//
// The same check on the old counting (a fixed number of permutations, every one counted, with a
// statistic scored 0 below its 9-trade minimum) must fail. That shows the check can detect the
// U-shaped p-values the PAL pattern-search study found (pal-pattern-search-oos.md, section 5).
//
// Sampling error. The patterns tested on one real series share that series, so their p-values are
// correlated. Over 40 null series, the variance of the shares below 0.05 to 0.2 was 1.5-2.0 times
// the binomial variance (0.9-1.2 below 0.01 and 0.5). The tolerance is 4 binomial standard errors
// with the variance multiplied by kDesignEffect = 2.5. Measured pooled shares over those 40 series
// (3,128 p-values):
//
//   x                       0.01    0.05    0.1     0.2     0.5
//   matched, P(p <= x)      0.012   0.053   0.096   0.188   0.502
//   old counting            0.048   0.153   0.244   0.329   0.419
//
// The default tests use 12 null series (about 940 p-values). The hidden tests "[NullCalibrationFull]"
// use 40; run them after changing the permutation test, the synthetic null or the statistic.
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "MonteCarloPermutationTest.h"
#include "MonteCarloTestPolicy.h"
#include "ParallelExecutors.h"
#include "PermutationAcceptancePolicy.h"
#include "PermutationTestComputationPolicy.h"
#include "PermutationTestOutcome.h"
#include "PermutationTestResultPolicy.h"
#include "RandomMersenne.h"
#include "Security.h"
#include "SequentialStoppingPolicy.h"
#include "SyntheticCache.h"
#include "TestUtils.h"

using namespace mkc_timeseries;

namespace
{
  using Executor = concurrency::ThreadPoolExecutor<>;

  /// The Unadjusted method's wiring (PolicyFactory::createUnadjustedMatchedValidation).
  using MatchedPolicy =
    DefaultPermuteMarketChangesPolicy<DecimalType, TotalLogReturnPolicy<DecimalType>, OutcomeReturnPolicy<DecimalType>,
                                      PermutationTestingNullTestStatisticPolicy<DecimalType>, Executor,
                                      StandardPValueComputationPolicy<DecimalType>,
                                      SyntheticNullModel::N1_MaxDestruction, SequentialStoppingPolicy,
                                      TradeCountMatchedAcceptance>;

  /// The old counting: a fixed number of permutations, every one counted, with a statistic that
  /// is scored 0 below its 9-trade minimum.
  using OldCountingPolicy =
    DefaultPermuteMarketChangesPolicy<DecimalType, RegularizedLogProfitFactorPolicy<DecimalType>,
                                      PValueReturnPolicy<DecimalType>,
                                      PermutationTestingNullTestStatisticPolicy<DecimalType>, Executor>;

  /// The fewest trades a pattern needs on the real series to be tested.
  constexpr std::uint32_t kMinTrades = 9;
  /// The Unadjusted method's default cap on permutation draws.
  constexpr std::uint32_t kMaxPermutations = 20000;
  /// The old counting's fixed number of permutations.
  constexpr std::uint32_t kOldPermutations = 200;
  /// The first null series' seed; series i uses kFirstNullSeed + i.
  constexpr std::uint64_t kFirstNullSeed = 20270101ull;
  /// The permutation test's master seed.
  constexpr std::uint64_t kPermutationSeed = 0x5EEDCA11B0A7ull;
  /// Null series in the default tests.
  constexpr std::size_t kDefaultNullSeries = 12;
  /// Null series in the full (hidden) tests.
  constexpr std::size_t kFullNullSeries = 40;
  /// Variance inflation for the correlation between patterns on the same series (measured <= 2.0).
  constexpr double kDesignEffect = 2.5;
  /// Standard errors allowed.
  constexpr double kStandardErrors = 4.0;
  /// The fewest tested p-values expected per null series (62-94 were measured).
  constexpr std::size_t kMinPValuesPerSeries = 50;

  /// One N1 permutation of the QQQ test series, built by the permutation test's synthetic cache.
  std::shared_ptr<Security<DecimalType>> nullSecurity(std::uint64_t seed)
  {
    auto base = std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", getRandomPriceSeries());
    SyntheticCache<DecimalType, LogNLookupPolicy<DecimalType>, NoRounding, SyntheticNullModel::N1_MaxDestruction>
      cache(base);
    RandomMersenne rng(seed);
    auto& synthetic = cache.shuffleAndRebuild(rng);
    // A copy of the series, so the security does not depend on the cache.
    auto series = std::make_shared<OHLCTimeSeries<DecimalType>>(*synthetic->getTimeSeries());
    return std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Null QQQ", series);
  }

  /// A backtester over the whole series with the pattern's strategy, already backtested.
  std::shared_ptr<BackTester<DecimalType>> backtested(const std::shared_ptr<Security<DecimalType>>& security,
                                                      const PALPatternPtr& pattern)
  {
    const auto& ts = security->getTimeSeries();
    auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
    portfolio->addSecurity(security);
    auto bt = BackTesterFactory<DecimalType>::getBackTester(ts->getTimeFrame(),
                                                            DateRange(ts->getFirstDate(), ts->getLastDate()));
    bt->addStrategy(makePalStrategy<DecimalType>("s", pattern, portfolio));
    bt->backtest();
    return bt;
  }

  /**
   * @brief The p-values of the patterns one method tested on the null series, pooled.
   *
   * Built once from the p-values and then only read.
   *
   * @param pValues The tested patterns' p-values, in any order.
   */
  class PooledPValues
  {
  public:
    explicit PooledPValues(std::vector<double> pValues) : mPValues(std::move(pValues)) {}

    /**
     * @brief The number of p-values.
     * @return The count.
     */
    std::size_t size() const { return mPValues.size(); }

    /**
     * @brief The share of p-values at or below x.
     * @param x The level.
     * @return The share, in [0, 1].
     */
    double shareAtOrBelow(double x) const
    {
      std::size_t k = 0;
      for (double p : mPValues)
        k += p <= x + 1e-9 ? 1 : 0;
      return static_cast<double>(k) / static_cast<double>(mPValues.size());
    }

    /**
     * @brief The sampling tolerance around a share of x.
     * @param x The level.
     * @return kStandardErrors standard errors, with the binomial variance multiplied by kDesignEffect.
     */
    double tolerance(double x) const
    {
      return kStandardErrors * std::sqrt(kDesignEffect * x * (1.0 - x) / static_cast<double>(mPValues.size()));
    }

    /**
     * @brief Whether the share at or below x is within what a calibrated test gives.
     * @param x The level.
     * @return true if shareAtOrBelow(x) <= x + tolerance(x).
     */
    bool isCalibratedAt(double x) const { return shareAtOrBelow(x) <= x + tolerance(x); }

  private:
    std::vector<double> mPValues;
  };

  /// The matched sequential test's p-values on the first `series` null series.
  PooledPValues matchedPValues(std::size_t series)
  {
    std::vector<double> pValues;
    const auto patterns = getRandomPricePatterns();
    const SequentialTestParameters parameters;   // the production defaults
    for (std::uint64_t seed = kFirstNullSeed; seed < kFirstNullSeed + series; ++seed)
      {
        const auto security = nullSecurity(seed);
        for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
          {
            auto bt = backtested(security, *it);
            if (bt->getNumTrades() < kMinTrades)
              continue;
            const DecimalType baseline = TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt);
            MatchedPolicy policy(std::optional<std::uint64_t>(kPermutationSeed), parameters);
            const auto outcome = policy.runPermutationTest(bt, kMaxPermutations, baseline);
            if (outcome.getStatus() == PermutationTestStatus::kTested)
              pValues.push_back(outcome.getPValue().getAsDouble());
          }
      }
    return PooledPValues(std::move(pValues));
  }

  /// The old counting's p-values on the first `series` null series.
  PooledPValues oldCountingPValues(std::size_t series)
  {
    std::vector<double> pValues;
    const auto patterns = getRandomPricePatterns();
    for (std::uint64_t seed = kFirstNullSeed; seed < kFirstNullSeed + series; ++seed)
      {
        const auto security = nullSecurity(seed);
        for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
          {
            auto bt = backtested(security, *it);
            if (bt->getNumTrades() < kMinTrades)
              continue;
            const DecimalType baseline =
              RegularizedLogProfitFactorPolicy<DecimalType>::getPermutationTestStatistic(bt);
            OldCountingPolicy policy{std::optional<std::uint64_t>(kPermutationSeed)};
            pValues.push_back(policy.runPermutationTest(bt, kOldPermutations, baseline).getAsDouble());
          }
      }
    return PooledPValues(std::move(pValues));
  }

  void checkMatchedIsCalibrated(std::size_t series)
  {
    const auto pooled = matchedPValues(series);
    INFO("tested p-values: " << pooled.size());
    REQUIRE(pooled.size() >= kMinPValuesPerSeries * series);
    for (double x : {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 0.8})
      {
        INFO("x = " << x << ": share " << pooled.shareAtOrBelow(x) << ", limit " << x + pooled.tolerance(x));
        CHECK(pooled.isCalibratedAt(x));
      }
    // Not degenerate: about half the p-values are at or below 0.5 (a test stuck at p = 1 fails).
    INFO("share at or below 0.5: " << pooled.shareAtOrBelow(0.5));
    CHECK(pooled.shareAtOrBelow(0.5) >= 0.5 - pooled.tolerance(0.5));
  }

  void checkOldCountingFails(std::size_t series)
  {
    const auto pooled = oldCountingPValues(series);
    INFO("p-values: " << pooled.size());
    REQUIRE(pooled.size() >= kMinPValuesPerSeries * series);
    for (double x : {0.05, 0.2})
      {
        INFO("x = " << x << ": share " << pooled.shareAtOrBelow(x) << ", limit " << x + pooled.tolerance(x));
        CHECK_FALSE(pooled.isCalibratedAt(x));
      }
  }
}

TEST_CASE("Null calibration: the Unadjusted method's matched sequential test is calibrated on data with no edge",
          "[NullCalibration]")
{
  checkMatchedIsCalibrated(kDefaultNullSeries);
}

TEST_CASE("Null calibration: the check detects the old counting's miscalibration", "[NullCalibration]")
{
  checkOldCountingFails(kDefaultNullSeries);
}

TEST_CASE("Null calibration, 40 series: the matched sequential test is calibrated", "[NullCalibrationFull][.]")
{
  checkMatchedIsCalibrated(kFullNullSeries);
}

TEST_CASE("Null calibration, 40 series: the check detects the old counting's miscalibration",
          "[NullCalibrationFull][.]")
{
  checkOldCountingFails(kFullNullSeries);
}
