// HoldoutTest.cpp - the holdout decision, its plan, its read log
// (pal-validation-pipeline-assessment.md, section 3.1).
//
// The calibration case checks the decision's t-test on trades with no edge. Every closed trade of
// the QQQ test patterns is pooled and each trade's log return is shifted by the same amount, so
// the pool's mean trade log return is exactly 0; the trades keep their real shapes (profit-target
// and stop exits, skew). Each repetition draws n trades at random, and the t-test must find the
// mean above 0 in at most 5% of repetitions (plus 4 standard errors).
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <random>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

#include "filtering/FilteringTypes.h"
#include "filtering/stages/BacktestingStage.h"
#include "holdout/HoldoutDecision.h"
#include "holdout/HoldoutPlan.h"
#include "holdout/HoldoutReadLog.h"
#include "PalStrategy.h"
#include "Portfolio.h"
#include "Security.h"
#include "TestUtils.h"

using Catch::Approx;
using namespace palvalidator::holdout;

namespace
{
  /// Five trades: mean 0.009, standard deviation 0.0167332, t = 1.20268, p = 0.147711 (scipy).
  const std::vector<double> kMixedTrades{0.02, -0.01, 0.03, 0.01, -0.005};
  /// Six winning trades: t = 6.04743, p = 0.000891083 (scipy); annualized over 1 year 17.351%.
  const std::vector<double> kWinningTrades{0.03, 0.02, 0.04, 0.01, 0.025, 0.035};

  /// A fresh directory for a read log.
  std::filesystem::path freshDirectory(const std::string& name)
  {
    const auto dir = std::filesystem::temp_directory_path() /
                     ("palvalidator_holdout_test_" + name + "_" +
                      std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
  }

  HoldoutRead makeRead(const std::string& symbol, const std::string& first, const std::string& last,
                       std::optional<double> pValue, const std::string& verdict)
  {
    return HoldoutRead("2027-01-01T10:00:00", symbol, "0f43364a13307a79", first, last, "00000000deadbeef", 12, 40,
                       pValue, 0.1234, 0.0925, verdict);
  }
}

TEST_CASE("HoldoutDecision: t-test and annualized return match independent values", "[Holdout]")
{
  const HoldoutDecision decision(kMixedTrades, 0.5, 0.08, 0.05);
  REQUIRE(decision.getTradeCount() == 5);
  REQUIRE(decision.getMeanLogReturn() == Approx(0.009).epsilon(1e-12));
  REQUIRE(decision.getStdDev() == Approx(0.01673320053068151).epsilon(1e-12));
  REQUIRE(decision.getTStatistic().has_value());
  REQUIRE(*decision.getTStatistic() == Approx(1.2026755886059097).epsilon(1e-10));
  REQUIRE(*decision.getPValue() == Approx(0.1477112215278775).epsilon(1e-8));
  REQUIRE(decision.getAnnualizedReturn() == Approx(0.09417428370521036).epsilon(1e-12));
  // Above the hurdle but not significant: FAIL.
  REQUIRE(decision.clearsHurdle());
  REQUIRE_FALSE(decision.isSignificant());
  REQUIRE(decision.getVerdict() == HoldoutVerdict::Fail);
  REQUIRE(decision.getReason().find("not significant") != std::string::npos);
}

TEST_CASE("HoldoutDecision: passes only if significant and above the hurdle", "[Holdout]")
{
  SECTION("Significant and above the hurdle")
  {
    const HoldoutDecision decision(kWinningTrades, 1.0, 0.0925, 0.05);
    REQUIRE(*decision.getTStatistic() == Approx(6.047431568147635).epsilon(1e-10));
    REQUIRE(*decision.getPValue() == Approx(0.0008910827437651472).epsilon(1e-6));
    REQUIRE(decision.getAnnualizedReturn() == Approx(0.17351087099181023).epsilon(1e-12));
    REQUIRE(decision.getVerdict() == HoldoutVerdict::Pass);
    REQUIRE(verdictText(decision.getVerdict()) == "PASS");
  }
  SECTION("Significant but not above the hurdle")
  {
    // The same trades over 3 years: expm1(0.16 / 3) = 5.48%.
    const HoldoutDecision decision(kWinningTrades, 3.0, 0.0925, 0.05);
    REQUIRE(decision.isSignificant());
    REQUIRE_FALSE(decision.clearsHurdle());
    REQUIRE(decision.getVerdict() == HoldoutVerdict::Fail);
    REQUIRE(decision.getReason().find("not above the hurdle") != std::string::npos);
  }
  SECTION("A p-value equal to alpha is significant")
  {
    const HoldoutDecision reference(kMixedTrades, 0.5, 0.08, 0.05);
    const HoldoutDecision decision(kMixedTrades, 0.5, 0.08, *reference.getPValue());
    REQUIRE(decision.isSignificant());
    REQUIRE(decision.getVerdict() == HoldoutVerdict::Pass);
  }
  SECTION("A losing holdout is never significant")
  {
    const HoldoutDecision decision({-0.02, 0.01, -0.03, -0.01}, 1.0, 0.0, 0.05);
    REQUIRE(*decision.getPValue() > 0.5);
    REQUIRE(decision.getVerdict() == HoldoutVerdict::Fail);
  }
}

TEST_CASE("HoldoutDecision: too few or identical trades are INSUFFICIENT DATA", "[Holdout]")
{
  for (const auto& trades : {std::vector<double>{}, std::vector<double>{0.05}, std::vector<double>{0.01, 0.01, 0.01}})
    {
      const HoldoutDecision decision(trades, 1.0, 0.0, 0.05);
      REQUIRE(decision.getVerdict() == HoldoutVerdict::InsufficientData);
      REQUIRE(verdictText(decision.getVerdict()) == "INSUFFICIENT DATA");
      REQUIRE_FALSE(decision.getPValue().has_value());
      REQUIRE_FALSE(decision.isSignificant());
    }
  REQUIRE_THROWS_AS(HoldoutDecision(kMixedTrades, 0.0, 0.08, 0.05), std::invalid_argument);
  REQUIRE_THROWS_AS(HoldoutDecision(kMixedTrades, 1.0, 0.08, 1.0), std::invalid_argument);
  REQUIRE_THROWS_AS(HoldoutDecision(kMixedTrades, 1.0, 0.08, 0.0), std::invalid_argument);
}

TEST_CASE("HoldoutPlan: detectable edge and power match independent values", "[Holdout]")
{
  // 10 trades a year over 3 years: 30 expected trades (values from scipy).
  const HoldoutPlan plan(kMixedTrades, 10.0, 3.0, 0.05, 0.80);
  REQUIRE(plan.isDefined());
  REQUIRE(plan.getExpectedTradeCount() == Approx(30.0));
  REQUIRE(plan.getOosTradeCount() == 5);
  REQUIRE(plan.getOosAnnualizedReturn() == Approx(std::expm1(0.09)));
  REQUIRE(plan.getDetectablePerTradeLogEdge() == Approx(0.007596306174638508).epsilon(1e-6));
  REQUIRE(plan.getDetectableAnnualizedReturn() == Approx(0.07892271990015652).epsilon(1e-6));
  REQUIRE(plan.getPowerAtOosEdge() == Approx(0.903385813998534).epsilon(1e-6));

  SECTION("Undefined with too few trades, no spread or too short a holdout")
  {
    REQUIRE_FALSE(HoldoutPlan({0.01}, 10.0, 3.0, 0.05, 0.8).isDefined());
    REQUIRE_FALSE(HoldoutPlan({0.01, 0.01}, 10.0, 3.0, 0.05, 0.8).isDefined());
    REQUIRE_FALSE(HoldoutPlan(kMixedTrades, 1.0, 1.5, 0.05, 0.8).isDefined());
    REQUIRE_THROWS_AS(HoldoutPlan({0.01}, 10.0, 3.0, 0.05, 0.8).getDetectablePerTradeLogEdge(), std::logic_error);
    REQUIRE_THROWS_AS(HoldoutPlan({0.01}, 10.0, 3.0, 0.05, 0.8).getPowerAtOosEdge(), std::logic_error);
  }
  SECTION("Bad arguments throw")
  {
    REQUIRE_THROWS_AS(HoldoutPlan(kMixedTrades, 10.0, 3.0, 0.0, 0.8), std::invalid_argument);
    REQUIRE_THROWS_AS(HoldoutPlan(kMixedTrades, 10.0, 3.0, 0.05, 1.0), std::invalid_argument);
    REQUIRE_THROWS_AS(HoldoutPlan(kMixedTrades, -1.0, 3.0, 0.05, 0.8), std::invalid_argument);
    REQUIRE_THROWS_AS(HoldoutPlan(kMixedTrades, 10.0, -3.0, 0.05, 0.8), std::invalid_argument);
  }
}

TEST_CASE("HoldoutReadLog: records reads and finds the ones that overlap", "[Holdout]")
{
  const auto dir = freshDirectory("log");
  const HoldoutReadLog log(dir / "XLI_holdout_reads.txt");

  REQUIRE(log.findEarlierReads("XLI", "20240102", "20261208").empty());

  log.record(makeRead("XLI", "20240102", "20261208", 0.0123456789, "PASS"));
  log.record(makeRead("SPY", "20240102", "20261208", 0.5, "FAIL"));
  log.record(makeRead("XLI", "20200102", "20231229", std::nullopt, "INSUFFICIENT DATA"));

  SECTION("The header is written once, then one row per read")
  {
    std::ifstream in(log.getFile());
    std::string line;
    std::vector<std::string> lines;
    while (std::getline(in, line))
      lines.push_back(line);
    REQUIRE(lines.size() == 4);
    REQUIRE(lines[0] == HoldoutReadLog::kHeader);
  }
  SECTION("Only reads of the same symbol that overlap the period are found, with their fields")
  {
    const auto reads = log.findEarlierReads("XLI", "20240102", "20261208");
    REQUIRE(reads.size() == 1);
    const auto& read = reads.front();
    REQUIRE(read.getTime() == "2027-01-01T10:00:00");
    REQUIRE(read.getDataContentHash() == "0f43364a13307a79");
    REQUIRE(read.getPatternsHash() == "00000000deadbeef");
    REQUIRE(read.getPatternCount() == 12);
    REQUIRE(read.getTradeCount() == 40);
    REQUIRE(*read.getPValue() == Approx(0.0123456789));
    REQUIRE(read.getAnnualizedReturn() == Approx(0.1234));
    REQUIRE(read.getHurdle() == Approx(0.0925));
    REQUIRE(read.getVerdict() == "PASS");
  }
  SECTION("A period overlapping both XLI reads finds both; a read without a p-value keeps none")
  {
    const auto reads = log.findEarlierReads("XLI", "20231201", "20240110");
    REQUIRE(reads.size() == 2);
    REQUIRE_FALSE(reads[1].getPValue().has_value());
    REQUIRE(reads[1].getVerdict() == "INSUFFICIENT DATA");
  }
  SECTION("Periods that only touch the ends")
  {
    REQUIRE(log.findEarlierReads("XLI", "20261208", "20270630").size() == 1);
    REQUIRE(log.findEarlierReads("XLI", "20261209", "20270630").empty());
    // A date-time inside a date's day overlaps it.
    REQUIRE(log.findEarlierReads("XLI", "20261208T153000", "20261231T160000").size() == 1);
  }
  SECTION("A malformed row is an error naming the line")
  {
    {
      std::ofstream out(log.getFile(), std::ios::app);
      out << "2027-01-02T10:00:00\tXLI\tonly three columns\n";
    }
    try
      {
        log.findEarlierReads("XLI", "20240102", "20261208");
        FAIL("a malformed row was accepted");
      }
    catch (const std::runtime_error& e)
      {
        REQUIRE(std::string(e.what()).find("line 5") != std::string::npos);
      }
  }
  std::filesystem::remove_all(dir);
}

TEST_CASE("Holdout hashes: FNV-1a 64 and the pattern set's hash", "[Holdout]")
{
  // The FNV-1a 64 reference values.
  REQUIRE(fnv1a64Hex("") == "cbf29ce484222325");
  REQUIRE(fnv1a64Hex("a") == "af63dc4c8601ec8c");
  REQUIRE(fnv1a64Hex("foobar") == "85944171f73967e8");
  // The pattern set's hash does not depend on the order; it does on the patterns.
  REQUIRE(patternSetHash({"p1", "p2", "p3"}) == patternSetHash({"p3", "p1", "p2"}));
  REQUIRE(patternSetHash({"p1", "p2"}) != patternSetHash({"p1", "p3"}));
  REQUIRE(patternSetHash({"p1", "p2"}) == fnv1a64Hex("p1\np2\n"));
}

namespace
{
  using namespace mkc_timeseries;
  using Num = num::DefaultNumber;

  /// Repetitions per trade count.
  constexpr std::size_t kRepetitions = 20000;
  /// The seed of the draws for n trades is kDrawSeed + n.
  constexpr std::uint64_t kDrawSeed = 2000;
  constexpr double kNominal = 0.05;
  constexpr double kStandardErrors = 4.0;

  /// Every closed trade's log return over the whole QQQ test series, shifted to a mean of 0.
  std::vector<double> zeroMeanTradePool()
  {
    auto security = std::make_shared<EquitySecurity<Num>>("QQQ", "Test QQQ", getRandomPriceSeries());
    const auto& ts = security->getTimeSeries();
    const DateRange all(ts->getFirstDate(), ts->getLastDate());
    std::vector<double> pool;
    const auto patterns = getRandomPricePatterns();
    for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
      {
        auto portfolio = std::make_shared<Portfolio<Num>>("p");
        portfolio->addSecurity(security);
        palvalidator::filtering::StrategyAnalysisContext ctx(makePalStrategy<Num>("s", *it, portfolio), security, all,
                                                             all, TimeFrame::DAILY);
        std::ostringstream os;
        palvalidator::filtering::stages::BacktestingStage().execute(ctx, os);
        for (const auto& trade : ctx.tradeLevelReturns)
          {
            double logReturn = 0.0;
            for (const auto& r : trade.getDailyReturns())
              logReturn += std::log1p(r.getAsDouble());
            pool.push_back(logReturn);
          }
      }
    double mean = 0.0;
    for (double x : pool)
      mean += x;
    mean /= static_cast<double>(pool.size());
    for (double& x : pool)
      x -= mean;
    return pool;
  }
}

TEST_CASE("HoldoutDecision: the t-test finds an edge in at most 5% of trade samples with none", "[Holdout]")
{
  static const auto pool = zeroMeanTradePool();
  REQUIRE(pool.size() > 1000);
  for (std::size_t n : {10u, 20u, 40u, 80u})
    {
      std::mt19937_64 rng(kDrawSeed + n);
      std::uniform_int_distribution<std::size_t> pick(0, pool.size() - 1);
      std::size_t significant = 0;
      for (std::size_t i = 0; i < kRepetitions; ++i)
        {
          std::vector<double> sample(n);
          for (auto& x : sample)
            x = pool[pick(rng)];
          if (HoldoutDecision(sample, 1.0, 0.0, kNominal).isSignificant())
            ++significant;
        }
      const double share = static_cast<double>(significant) / static_cast<double>(kRepetitions);
      const double limit = kNominal + kStandardErrors * std::sqrt(kNominal * (1.0 - kNominal) / kRepetitions);
      INFO("n = " << n << ": P(p <= 0.05) = " << share << ", limit " << limit << ", pool " << pool.size());
      CHECK(share <= limit);
    }
}
