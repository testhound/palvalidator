// SequentialPermutationTest.cpp - the Unadjusted method's sequential permutation test: the total
// log return statistic, the acceptance policies, the sequential stopping rule (Besag-Clifford,
// target, cap) and its calibration under the null, and the test on real backtests (minimum,
// determinism, identical treatment of the real and the permuted backtests).
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <cstdint>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <vector>

#include <boost/date_time/gregorian/gregorian.hpp>

#include "MonteCarloPermutationTest.h"
#include "MonteCarloTestPolicy.h"
#include "MultipleTestingCorrection.h"
#include "PALMonteCarloValidation.h"
#include "ParallelExecutors.h"
#include "PermutationAcceptancePolicy.h"
#include "PermutationTestComputationPolicy.h"
#include "PermutationTestObserver.h"
#include "PermutationTestOutcome.h"
#include "PermutationTestResultPolicy.h"
#include "Security.h"
#include "TestUtils.h"

using namespace mkc_timeseries;

namespace
{
  constexpr std::uint64_t kSeed = 0xBEEFBEEFC0FFEE00ull;
  const StrategyOptions kOptions = defaultStrategyOptions;

  // The Unadjusted method's wiring (PolicyFactory), with the inner executor as a parameter.
  template <class Executor, class Statistic = TotalLogReturnPolicy<DecimalType>,
            class Acceptance = TradeCountMatchedAcceptance>
  using SequentialPolicy =
    DefaultPermuteMarketChangesPolicy<DecimalType, Statistic, OutcomeReturnPolicy<DecimalType>,
                                      PermutationTestingNullTestStatisticPolicy<DecimalType>, Executor,
                                      StandardPValueComputationPolicy<DecimalType>,
                                      SyntheticNullModel::N1_MaxDestruction, SequentialStoppingPolicy, Acceptance>;
  using SequentialMcpt =
    MonteCarloPermuteMarketChanges<DecimalType, TotalLogReturnPolicy,
                                   SequentialPolicy<concurrency::SingleThreadExecutor>>;
  using SequentialValidation = PALMonteCarloValidation<DecimalType, SequentialMcpt, UnadjustedPValueStrategySelection,
                                                       concurrency::ThreadPoolExecutor<>>;

  std::shared_ptr<Security<DecimalType>> qqq()
  {
    static auto series = getRandomPriceSeries();
    return std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", series);
  }

  DateRange fullRange(const std::shared_ptr<Security<DecimalType>>& security)
  {
    return DateRange(security->getTimeSeries()->getFirstDate(), security->getTimeSeries()->getLastDate());
  }

  // A backtester over the range, with the pattern's strategy, already backtested.
  std::shared_ptr<BackTester<DecimalType>> backtested(const std::shared_ptr<Security<DecimalType>>& security,
                                                      const PALPatternPtr& pattern, const DateRange& range)
  {
    auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
    portfolio->addSecurity(security);
    auto bt = BackTesterFactory<DecimalType>::getBackTester(security->getTimeSeries()->getTimeFrame(), range);
    bt->addStrategy(makePalStrategy<DecimalType>("s", pattern, portfolio));
    bt->backtest();
    return bt;
  }

  // The first patterns of the QQQ test file with at least `minTrades` trades over the range.
  std::vector<PALPatternPtr> tradingPatterns(const std::shared_ptr<Security<DecimalType>>& security,
                                             const DateRange& range, std::uint32_t minTrades, std::size_t count)
  {
    static auto all = getRandomPricePatterns();
    std::vector<PALPatternPtr> found;
    for (auto it = all->allPatternsBegin(); it != all->allPatternsEnd() && found.size() < count; ++it)
      if (backtested(security, *it, range)->getNumTrades() >= minTrades)
        found.push_back(*it);
    return found;
  }

  template <class Executor>
  PermutationTestOutcome<DecimalType> outcome(const std::shared_ptr<Security<DecimalType>>& security,
                                              const PALPatternPtr& pattern, std::uint32_t cap,
                                              const SequentialTestParameters& parameters)
  {
    auto bt = backtested(security, pattern, fullRange(security));
    const DecimalType baseline = TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt);
    SequentialPolicy<Executor> policy(std::optional<std::uint64_t>(kSeed), parameters);
    return policy.runPermutationTest(bt, cap, baseline);
  }

  bool sameOutcome(const PermutationTestOutcome<DecimalType>& a, const PermutationTestOutcome<DecimalType>& b)
  {
    return a.getPValue() == b.getPValue() && a.getStatus() == b.getStatus() &&
           a.getStopReason() == b.getStopReason() && a.getDraws() == b.getDraws() &&
           a.getAccepted() == b.getAccepted() && a.getGreater() == b.getGreater() && a.getTies() == b.getTies() &&
           a.getRealTrades() == b.getRealTrades() && a.getRealStatistic() == b.getRealStatistic();
  }

  // Records every permuted backtest's statistic and trade count.
  class RecordingObserver : public PermutationTestObserver<DecimalType>
  {
  public:
    void update(const BackTester<DecimalType>& permutedBacktester, const DecimalType& permutedTestStatistic) override
    {
      std::lock_guard<std::mutex> lock(mMutex);
      mStatistics.push_back(permutedTestStatistic);
      mTrades.push_back(permutedBacktester.getNumTrades());
    }
    void updateMetric(const PalStrategy<DecimalType>*, MetricType, const DecimalType&) override {}
    std::optional<DecimalType> getMinMetric(const PalStrategy<DecimalType>*, MetricType) const override
    {
      return std::nullopt;
    }
    std::optional<DecimalType> getMaxMetric(const PalStrategy<DecimalType>*, MetricType) const override
    {
      return std::nullopt;
    }
    std::optional<double> getMedianMetric(const PalStrategy<DecimalType>*, MetricType) const override
    {
      return std::nullopt;
    }
    std::optional<double> getStdDevMetric(const PalStrategy<DecimalType>*, MetricType) const override
    {
      return std::nullopt;
    }
    void clear() override {}

    const std::vector<DecimalType>& statistics() const { return mStatistics; }
    const std::vector<std::uint32_t>& trades() const { return mTrades; }

  private:
    std::mutex mMutex;
    std::vector<DecimalType> mStatistics;
    std::vector<std::uint32_t> mTrades;
  };

  // A daily series whose every day has the same shape relative to its open (high +2%, low -1%,
  // close +1%) and no overnight gap, so every N1 permutation of it is the series itself, up to the
  // rounding of the rebuilt prices to the Decimal's 8 places.
  std::shared_ptr<Security<DecimalType>> identicalDaysSecurity(std::size_t days)
  {
    auto series = std::make_shared<OHLCTimeSeries<DecimalType>>(TimeFrame::DAILY, TradingVolume::SHARES);
    boost::gregorian::date d(2015, boost::gregorian::Jan, 2);
    double open = 100.0;
    for (std::size_t n = 0; n < days; d += boost::gregorian::days(1))
      {
        if (d.day_of_week() == boost::gregorian::Saturday || d.day_of_week() == boost::gregorian::Sunday)
          continue;
        const DecimalType o(open), h(open * 1.02), l(open * 0.99), c(open * 1.01);
        series->addEntry(*createTimeSeriesEntry(TimeSeriesDate(d), o, h, l, c, 1000));
        open = c.getAsDouble();
        ++n;
      }
    return std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Identical days", series);
  }
}

// ---------------------------------------------------------------------------------------------
// The statistic
// ---------------------------------------------------------------------------------------------

TEST_CASE("TotalLogReturnPolicy: the sum of log(1 + r)", "[SequentialPermutation]")
{
  const std::vector<DecimalType> returns{DecimalType("0.01"), DecimalType("-0.02"), DecimalType("0.03")};
  CHECK(TotalLogReturnPolicy<DecimalType>::totalLogReturn(returns) ==
        Catch::Approx(std::log(1.01) + std::log(0.98) + std::log(1.03)).epsilon(1e-12));
  CHECK(TotalLogReturnPolicy<DecimalType>::totalLogReturn({}) == 0.0);
  // A loss beyond -100% is floored at the ruin floor.
  CHECK(TotalLogReturnPolicy<DecimalType>::totalLogReturn({DecimalType("-1.5")}) ==
        Catch::Approx(std::log(StatUtils<DecimalType>::DefaultRuinEps)));
  CHECK(TotalLogReturnPolicy<DecimalType>::getMinStrategyTrades() == 9);
}

TEST_CASE("TotalLogReturnPolicy: reads the backtest's high-resolution returns, open positions included",
          "[SequentialPermutation]")
{
  auto security = qqq();
  const auto patterns = tradingPatterns(security, fullRange(security), 1, 3);
  REQUIRE_FALSE(patterns.empty());
  for (const auto& pattern : patterns)
    {
      auto bt = backtested(security, pattern, fullRange(security));
      const auto returns = bt->getAllHighResReturns((*bt->beginStrategies()).get());
      CHECK(TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt) ==
            DecimalType(TotalLogReturnPolicy<DecimalType>::totalLogReturn(returns)));
    }
}

// ---------------------------------------------------------------------------------------------
// Acceptance
// ---------------------------------------------------------------------------------------------

TEST_CASE("TradeCountMatchedAcceptance: inclusive bounds around the real trade count", "[SequentialPermutation]")
{
  SECTION("+-10% at 9 trades accepts only 9")
  {
    const TradeCountMatchedAcceptance a(9, 0.10);
    CHECK_FALSE(a.accepts(8, 0));
    CHECK(a.accepts(9, 0));
    CHECK_FALSE(a.accepts(10, 0));
  }
  SECTION("+-25% at 9 trades accepts 8 to 11")
  {
    const TradeCountMatchedAcceptance a(9, 0.25);
    CHECK_FALSE(a.accepts(7, 0));
    for (std::uint32_t n = 8; n <= 11; ++n)
      CHECK(a.accepts(n, 0));
    CHECK_FALSE(a.accepts(12, 0));
  }
  SECTION("Bounds that are whole numbers are included")
  {
    const TradeCountMatchedAcceptance a(12, 0.5);   // [8, 18]
    CHECK(a.accepts(8, 0));
    CHECK(a.accepts(18, 0));
    CHECK_FALSE(a.accepts(7, 0));
    CHECK_FALSE(a.accepts(19, 0));
    const TradeCountMatchedAcceptance b(8, 0.25);   // [6.4, 10]
    CHECK(b.accepts(10, 0));
    CHECK_FALSE(b.accepts(6, 0));
  }
  SECTION("The tolerance must be positive")
  {
    CHECK_THROWS_AS(TradeCountMatchedAcceptance(9, 0.0), std::invalid_argument);
    CHECK_THROWS_AS(TradeCountMatchedAcceptance(9, -0.1), std::invalid_argument);
  }
}

TEST_CASE("MinimumTradesAcceptance: the statistic's trade and bar minimums (design A)", "[SequentialPermutation]")
{
  using A = MinimumTradesAcceptance<RegularizedLogProfitFactorPolicy<DecimalType>>;
  STATIC_REQUIRE(A::kNeedsBars);
  STATIC_REQUIRE_FALSE(MinimumTradesAcceptance<TotalLogReturnPolicy<DecimalType>>::kNeedsBars);
  const A a;
  CHECK_FALSE(a.accepts(8, 100));
  CHECK_FALSE(a.accepts(9, 9));
  CHECK(a.accepts(9, 10));
  CHECK(AcceptAllPermutations().accepts(0, 0));
}

// ---------------------------------------------------------------------------------------------
// The stopping rule
// ---------------------------------------------------------------------------------------------

TEST_CASE("SequentialPermutationTally: Besag-Clifford, target and cap stops", "[SequentialPermutation]")
{
  const DecimalType real("0.5");

  SECTION("Besag-Clifford: h extremes stop sampling with p = h / L")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(2, 100, 20), 1000);
    CHECK_FALSE(t.record(true, true, false));
    CHECK_FALSE(t.record(true, false, false));
    CHECK_FALSE(t.record(false, true, false));   // not accepted: a draw, not counted
    CHECK(t.record(true, true, false));
    const auto o = t.makeOutcome<DecimalType>(12, real);
    CHECK(o.isTested());
    CHECK(o.getStopReason() == PermutationStopReason::kBesagClifford);
    CHECK(o.getPValue() == DecimalType(2.0 / 3.0));
    CHECK(o.getDraws() == 4);
    CHECK(o.getAccepted() == 3);
    CHECK(o.getGreater() == 2);
    CHECK(o.getRealTrades() == 12);
    CHECK(o.getRealStatistic() == real);
    CHECK_THROWS_AS(t.record(true, false, false), std::logic_error);
  }
  SECTION("Ties count half")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(2, 100, 20), 1000);
    CHECK_FALSE(t.record(true, false, true));
    CHECK_FALSE(t.record(true, false, true));
    CHECK_FALSE(t.record(true, false, true));
    CHECK(t.record(true, false, true));
    const auto o = t.makeOutcome<DecimalType>(9, real);
    CHECK(o.getPValue() == DecimalType("0.5"));
    CHECK(o.getTies() == 4);
  }
  SECTION("Target: p = (G + E/2 + 1) / (L + 1)")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(3, 5, 20), 1000);
    t.record(true, false, true);
    t.record(true, true, false);
    t.record(true, false, false);
    t.record(true, false, false);
    CHECK(t.record(true, false, false));
    const auto o = t.makeOutcome<DecimalType>(9, real);
    CHECK(o.getStopReason() == PermutationStopReason::kTarget);
    CHECK(o.getPValue() == DecimalType(2.5 / 6.0));
  }
  SECTION("Cap with enough accepted permutations: tested")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(10, 100, 3), 5);
    t.record(true, false, false);
    t.record(false, false, false);
    t.record(true, true, false);
    t.record(true, false, false);
    CHECK(t.record(false, false, false));
    const auto o = t.makeOutcome<DecimalType>(9, real);
    CHECK(o.isTested());
    CHECK(o.getStopReason() == PermutationStopReason::kCap);
    CHECK(o.getPValue() == DecimalType(2.0 / 4.0));
    CHECK(o.getDraws() == 5);
    CHECK(o.getAccepted() == 3);
  }
  SECTION("Cap with too few accepted permutations: untestable, p = 1 as a placeholder")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(10, 100, 20), 5);
    for (int i = 0; i < 4; ++i)
      CHECK_FALSE(t.record(i % 2 == 0, false, false));
    CHECK(t.record(true, false, false));
    const auto o = t.makeOutcome<DecimalType>(9, real);
    CHECK(o.getStatus() == PermutationTestStatus::kUntestable);
    CHECK(o.getStopReason() == PermutationStopReason::kCap);
    CHECK(o.getPValue() == DecimalType(1));
  }
  SECTION("No outcome before the stop; invalid rules are refused")
  {
    SequentialPermutationTally t(SequentialStoppingPolicy(10, 100, 20), 5);
    t.record(true, false, false);
    CHECK_THROWS_AS(t.makeOutcome<DecimalType>(9, real), std::logic_error);
    CHECK_THROWS_AS(SequentialStoppingPolicy(0, 100, 20), std::invalid_argument);
    CHECK_THROWS_AS(SequentialStoppingPolicy(10, 9, 20), std::invalid_argument);
    CHECK_THROWS_AS(SequentialPermutationTally(SequentialStoppingPolicy(), 0), std::invalid_argument);
    CHECK_THROWS_AS(SequentialTestParameters(0.0), std::invalid_argument);
  }
  SECTION("The defaults: Besag-Clifford 10, target 1,000, at least 40 accepted at the cap, +-25%")
  {
    const SequentialTestParameters d;
    CHECK(d.getMatchTolerance() == 0.25);
    CHECK(d.getStoppingPolicy().getBesagCliffordExtremes() == 10u);
    CHECK(d.getStoppingPolicy().getTargetAccepted() == 1000u);
    CHECK(d.getStoppingPolicy().getMinAcceptedAtCap() == 40u);
  }
}

TEST_CASE("Sequential stopping is calibrated under the null, with Besag-Clifford, target and cap stops mixed",
          "[SequentialPermutation]")
{
  // Simulated null patterns: the real statistic and every accepted permutation's are i.i.d.
  // continuous, so the real one's rank is uniform. Each pattern's permutations are accepted with
  // a probability that varies across three groups, so the same run has Besag-Clifford and target
  // stops (every draw accepted), cap stops with enough accepted (about 100 of 2,000) and
  // untestable patterns (about 10 of 2,000). Exact null facts checked, for n accepted
  // permutations available (n = the target when it is reached):
  //   P(p <= h/l) = h/l for l <= n;  P(target or cap stop) = h/(n + 1), with the extreme count
  //   then uniform on 0..h-1;  P(p = 1) = 1/(h + 1).
  constexpr std::uint32_t h = 10, target = 200, cap = 2000, minAtCap = 20;
  constexpr int kPatterns = 6000;
  const double acceptance[3] = {1.0, 0.05, 0.005};
  std::mt19937_64 rng(20261210);
  std::uniform_real_distribution<double> u(0.0, 1.0);

  class Result
  {
  public:
    Result(int group, double p, PermutationTestStatus status, PermutationStopReason reason, std::uint32_t accepted,
           std::uint32_t greater)
      : mGroup(group), mP(p), mStatus(status), mReason(reason), mAccepted(accepted), mGreater(greater)
    {}
    int group() const { return mGroup; }
    double p() const { return mP; }
    bool tested() const { return mStatus == PermutationTestStatus::kTested; }
    PermutationStopReason reason() const { return mReason; }
    std::uint32_t accepted() const { return mAccepted; }
    std::uint32_t greater() const { return mGreater; }

  private:
    int mGroup;
    double mP;
    PermutationTestStatus mStatus;
    PermutationStopReason mReason;
    std::uint32_t mAccepted;
    std::uint32_t mGreater;
  };

  std::vector<Result> results;
  for (int i = 0; i < kPatterns; ++i)
    {
      const int group = i % 3;
      const double real = u(rng);
      SequentialPermutationTally t(SequentialStoppingPolicy(h, target, minAtCap), cap);
      while (!t.isStopped())
        {
          const bool accepted = u(rng) < acceptance[group];
          const double perm = u(rng);
          t.record(accepted, perm > real, false);
        }
      const auto o = t.makeOutcome<DecimalType>(9, DecimalType(real));
      results.emplace_back(group, o.getPValue().getAsDouble(), o.getStatus(), o.getStopReason(), o.getAccepted(),
                           o.getGreater());
    }

  auto share = [&](auto select, auto event) {
    double n = 0, k = 0;
    for (const auto& r : results)
      if (select(r))
        {
          ++n;
          k += event(r) ? 1 : 0;
        }
    return std::pair<double, double>(k / n, n);
  };
  // Within 4 binomial standard errors (fixed seed: the test is deterministic).
  auto near = [](std::pair<double, double> observed, double expected) {
    const double se = std::sqrt(expected * (1.0 - expected) / observed.second);
    return std::fabs(observed.first - expected) <= 4.0 * se + 1e-12;
  };

  SECTION("Every stop type occurs, untestable patterns included")
  {
    int bc = 0, tg = 0, capTested = 0, untestable = 0;
    for (const auto& r : results)
      {
        bc += r.reason() == PermutationStopReason::kBesagClifford;
        tg += r.reason() == PermutationStopReason::kTarget;
        capTested += r.reason() == PermutationStopReason::kCap && r.tested();
        untestable += !r.tested();
      }
    CHECK(bc > 1000);
    CHECK(tg > 50);
    CHECK(capTested > 50);
    CHECK(untestable > 500);
    // Untestable only at the cap.
    for (const auto& r : results)
      if (!r.tested())
        CHECK(r.reason() == PermutationStopReason::kCap);
  }
  SECTION("Pooled over the tested patterns: P(p <= h/l) = h/l at the Besag-Clifford values")
  {
    // l up to 60: every tested pattern of the two testable groups had at least 60 accepted
    // permutations available; the third group's tested patterns stopped by Besag-Clifford with
    // fewer than 20 accepted (p >= 0.5), and their share at these values is exact too.
    for (std::uint32_t l : {11u, 15u, 20u, 30u, 45u, 60u})
      {
        const double x = static_cast<double>(h) / l;
        const auto obs = share([](const Result& r) { return r.tested() && r.group() < 2; },
                               [&](const Result& r) { return r.p() <= x + 1e-7; });
        CHECK(near(obs, x));
      }
  }
  SECTION("Per stop type: target stops (group 1), with the extreme count uniform on 0..h-1")
  {
    const auto stopShare = share([](const Result& r) { return r.group() == 0; },
                                 [](const Result& r) { return r.reason() == PermutationStopReason::kTarget; });
    CHECK(near(stopShare, static_cast<double>(h) / (target + 1)));
    for (std::uint32_t k = 0; k < h; k += 3)
      CHECK(near(share([](const Result& r) { return r.reason() == PermutationStopReason::kTarget; },
                       [&](const Result& r) { return r.greater() == k; }),
                 1.0 / h));
  }
  SECTION("Per stop type: Besag-Clifford stops, P(p = 1) = 1/(h + 1)")
  {
    CHECK(near(share([](const Result& r) { return r.group() == 0; }, [](const Result& r) { return r.p() >= 1.0; }),
               1.0 / (h + 1)));
  }
  SECTION("Per stop type: tested cap stops (group 2), with the extreme count uniform on 0..h-1")
  {
    for (std::uint32_t k = 0; k < h; k += 3)
      CHECK(near(share([](const Result& r) { return r.group() == 1 && r.reason() == PermutationStopReason::kCap; },
                       [&](const Result& r) { return r.greater() == k; }),
                 1.0 / h));
  }
  SECTION("Pooled: no p-value value is anticonservative")
  {
    for (double x : {0.01, 0.02, 0.05, 0.1, 0.2, 0.5, 0.8})
      {
        const auto obs = share([](const Result& r) { return r.tested(); },
                               [&](const Result& r) { return r.p() <= x + 1e-7; });
        CHECK(obs.first <= x + 4.0 * std::sqrt(x * (1 - x) / obs.second));
      }
  }
}

// ---------------------------------------------------------------------------------------------
// On real backtests
// ---------------------------------------------------------------------------------------------

TEST_CASE("Sequential test: a pattern below the minimum is not permuted", "[SequentialPermutation]")
{
  auto security = qqq();
  const auto& series = *security->getTimeSeries();
  // A short range, where some pattern trades fewer than 9 times.
  auto last = series.getLastDate();
  auto first = series.getFirstDate();
  const DateRange shortRange(first, first + boost::gregorian::days(200));
  static auto all = getRandomPricePatterns();
  std::optional<PALPatternPtr> few;
  for (auto it = all->allPatternsBegin(); it != all->allPatternsEnd() && !few; ++it)
    if (backtested(security, *it, shortRange)->getNumTrades() < 9)
      few = *it;
  REQUIRE(few);
  (void)last;

  auto bt = backtested(security, *few, shortRange);
  SequentialPolicy<concurrency::SingleThreadExecutor> policy{std::optional<std::uint64_t>(kSeed),
                                                             SequentialTestParameters()};
  RecordingObserver observer;
  policy.attach(&observer);
  const auto o = policy.runPermutationTest(bt, 500, TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt));
  CHECK(o.getStatus() == PermutationTestStatus::kBelowMinimum);
  CHECK(o.getStopReason() == PermutationStopReason::kNone);
  CHECK(o.getDraws() == 0);
  CHECK(o.getPValue() == DecimalType(1));
  CHECK(o.getRealTrades() == bt->getNumTrades());
  CHECK(observer.statistics().empty());
}

TEST_CASE("Sequential test: the same outcome with one thread or a pool, and a larger cap repeats the draws",
          "[SequentialPermutation]")
{
  auto security = qqq();
  const auto patterns = tradingPatterns(security, fullRange(security), 9, 4);
  REQUIRE(patterns.size() == 4);
  const SequentialTestParameters parameters(0.25, 3, 60);
  for (const auto& pattern : patterns)
    {
      const auto serial = outcome<concurrency::SingleThreadExecutor>(security, pattern, 200, parameters);
      CHECK(serial.isTested());
      CHECK(serial.getDraws() > 0);
      CHECK(sameOutcome(outcome<concurrency::ThreadPoolExecutor<>>(security, pattern, 200, parameters), serial));
      CHECK(sameOutcome(outcome<concurrency::ThreadPoolExecutor<3>>(security, pattern, 200, parameters), serial));

      // A run to a smaller cap that stopped before its cap is the larger run's result.
      const auto small = outcome<concurrency::SingleThreadExecutor>(security, pattern, 40, parameters);
      if (small.getStopReason() != PermutationStopReason::kCap)
        CHECK(sameOutcome(small, serial));
      else
        CHECK(serial.getDraws() >= 40);
    }
}

TEST_CASE("Sequential test: real and permuted backtests are treated identically", "[SequentialPermutation]")
{
  // Every day of the series is the same, so every permutation is the series itself: each permuted
  // backtest must reproduce the real one's statistic and trade count exactly.
  auto security = identicalDaysSecurity(300);
  const DateRange range = fullRange(security);
  const auto patterns = tradingPatterns(security, range, 9, 3);
  REQUIRE_FALSE(patterns.empty());
  for (const auto& pattern : patterns)
    {
      auto bt = backtested(security, pattern, range);
      const DecimalType real = TotalLogReturnPolicy<DecimalType>::getPermutationTestStatistic(bt);
      SequentialPolicy<concurrency::SingleThreadExecutor> policy(std::optional<std::uint64_t>(kSeed),
                                                                 SequentialTestParameters(0.25, 2, 50));
      RecordingObserver observer;
      policy.attach(&observer);
      const auto o = policy.runPermutationTest(bt, 50, real);
      REQUIRE_FALSE(observer.statistics().empty());
      for (std::size_t i = 0; i < observer.statistics().size(); ++i)
        {
          CHECK(observer.statistics()[i].getAsDouble() == Catch::Approx(real.getAsDouble()).margin(1e-6));
          CHECK(observer.trades()[i] == bt->getNumTrades());
        }
      // Every permutation is accepted (same trade count) and none is far from the real statistic.
      CHECK(o.getAccepted() == o.getDraws());
      CHECK(o.isTested());
    }
}

TEST_CASE("Sequential test in the validation: only tested patterns reach the selection policy",
          "[SequentialPermutation]")
{
  auto security = qqq();
  const DateRange range = fullRange(security);
  // Eight patterns with at least 9 trades and eight below the minimum.
  static auto all = getRandomPricePatterns();
  auto subset = std::make_shared<PriceActionLabSystem>();
  std::size_t many = 0, few = 0;
  for (auto it = all->allPatternsBegin(); it != all->allPatternsEnd() && (many < 8 || few < 8); ++it)
    {
      const bool enough = backtested(security, *it, range)->getNumTrades() >= 9;
      if ((enough && many < 8) || (!enough && few < 8))
        {
          subset->addPattern(*it);
          ++(enough ? many : few);
        }
    }
  REQUIRE(many == 8);
  REQUIRE(few == 8);

  SequentialValidation validation(300, false, kOptions, std::optional<std::uint64_t>(kSeed),
                                  SequentialTestParameters(0.25, 5, 100));
  validation.runPermutationTests(security, subset, range, DecimalType("0.5"));
  const auto& outcomes = validation.getPermutationOutcomes();
  REQUIRE(outcomes.size() == 16);
  std::size_t tested = 0, below = 0;
  for (const auto& [strategy, o] : outcomes)
    {
      tested += o.isTested();
      below += o.getStatus() == PermutationTestStatus::kBelowMinimum;
    }
  CHECK(below == 8);
  CHECK(tested > 0);
  CHECK(validation.getAllTestedStrategies().size() == tested);
  // Survivors are tested patterns with p <= alpha.
  for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
    {
      bool found = false;
      for (const auto& [strategy, o] : outcomes)
        if (strategy == *it)
          {
            found = true;
            CHECK(o.isTested());
            CHECK(o.getPValue() <= DecimalType("0.5"));
          }
      CHECK(found);
    }
}
