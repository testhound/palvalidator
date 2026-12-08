// StrategyAutoBootstrapOneSidedTest.cpp
//
// One-sided AutoCI runs: the tournament scores every candidate on its two-sided
// interval at the configured level, and the run then reports the winning
// method's one-sided bound, computed from the same replicates.
//
// Small trade samples: m-out-of-n does not take part in trade-level tournaments
// below kMOutOfNMinTradeSampleSize trades, and when every remaining method fails
// its gates the failure names the failed checks.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "StrategyAutoBootstrap.h"
#include "TradingBootstrapFactory.h"
#include "AutoBootstrapSelector.h"
#include "AutoBootstrapScoring.h"
#include "BootstrapException.h"
#include "StatUtils.h"
#include "StationaryMaskResamplers.h"
#include "TradeResampling.h"
#include "number.h"
#include "DummyBacktesterStrategy.h"
#include "Portfolio.h"
#include "Security.h"
#include "TimeSeriesEntry.h"
#include "TimeSeries.h"

namespace
{
  using Decimal = double;

  using palvalidator::analysis::BootstrapAlgorithmsConfiguration;
  using palvalidator::analysis::BootstrapConfiguration;
  using palvalidator::analysis::IntervalType;

  using GeoMeanSampler = mkc_timeseries::GeoMeanStat<Decimal>;
  using MaskResampler  = palvalidator::resampling::StationaryMaskValueResamplerAdapter<Decimal>;
  using BarAutoBootstrap =
    palvalidator::analysis::StrategyAutoBootstrap<Decimal, GeoMeanSampler, MaskResampler>;
  using BarFactory = typename BarAutoBootstrap::Factory;

  using Selector     = palvalidator::analysis::AutoBootstrapSelector<Decimal>;
  using AutoCIResult = typename Selector::Result;
  using Candidate    = typename AutoCIResult::Candidate;
  using MethodId     = typename AutoCIResult::MethodId;

  using DummyStrategy = mkc_timeseries::DummyBacktesterStrategy<Decimal>;
  using TradeT        = mkc_timeseries::Trade<Decimal>;

  /**
   * @brief Trade-level sampler: the geometric mean of the trades' flattened bar returns.
   */
  class TradeGeoMeanSampler
  {
  public:
    /**
     * @brief Reports that the geometric mean is not a ratio statistic.
     * @return false.
     */
    static constexpr bool isRatioStatistic()
    {
      return false;
    }

    /**
     * @brief The geometric mean's support.
     * @return The bar-level statistic's support.
     */
    mkc_timeseries::StatisticSupport support() const
    {
      return GeoMeanSampler{}.support();
    }

    /**
     * @brief Computes the statistic.
     * @param trades The (resampled) trades.
     * @return The geometric mean of their bar returns.
     */
    Decimal operator()(const std::vector<TradeT>& trades) const
    {
      mkc_timeseries::TradeFlatteningAdapter<Decimal> adapter(
        [](const std::vector<Decimal>& flat) -> Decimal { return GeoMeanSampler{}(flat); });
      return adapter(trades);
    }
  };

  using TradeAutoBootstrap =
    palvalidator::analysis::StrategyAutoBootstrap<Decimal,
                                                  TradeGeoMeanSampler,
                                                  mkc_timeseries::IIDResampler<TradeT>,
                                                  TradeT>;
  using TradeFactory = typename TradeAutoBootstrap::Factory;

  constexpr std::uint32_t kSeed = 20261208u;

  std::shared_ptr<mkc_timeseries::Portfolio<Decimal>> makePortfolio()
  {
    auto series = std::make_shared<mkc_timeseries::OHLCTimeSeries<Decimal>>(
      mkc_timeseries::TimeFrame::DAILY, mkc_timeseries::TradingVolume::SHARES);
    series->addEntry(mkc_timeseries::OHLCTimeSeriesEntry<Decimal>(
      boost::gregorian::date(2020, 1, 2), 100.0, 101.0, 99.0, 100.5, 1000000,
      mkc_timeseries::TimeFrame::DAILY));
    auto equity = std::make_shared<mkc_timeseries::EquitySecurity<Decimal>>(
      "MSFT", "Microsoft Corporation", series);
    auto portfolio = std::make_shared<mkc_timeseries::Portfolio<Decimal>>("Test Portfolio");
    portfolio->addSecurity(equity);
    return portfolio;
  }

  std::vector<Decimal> makeBarReturns()
  {
    std::vector<Decimal> r;
    for (int i = 0; i < 80; ++i)
      r.push_back(0.0006 + 0.008 * std::sin(0.9 * i) + 0.004 * std::cos(2.3 * i));
    return r;
  }

  std::vector<TradeT> makeTrades(std::size_t n)
  {
    std::vector<TradeT> trades;
    for (std::size_t i = 0; i < n; ++i)
    {
      const double x = static_cast<double>(i);
      trades.push_back(TradeT({0.004 + 0.012 * std::sin(1.7 * x), 0.002 - 0.006 * std::cos(0.8 * x)}));
    }
    return trades;
  }

  /**
   * @brief The trade-level method set the bootstrap stage uses: m-out-of-n, Percentile-T, BCa.
   */
  BootstrapAlgorithmsConfiguration tradeLevelMethods()
  {
    return BootstrapAlgorithmsConfiguration(false, false, false, true, true, true);
  }

  BootstrapAlgorithmsConfiguration onlyMethod(MethodId m)
  {
    return BootstrapAlgorithmsConfiguration(m == MethodId::Normal,
                                            m == MethodId::Basic,
                                            m == MethodId::Percentile,
                                            m == MethodId::MOutOfN,
                                            m == MethodId::PercentileT,
                                            m == MethodId::BCa);
  }

  const Candidate& candidateFor(const AutoCIResult& r, MethodId m)
  {
    for (const auto& c : r.getCandidates())
      if (c.getMethod() == m)
        return c;
    FAIL("no candidate for the method");
    return r.getChosenCandidate();
  }

  /**
   * @brief Checks that a one-sided run scores like the two-sided run and reports the
   *        winner's one-sided bound.
   */
  template <class RunFn>
  void checkOneSidedMatchesTwoSidedScoring(const BootstrapAlgorithmsConfiguration& methods, RunFn run)
  {
    const AutoCIResult twoSided = run(IntervalType::TWO_SIDED, methods);
    const AutoCIResult oneSided = run(IntervalType::ONE_SIDED_LOWER, methods);

    // The tournament is the same: same winner, same candidates, same scores.
    const MethodId winner = twoSided.getChosenMethod();
    REQUIRE(oneSided.getChosenMethod() == winner);
    REQUIRE(oneSided.getCandidates().size() == twoSided.getCandidates().size());
    for (std::size_t i = 0; i < twoSided.getCandidates().size(); ++i)
    {
      const Candidate& a = twoSided.getCandidates()[i];
      const Candidate& b = oneSided.getCandidates()[i];
      REQUIRE(b.getMethod() == a.getMethod());
      REQUIRE(b.getScore() == Catch::Approx(a.getScore()).epsilon(1e-12));
      if (a.getMethod() != winner)
      {
        // Losers keep the two-sided bounds they were scored on.
        REQUIRE(b.getLower() == Catch::Approx(a.getLower()).epsilon(1e-12));
        REQUIRE(b.getUpper() == Catch::Approx(a.getUpper()).epsilon(1e-12));
      }
    }

    // The reported bound is the winning method's own one-sided bound.
    const AutoCIResult winnerAlone = run(IntervalType::ONE_SIDED_LOWER, onlyMethod(winner));
    const Candidate& reported = oneSided.getChosenCandidate();
    REQUIRE(reported.getMethod() == winner);
    REQUIRE(reported.getLower() == Catch::Approx(winnerAlone.getChosenCandidate().getLower()).epsilon(1e-12));
    REQUIRE(candidateFor(oneSided, winner).getLower() == Catch::Approx(reported.getLower()).epsilon(1e-12));

    // A one-sided 95% lower bound sits above the two-sided 95% one.
    REQUIRE(reported.getLower() > twoSided.getChosenCandidate().getLower());
  }
}

TEST_CASE("One-sided bar-level run: scored on two-sided intervals, reports the winner's one-sided bound",
          "[StrategyAutoBootstrap][OneSided]")
{
  auto portfolio = makePortfolio();
  const auto returns = makeBarReturns();
  DummyStrategy strategy("OneSidedBar", portfolio, returns);

  checkOneSidedMatchesTwoSidedScoring(
    BootstrapAlgorithmsConfiguration(),
    [&](IntervalType type, const BootstrapAlgorithmsConfiguration& algos)
    {
      BarFactory factory(kSeed);
      const BootstrapConfiguration cfg(1000, 3, 0.95, 1, 0);
      BarAutoBootstrap autoBootstrap(factory, strategy, cfg, algos, GeoMeanSampler(), type);
      return autoBootstrap.run(returns);
    });
}

TEST_CASE("One-sided trade-level run: scored on two-sided intervals, reports the winner's one-sided bound",
          "[StrategyAutoBootstrap][OneSided][TradeLevel]")
{
  auto portfolio = makePortfolio();
  DummyStrategy strategy("OneSidedTrade", portfolio, makeBarReturns());
  const auto trades = makeTrades(30);

  checkOneSidedMatchesTwoSidedScoring(
    tradeLevelMethods(),
    [&](IntervalType type, const BootstrapAlgorithmsConfiguration& algos)
    {
      TradeFactory factory(kSeed);
      const BootstrapConfiguration cfg(1000, 1, 0.95, 1, 0, /*rescaleMOutOfN=*/true,
                                       /*enableTradeLevelBootstrapping=*/true);
      TradeAutoBootstrap autoBootstrap(factory, strategy, cfg, algos, TradeGeoMeanSampler(), type);
      return autoBootstrap.run(trades);
    });
}

TEST_CASE("Candidate::withBounds replaces only the bounds", "[AutoCIResult][OneSided]")
{
  const Candidate c(MethodId::MOutOfN, 0.5, 0.1, 0.9, 0.95, 30, 1000, 0, 990, 10,
                    0.2, 0.3, 0.48, 0.1, 1.2, 0.01, 0.02, 0.03, 0.0, 0.0, 0.0,
                    /*score=*/1.5, /*candidate_id=*/7, /*rank=*/1, /*is_chosen=*/true,
                    true, true, /*excessiveBias=*/true, /*excessBias=*/0.4, true);

  const Candidate d = c.withBounds(0.2, 0.8);

  REQUIRE(d.getLower() == Catch::Approx(0.2));
  REQUIRE(d.getUpper() == Catch::Approx(0.8));
  REQUIRE(d.getMethod() == MethodId::MOutOfN);
  REQUIRE(d.getMean() == Catch::Approx(0.5));
  REQUIRE(d.getN() == 30);
  REQUIRE(d.getScore() == Catch::Approx(1.5));
  REQUIRE(d.getCandidateId() == 7);
  REQUIRE(d.isChosen());
  REQUIRE(d.getExcessiveBias());
  REQUIRE(d.getExcessBias() == Catch::Approx(0.4));
}

TEST_CASE("AutoBootstrapSelector::mOutOfNHaircutLowerBound", "[AutoBootstrapSelector][OneSided]")
{
  using ::AutoBootstrapConfiguration::kMOutOfNHaircutScale;
  using ::AutoBootstrapConfiguration::kMOutOfNMaxHaircutFraction;

  // Uncapped: lower − |lower| · excess · scale.
  REQUIRE(Selector::mOutOfNHaircutLowerBound(0.10, 0.3) ==
          Catch::Approx(0.10 - 0.10 * 0.3 * kMOutOfNHaircutScale));
  REQUIRE(Selector::mOutOfNHaircutLowerBound(-0.10, 0.3) ==
          Catch::Approx(-0.10 - 0.10 * 0.3 * kMOutOfNHaircutScale));
  // Capped.
  REQUIRE(Selector::mOutOfNHaircutLowerBound(0.10, 1000.0) ==
          Catch::Approx(0.10 - 0.10 * kMOutOfNMaxHaircutFraction));
  REQUIRE(Selector::mOutOfNHaircutLowerBound(0.10, 0.0) == Catch::Approx(0.10));
}

// -----------------------------------------------------------------------------
// m-out-of-n below kMOutOfNMinTradeSampleSize trades, and named gate failures
// -----------------------------------------------------------------------------

namespace
{
  bool hasCandidate(const AutoCIResult& r, MethodId m)
  {
    for (const auto& c : r.getCandidates())
      if (c.getMethod() == m)
        return true;
    return false;
  }

  Candidate makeBca(double z0, double accel, double skew, std::size_t n)
  {
    return Candidate(MethodId::BCa, 0.010, 0.002, 0.018, 0.95, n, 1000, 0, 1000, 0,
                     0.004, skew, 0.010, 0.0, 1.0, 0.0, 0.0, 0.0, z0, accel, 0.0);
  }
}

TEST_CASE("m-out-of-n threshold is Percentile-T's", "[StrategyAutoBootstrap][SmallN]")
{
  STATIC_REQUIRE(AutoBootstrapConfiguration::kMOutOfNMinTradeSampleSize == 20);
  STATIC_REQUIRE(AutoBootstrapConfiguration::kMOutOfNMinTradeSampleSize ==
                 AutoBootstrapConfiguration::kPercentileTMinSampleSize);
}

TEST_CASE("Trade-level tournaments run m-out-of-n only from 20 trades",
          "[StrategyAutoBootstrap][SmallN][TradeLevel]")
{
  auto portfolio = makePortfolio();
  DummyStrategy strategy("SmallN", portfolio, makeBarReturns());

  auto runTrades = [&](std::size_t n, std::ostream* log)
  {
    TradeFactory factory(kSeed);
    const BootstrapConfiguration cfg(1000, 1, 0.95, 1, 0, true, true);
    TradeAutoBootstrap autoBootstrap(factory, strategy, cfg, tradeLevelMethods(),
                                     TradeGeoMeanSampler(), IntervalType::ONE_SIDED_LOWER);
    return autoBootstrap.run(makeTrades(n), log);
  };

  SECTION("19 trades: m-out-of-n is skipped and logged; BCa decides")
  {
    std::ostringstream log;
    const AutoCIResult r = runTrades(19, &log);
    REQUIRE_FALSE(hasCandidate(r, MethodId::MOutOfN));
    REQUIRE(r.getChosenMethod() == MethodId::BCa);
    REQUIRE(log.str().find("MOutOfN skipped: n=19 trades") != std::string::npos);
  }

  SECTION("20 trades: m-out-of-n competes")
  {
    const AutoCIResult r = runTrades(20, nullptr);
    REQUIRE(hasCandidate(r, MethodId::MOutOfN));
  }
}

TEST_CASE("Bar-level tournaments keep m-out-of-n below 20 observations",
          "[StrategyAutoBootstrap][SmallN]")
{
  auto portfolio = makePortfolio();
  std::vector<Decimal> returns = makeBarReturns();
  returns.resize(15);
  DummyStrategy strategy("SmallNBar", portfolio, returns);

  BarFactory factory(kSeed);
  const BootstrapConfiguration cfg(1000, 3, 0.95, 1, 0);
  BarAutoBootstrap autoBootstrap(factory, strategy, cfg, BootstrapAlgorithmsConfiguration(),
                                 GeoMeanSampler(), IntervalType::ONE_SIDED_LOWER);
  REQUIRE(hasCandidate(autoBootstrap.run(returns), MethodId::MOutOfN));
}

TEST_CASE("Below 20 trades there is no fallback when BCa fails its gates",
          "[StrategyAutoBootstrap][SmallN][TradeLevel]")
{
  // 7 trades: BCa fails its n >= kBcaMinSampleSize (8) gate, Percentile-T and
  // m-out-of-n do not run, so the tournament fails and names BCa's check.
  auto portfolio = makePortfolio();
  DummyStrategy strategy("NoFallback", portfolio, makeBarReturns());
  TradeFactory factory(kSeed);
  const BootstrapConfiguration cfg(1000, 1, 0.95, 1, 0, true, true);
  TradeAutoBootstrap autoBootstrap(factory, strategy, cfg, tradeLevelMethods(),
                                   TradeGeoMeanSampler(), IntervalType::ONE_SIDED_LOWER);

  try
  {
    autoBootstrap.run(makeTrades(7));
    FAIL("expected the tournament to fail");
  }
  catch (const palvalidator::StrategyAutoBootstrapException& ex)
  {
    REQUIRE(ex.getReason() == palvalidator::StrategyAutoBootstrapException::Reason::AllGatesFailed);
    REQUIRE(ex.getDetail() == "no reliable interval: BCa n < 8, n = 7");
  }
}

TEST_CASE("CandidateGateKeeper::failedGates names each failed gate with its value",
          "[AutoBootstrapSelector][GateKeeper][SmallN]")
{
  using RawComponents = palvalidator::analysis::detail::RawComponents;
  const palvalidator::analysis::detail::CandidateGateKeeper<Decimal> gatekeeper;
  const RawComponents raw(0.0, 0.0, 0.0, 0.0, 0.0, 0.0);

  SECTION("A BCa candidate inside every gate has none")
  {
    const Candidate c = makeBca(0.1, 0.05, 1.0, 30).withScore(1.0);
    REQUIRE(gatekeeper.failedGates(c, raw).empty());
    REQUIRE(gatekeeper.isBcaCandidateValid(c, raw));
  }

  SECTION("Several failed BCa gates are listed in gate order")
  {
    const Candidate c = makeBca(0.7, 0.05, 3.6, 9).withScore(1.0);
    const std::vector<std::string> failed = gatekeeper.failedGates(c, raw);
    REQUIRE(failed == std::vector<std::string>{"|z0| 0.7 > 0.6", "|skew| 3.6 > 3"});
    REQUIRE_FALSE(gatekeeper.isBcaCandidateValid(c, raw));
  }

  SECTION("Percentile-T below 20 observations")
  {
    const Candidate c(MethodId::PercentileT, 0.010, 0.002, 0.018, 0.95, 12, 1000, 100, 1000, 0,
                      0.004, 0.5, 0.010, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 1.0);
    REQUIRE(gatekeeper.failedGates(c, raw) == std::vector<std::string>{"n < 20"});
    REQUIRE_FALSE(gatekeeper.isCommonCandidateValid(c, raw));
  }
}

TEST_CASE("select() names the failed check when every candidate is gated out",
          "[AutoBootstrapSelector][SmallN]")
{
  const std::vector<Candidate> candidates{makeBca(0.1, 0.05, 3.6, 9)};
  try
  {
    Selector::select(candidates);
    FAIL("expected select() to throw");
  }
  catch (const palvalidator::StrategyAutoBootstrapException& ex)
  {
    REQUIRE(ex.getDetail() == "no reliable interval: BCa |skew| 3.6 > 3, n = 9");

    // The stage exception's message, which becomes the strategy's failure
    // reason, carries the named check.
    const palvalidator::BootstrapStageException stage(ex, "S (trade-level PF)");
    REQUIRE(std::string(stage.what()) ==
            "Bootstrap stage could not produce a confidence interval for S (trade-level PF)"
            " — no reliable interval: BCa |skew| 3.6 > 3, n = 9");
  }
}
