// SeededPermutationTest.cpp - the seeded permutation test (DESIGN.md 8.9): with a master seed,
// every strategy's p-value depends only on the seed and the strategy's pattern, not on the number
// of threads or on the order strategies are run.
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include <stdexcept>

#include "MonteCarloPermutationTest.h"
#include "MonteCarloTestPolicy.h"
#include "MultipleTestingCorrection.h"
#include "PALMonteCarloValidation.h"
#include "ParallelExecutors.h"
#include "PermutationTestComputationPolicy.h"
#include "PermutationTestResultPolicy.h"
#include "Security.h"
#include "TestUtils.h"

using namespace mkc_timeseries;

namespace
{
  constexpr std::uint64_t kSeed = 0xBEEFBEEFC0FFEE00ull;
  constexpr std::uint64_t kOtherSeed = 0x0123456789ABCDEFull;
  constexpr unsigned long kPermutations = 40;
  constexpr std::size_t kPatterns = 12;
  // Exact parameter types, so the strategy-options constructor is chosen over the one that forwards
  // its arguments to the selection policy.
  const StrategyOptions kOptions = defaultStrategyOptions;
  const std::optional<std::uint64_t> kNoSeed;

  // The production arrangement: permutations run in order inside each strategy's task.
  template <class InnerExecutor>
  using Policy = DefaultPermuteMarketChangesPolicy<DecimalType, AllHighResLogPFPolicy<DecimalType>,
                                                   PValueReturnPolicy<DecimalType>,
                                                   PermutationTestingNullTestStatisticPolicy<DecimalType>,
                                                   InnerExecutor>;
  using Mcpt = MonteCarloPermuteMarketChanges<DecimalType, AllHighResLogPFPolicy,
                                              Policy<concurrency::SingleThreadExecutor>>;
  template <class OuterExecutor>
  using Validation = PALMonteCarloValidation<DecimalType, Mcpt, UnadjustedPValueStrategySelection, OuterExecutor>;

  std::shared_ptr<Security<DecimalType>> qqq()
  {
    static auto series = getRandomPriceSeries();
    return std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", series);
  }

  std::shared_ptr<PriceActionLabSystem> somePatterns()
  {
    static auto all = getRandomPricePatterns();
    auto subset = std::make_shared<PriceActionLabSystem>();
    std::size_t n = 0;
    for (auto it = all->allPatternsBegin(); it != all->allPatternsEnd() && n < kPatterns; ++it, ++n)
      subset->addPattern(*it);
    return subset;
  }

  DateRange fullRange(const std::shared_ptr<Security<DecimalType>>& security)
  {
    return DateRange(security->getTimeSeries()->getFirstDate(), security->getTimeSeries()->getLastDate());
  }

  // Each tested strategy's p-value, by its pattern's hash.
  template <class OuterExecutor>
  std::map<unsigned long long, DecimalType> pValues(const std::optional<std::uint64_t> seed)
  {
    Validation<OuterExecutor> validation(kPermutations, false, kOptions, seed);
    auto security = qqq();
    validation.runPermutationTests(security, somePatterns(), fullRange(security));
    std::map<unsigned long long, DecimalType> byPattern;
    for (const auto& [strategy, p] : validation.getAllTestedStrategies())
      byPattern.emplace(strategy->getPalPattern()->hashCode(), p);
    return byPattern;
  }

  template <class OuterExecutor>
  std::vector<unsigned long long> survivors(const std::optional<std::uint64_t> seed)
  {
    Validation<OuterExecutor> validation(kPermutations, false, kOptions, seed);
    auto security = qqq();
    validation.runPermutationTests(security, somePatterns(), fullRange(security), DecimalType("0.25"));
    std::vector<unsigned long long> hashes;
    for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
      hashes.push_back((*it)->getPalPattern()->hashCode());
    return hashes;
  }

  // One strategy's p-value from the policy alone, with the given inner executor.
  template <class InnerExecutor>
  DecimalType policyPValue(std::optional<std::uint64_t> seed)
  {
    auto security = qqq();
    auto all = somePatterns();
    auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
    portfolio->addSecurity(security);
    auto strategy = makePalStrategy<DecimalType>("s", *all->allPatternsBegin(), portfolio);
    auto bt = BackTesterFactory<DecimalType>::getBackTester(security->getTimeSeries()->getTimeFrame(),
                                                            fullRange(security));
    bt->addStrategy(strategy);
    bt->backtest();
    const DecimalType baseline = AllHighResLogPFPolicy<DecimalType>::getPermutationTestStatistic(bt);
    Policy<InnerExecutor> policy(seed);
    return policy.runPermutationTest(bt, kPermutations, baseline);
  }
}

TEST_CASE("Seeded permutations: the same p-values on every run and with any thread count",
          "[SeededPermutation]")
{
  const auto pooled = pValues<concurrency::ThreadPoolExecutor<>>(kSeed);
  REQUIRE(pooled.size() == kPatterns);

  SECTION("Two pooled runs agree exactly")
  {
    CHECK(pValues<concurrency::ThreadPoolExecutor<>>(kSeed) == pooled);
  }
  SECTION("One thread and all threads agree exactly")
  {
    CHECK(pValues<concurrency::SingleThreadExecutor>(kSeed) == pooled);
    CHECK(pValues<concurrency::ThreadPoolExecutor<2>>(kSeed) == pooled);
  }
  SECTION("Another seed gives other permutations")
  {
    CHECK(pValues<concurrency::ThreadPoolExecutor<>>(kOtherSeed) != pooled);
  }
  SECTION("The survivors agree too, in the same order (ties keep the pattern file's order)")
  {
    const auto sequential = survivors<concurrency::SingleThreadExecutor>(kSeed);
    CHECK(sequential.size() > 1);
    CHECK(survivors<concurrency::ThreadPoolExecutor<>>(kSeed) == sequential);
    CHECK(survivors<concurrency::ThreadPoolExecutor<3>>(kSeed) == sequential);
  }
}

TEST_CASE("Seeded permutations: the policy's p-value does not depend on its executor", "[SeededPermutation]")
{
  // Without early stopping, each permutation is fixed by its index, wherever it runs.
  const DecimalType sequential = policyPValue<concurrency::SingleThreadExecutor>(kSeed);
  CHECK(policyPValue<concurrency::ThreadPoolExecutor<>>(kSeed) == sequential);
  CHECK(policyPValue<concurrency::SingleThreadExecutor>(kSeed) == sequential);
}

TEST_CASE("Unseeded permutations still run", "[SeededPermutation]")
{
  const auto unseeded = pValues<concurrency::ThreadPoolExecutor<>>(kNoSeed);
  CHECK(unseeded.size() == kPatterns);
  for (const auto& [hash, p] : unseeded)
  {
    CHECK(p > DecimalType(0));
    CHECK(p <= DecimalType(1));
  }
}

TEST_CASE("A seed is refused by an MCPT whose policy takes none", "[SeededPermutation]")
{
  // A computation policy without a seed constructor (the Masters-style policies have none).
  class UnseedablePolicy : public Policy<concurrency::SingleThreadExecutor>
  {
  public:
    UnseedablePolicy() = default;
  };
  using UnseedableMcpt = MonteCarloPermuteMarketChanges<DecimalType, AllHighResLogPFPolicy, UnseedablePolicy>;

  auto security = qqq();
  auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
  portfolio->addSecurity(security);
  auto bt = BackTesterFactory<DecimalType>::getBackTester(security->getTimeSeries()->getTimeFrame(),
                                                          fullRange(security));
  bt->addStrategy(makePalStrategy<DecimalType>("s", *somePatterns()->allPatternsBegin(), portfolio));
  CHECK_NOTHROW(UnseedableMcpt(bt, kPermutations, DecimalType("0.05")));
  CHECK_THROWS_AS(UnseedableMcpt(bt, kPermutations, DecimalType("0.05"), std::optional<std::uint64_t>(kSeed)),
                  MonteCarloPermutationException);

  using UnseedableValidation =
    PALMonteCarloValidation<DecimalType, UnseedableMcpt, UnadjustedPValueStrategySelection,
                            concurrency::SingleThreadExecutor>;
  // The MCPT takes a seed argument, so the validation accepts one; the MCPT refuses it when the
  // permutations run, and the error surfaces.
  const std::optional<std::uint64_t> seed = kSeed;
  UnseedableValidation unseeded(kPermutations, false, kOptions, kNoSeed);
  CHECK_NOTHROW(unseeded.runPermutationTests(security, somePatterns(), fullRange(security)));
  UnseedableValidation seeded(kPermutations, false, kOptions, seed);
  CHECK_THROWS_AS(seeded.runPermutationTests(security, somePatterns(), fullRange(security)),
                  MonteCarloPermutationException);
}
