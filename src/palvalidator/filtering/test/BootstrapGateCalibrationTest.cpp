// BootstrapGateCalibrationTest.cpp - calibration of the bootstrap gate on trades with no edge
// (pal-validation-pipeline-assessment.md, section 3.8).
//
// The bootstrap gate keeps a strategy only if the one-sided 95% lower bound on its per-bar
// geometric mean return is above 0 (FilteringPipeline, hurdle 1). The annualized-bound,
// profit-factor lower-bound and median profit-factor gates come after it. If the true geometric
// mean is 0, a correct 95% lower bound is above 0 in at most 5% of samples.
//
// The null population. Every closed trade of the QQQ test patterns is pooled (2,555 trades, 5,773
// bars), and each bar's log growth is shifted by the same amount so that the pool's per-bar mean
// log growth is exactly 0. The trades keep their real lengths and shapes (skew, profit-target and
// stop exits). Each repetition draws n trades at random from the pool, puts them in a backtested
// context's trade-level returns and runs BootstrapAnalysisStage with trade-level bootstrapping,
// as palvalidator does by default. A repetition passes if the lower bound is above 0; a stage
// exception (no trustworthy interval) counts as not passing, as the pipeline filters it out.
//
// The same check at 80% confidence must fail, so the check can see a lower bound that is too high.
//
// Measured with production settings (15,000 resamples), 1,000 repetitions per n:
//
//   trades n                    10      20      40
//   P(lower bound > 0)          0.054   0.058   0.052
//   P(all four gates pass)      0.045   0.046   0.047
//   stage exceptions            74      0       0
//
// The default test uses 2,000 resamples and 400 repetitions per n (about 45 s). The hidden test
// "[BootstrapGateCalibrationFull]" uses 15,000 and 1,000 (about 8 minutes); run it after changing
// the bootstrap stage, the interval methods or their selection.
#include <catch2/catch_test_macros.hpp>
#include <cmath>
#include <cstdint>
#include <memory>
#include <random>
#include <sstream>
#include <vector>

#include "filtering/FilteringTypes.h"
#include "filtering/stages/BacktestingStage.h"
#include "filtering/stages/BootstrapAnalysisStage.h"
#include "TradingBootstrapFactory.h"
#include "PalStrategy.h"
#include "Portfolio.h"
#include "Security.h"
#include "TestUtils.h"

using namespace palvalidator::filtering;
using namespace palvalidator::filtering::stages;
using namespace mkc_timeseries;
using palvalidator::bootstrap_cfg::BootstrapFactory;

namespace
{
  /// The bootstrap factory's master seed.
  constexpr std::uint64_t kBootstrapSeed = 12345;
  /// The seed of repetition draws for n trades is kDrawSeed + n.
  constexpr std::uint64_t kDrawSeed = 1000;
  /// Resamples and repetitions per trade count in the default test.
  constexpr unsigned int kDefaultResamples = 2000;
  constexpr std::size_t kDefaultRepetitions = 400;
  /// Resamples (palvalidator's default) and repetitions per trade count in the full (hidden) test.
  constexpr unsigned int kFullResamples = 15000;
  constexpr std::size_t kFullRepetitions = 1000;
  /// The gate's nominal level: a 95% one-sided lower bound.
  constexpr double kNominal = 0.05;
  /// Standard errors allowed.
  constexpr double kStandardErrors = 4.0;

  std::shared_ptr<Security<Num>> qqq()
  {
    static auto security = std::make_shared<EquitySecurity<Num>>("QQQ", "Test QQQ", getRandomPriceSeries());
    return security;
  }

  /// A context for the pattern over the whole QQQ series, after the backtesting stage.
  StrategyAnalysisContext backtestedContext(const PALPatternPtr& pattern)
  {
    auto security = qqq();
    const auto& ts = security->getTimeSeries();
    const DateRange all(ts->getFirstDate(), ts->getLastDate());
    auto portfolio = std::make_shared<Portfolio<Num>>("p");
    portfolio->addSecurity(security);
    StrategyAnalysisContext ctx(makePalStrategy<Num>("s", pattern, portfolio), security, all, all, TimeFrame::DAILY);
    std::ostringstream os;
    BacktestingStage().execute(ctx, os);
    return ctx;
  }

  /// Every closed trade of the QQQ test patterns, shifted so the pooled per-bar mean log growth is 0.
  std::vector<Trade<Num>> zeroGrowthPool()
  {
    std::vector<std::vector<double>> logTrades;
    double sum = 0.0;
    std::size_t bars = 0;
    const auto patterns = getRandomPricePatterns();
    for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
      for (const auto& trade : backtestedContext(*it).tradeLevelReturns)
        {
          std::vector<double> logs;
          for (const auto& r : trade.getDailyReturns())
            {
              logs.push_back(std::log(1.0 + r.getAsDouble()));
              sum += logs.back();
              ++bars;
            }
          logTrades.push_back(std::move(logs));
        }
    const double mean = sum / static_cast<double>(bars);
    std::vector<Trade<Num>> pool;
    for (const auto& logs : logTrades)
      {
        std::vector<Num> returns;
        for (double x : logs)
          returns.push_back(Num(std::exp(x - mean) - 1.0));
        pool.emplace_back(std::move(returns));
      }
    return pool;
  }

  /**
   * @brief How often the gate passed over the repetitions for one trade count.
   *
   * Built once from the counts and then only read.
   *
   * @param repetitions The number of repetitions.
   * @param boundPassed Repetitions whose geometric lower bound was above 0.
   * @param allGatesPassed Repetitions that also passed the profit-factor gates.
   */
  class GatePassRate
  {
  public:
    GatePassRate(std::size_t repetitions, std::size_t boundPassed, std::size_t allGatesPassed)
      : mRepetitions(repetitions), mBoundPassed(boundPassed), mAllGatesPassed(allGatesPassed)
    {}

    /**
     * @brief The share of repetitions whose geometric lower bound was above 0.
     * @return The share, in [0, 1].
     */
    double boundShare() const { return static_cast<double>(mBoundPassed) / static_cast<double>(mRepetitions); }

    /**
     * @brief The share of repetitions that passed all four gates (the annualized-bound gate taken at a zero hurdle).
     * @return The share, in [0, 1].
     */
    double allGatesShare() const
    {
      return static_cast<double>(mAllGatesPassed) / static_cast<double>(mRepetitions);
    }

    /**
     * @brief The largest share a correct 95% lower bound gives within sampling error.
     * @return kNominal plus kStandardErrors binomial standard errors.
     */
    double limit() const
    {
      return kNominal + kStandardErrors * std::sqrt(kNominal * (1.0 - kNominal) / static_cast<double>(mRepetitions));
    }

  private:
    std::size_t mRepetitions;
    std::size_t mBoundPassed;
    std::size_t mAllGatesPassed;
  };

  /// The gate's pass rate on n zero-growth trades drawn from the pool.
  GatePassRate passRate(const std::vector<Trade<Num>>& pool, const StrategyAnalysisContext& backtested,
                        std::size_t n, std::size_t repetitions, unsigned int resamples, const Num& confidence)
  {
    std::mt19937_64 rng(kDrawSeed + n);
    std::uniform_int_distribution<std::size_t> pick(0, pool.size() - 1);
    std::size_t boundPassed = 0, allGatesPassed = 0;
    for (std::size_t i = 0; i < repetitions; ++i)
      {
        StrategyAnalysisContext ctx = backtested;
        ctx.tradeLevelReturns.clear();
        for (std::size_t k = 0; k < n; ++k)
          ctx.tradeLevelReturns.push_back(pool[pick(rng)]);
        BootstrapFactory factory(kBootstrapSeed);
        BootstrapAnalysisStage stage(confidence, resamples, factory, /*performTradeLevelBootstrapping=*/true);
        std::ostringstream os;
        try
          {
            const auto result = stage.execute(ctx, os);
            const bool bound = result.lbGeoPeriod > Num(0);
            const bool profitFactor = result.lbProfitFactor.has_value() && *result.lbProfitFactor >= Num("1.0") &&
                                      result.medianProfitFactor.has_value() &&
                                      *result.medianProfitFactor >= Num("1.10");
            boundPassed += bound ? 1 : 0;
            allGatesPassed += bound && profitFactor ? 1 : 0;
          }
        catch (const palvalidator::BootstrapStageException&)
          {
            // No trustworthy interval: the pipeline filters the strategy out.
          }
      }
    return GatePassRate(repetitions, boundPassed, allGatesPassed);
  }

  void checkGateIsCalibrated(std::size_t repetitions, unsigned int resamples)
  {
    static const auto pool = zeroGrowthPool();
    const auto patterns = getRandomPricePatterns();
    const auto backtested = backtestedContext(*patterns->allPatternsBegin());
    for (std::size_t n : {10u, 20u, 40u})
      {
        const auto rate = passRate(pool, backtested, n, repetitions, resamples, Num("0.95"));
        INFO("n = " << n << ": P(LB > 0) " << rate.boundShare() << ", all gates " << rate.allGatesShare()
                    << ", limit " << rate.limit());
        CHECK(rate.boundShare() <= rate.limit());
        CHECK(rate.allGatesShare() <= rate.limit());
      }
  }

  void checkTooHighBoundFails(std::size_t repetitions, unsigned int resamples)
  {
    static const auto pool = zeroGrowthPool();
    const auto patterns = getRandomPricePatterns();
    const auto backtested = backtestedContext(*patterns->allPatternsBegin());
    const auto rate = passRate(pool, backtested, 20, repetitions, resamples, Num("0.80"));
    INFO("80% bound, n = 20: P(LB > 0) " << rate.boundShare() << ", limit " << rate.limit());
    CHECK(rate.boundShare() > rate.limit());
  }
}

TEST_CASE("Bootstrap gate calibration: the 95% geometric lower bound is above 0 in at most 5% of no-edge samples",
          "[BootstrapGateCalibration]")
{
  checkGateIsCalibrated(kDefaultRepetitions, kDefaultResamples);
}

TEST_CASE("Bootstrap gate calibration: the check detects a lower bound that is too high (80% confidence)",
          "[BootstrapGateCalibration]")
{
  checkTooHighBoundFails(kDefaultRepetitions, kDefaultResamples);
}

TEST_CASE("Bootstrap gate calibration, production settings: the 95% lower bound is calibrated",
          "[BootstrapGateCalibrationFull][.]")
{
  checkGateIsCalibrated(kFullRepetitions, kFullResamples);
}

TEST_CASE("Bootstrap gate calibration, production settings: the check detects an 80% bound",
          "[BootstrapGateCalibrationFull][.]")
{
  checkTooHighBoundFails(kFullRepetitions, kFullResamples);
}
