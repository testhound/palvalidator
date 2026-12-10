// Tests of the permutation statistics aggregator under concurrent recording, and of the collector's
// handling of the Masters policy's "no statistic" marker (std::numeric_limits<Decimal>::lowest()).

#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <set>
#include <thread>
#include <vector>
#include "PermutationStatisticsCollector.h"
#include "UuidStrategyPermutationStatsAggregator.h"
#include "StrategyIdentificationHelper.h"
#include "BackTester.h"
#include "PalStrategy.h"
#include "TestUtils.h"

using namespace mkc_timeseries;

namespace
{
  using MetricType = PermutationTestObserver<DecimalType>::MetricType;

  std::shared_ptr<BackTester<DecimalType>> makeBackTester()
  {
    auto strategy = getRandomPalStrategy();
    auto timeSeries = getRandomPriceSeries();
    auto bt = std::make_shared<DailyBackTester<DecimalType>>();
    bt->addDateRange(DateRange(timeSeries->getFirstDate(), timeSeries->getLastDate()));
    bt->addStrategy(strategy);
    bt->backtest();
    return bt;
  }
}

TEST_CASE("UuidStrategyPermutationStatsAggregator records concurrent values exactly",
          "[observer][aggregator][concurrency]")
{
  std::vector<std::shared_ptr<PalStrategy<DecimalType>>> strategies;
  std::set<unsigned long long> hashes;
  for (int i = 0; i < 6; ++i)
  {
    strategies.push_back(getRandomPalStrategy());
    hashes.insert(StrategyIdentificationHelper<DecimalType>::extractCombinedHash(strategies.back().get()));
  }

  UuidStrategyPermutationStatsAggregator<DecimalType> aggregator;
  const int kThreads = 8;
  const int kValuesPerThread = 500;

  // Every thread records the values 1..kValuesPerThread for every strategy, interleaving strategies,
  // so threads contend for the same entries and the first value of each entry races its creation.
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t)
  {
    threads.emplace_back([&strategies, &aggregator, t]()
    {
      for (int v = 1; v <= kValuesPerThread; ++v)
        for (std::size_t s = 0; s < strategies.size(); ++s)
        {
          const auto& strategy = strategies[(s + t) % strategies.size()];
          const auto hash = StrategyIdentificationHelper<DecimalType>::extractCombinedHash(strategy.get());
          aggregator.addValue(hash, strategy.get(), MetricType::PERMUTED_TEST_STATISTIC, DecimalType(static_cast<double>(v)));
          aggregator.addValue(hash, strategy.get(), MetricType::NUM_TRADES, DecimalType(static_cast<double>(t)));
        }
    });
  }
  for (auto& thread : threads)
    thread.join();

  REQUIRE(aggregator.getStrategyCount() == hashes.size());
  for (const auto& strategy : strategies)
  {
    // Strategies that share a combined hash share an entry, so their counts add up.
    const auto hash = StrategyIdentificationHelper<DecimalType>::extractCombinedHash(strategy.get());
    std::size_t sharing = 0;
    for (const auto& other : strategies)
      if (StrategyIdentificationHelper<DecimalType>::extractCombinedHash(other.get()) == hash)
        ++sharing;

    const std::size_t expected = sharing * kThreads * kValuesPerThread;
    REQUIRE(aggregator.getPermutationCount(strategy.get(), MetricType::PERMUTED_TEST_STATISTIC) == expected);
    REQUIRE(aggregator.getPermutationCount(strategy.get(), MetricType::NUM_TRADES) == expected);
    REQUIRE(aggregator.getMin(strategy.get(), MetricType::PERMUTED_TEST_STATISTIC).value() == DecimalType(1.0));
    REQUIRE(aggregator.getMax(strategy.get(), MetricType::PERMUTED_TEST_STATISTIC).value() ==
            DecimalType(static_cast<double>(kValuesPerThread)));
    REQUIRE(aggregator.getMin(strategy.get(), MetricType::NUM_TRADES).value() == DecimalType(0.0));
    REQUIRE(aggregator.getMax(strategy.get(), MetricType::NUM_TRADES).value() == DecimalType(static_cast<double>(kThreads - 1)));
    REQUIRE_FALSE(aggregator.getMin(strategy.get(), MetricType::NUM_BARS_IN_TRADES).has_value());
    REQUIRE(aggregator.getPatternHash(strategy.get()) == strategy->getPatternHash());
    REQUIRE_FALSE(aggregator.getStrategyUuid(strategy.get()).is_nil());
    REQUIRE_FALSE(aggregator.getStrategiesWithSamePattern(strategy->getPatternHash()).empty());
  }

  aggregator.clear();
  REQUIRE(aggregator.getStrategyCount() == 0);
  REQUIRE(aggregator.getPermutationCount(strategies.front().get(), MetricType::PERMUTED_TEST_STATISTIC) == 0);
}

TEST_CASE("PermutationStatisticsCollector keeps the no-statistic marker out of the statistic",
          "[observer][collector]")
{
  auto bt = makeBackTester();
  const PalStrategy<DecimalType>* strategy = StrategyIdentificationHelper<DecimalType>::extractPalStrategy(*bt);
  REQUIRE(strategy != nullptr);

  PermutationStatisticsCollector<DecimalType> collector;
  collector.update(*bt, createDecimal("1.5"));
  collector.update(*bt, std::numeric_limits<DecimalType>::lowest());
  collector.update(*bt, createDecimal("0.5"));

  // The marker is not a statistic: two values, with the real minimum.
  REQUIRE(collector.getPermutationCount(strategy, MetricType::PERMUTED_TEST_STATISTIC) == 2);
  REQUIRE(collector.getMinMetric(strategy, MetricType::PERMUTED_TEST_STATISTIC).value() == createDecimal("0.5"));
  REQUIRE(collector.getMaxMetric(strategy, MetricType::PERMUTED_TEST_STATISTIC).value() == createDecimal("1.5"));

  // Trade and bar counts are recorded for every permutation, the marked one included.
  REQUIRE(collector.getPermutationCount(strategy, MetricType::NUM_TRADES) == 3);
  REQUIRE(collector.getPermutationCount(strategy, MetricType::NUM_BARS_IN_TRADES) == 3);
}
