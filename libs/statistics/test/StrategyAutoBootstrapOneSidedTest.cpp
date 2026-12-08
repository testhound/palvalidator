// StrategyAutoBootstrapOneSidedTest.cpp
//
// One-sided AutoCI runs: the tournament scores every candidate on its two-sided
// interval at the configured level, and the run then reports the winning
// method's one-sided bound, computed from the same replicates.

#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>

#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

#include "StrategyAutoBootstrap.h"
#include "TradingBootstrapFactory.h"
#include "AutoBootstrapSelector.h"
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
  void checkOneSidedMatchesTwoSidedScoring(RunFn run)
  {
    const AutoCIResult twoSided = run(IntervalType::TWO_SIDED, BootstrapAlgorithmsConfiguration());
    const AutoCIResult oneSided = run(IntervalType::ONE_SIDED_LOWER, BootstrapAlgorithmsConfiguration());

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
