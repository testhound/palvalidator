// ExitRulesPropagationTest.cpp - every validation method builds its strategies with the exit
// rules it is given (same-day exits, maximum holding periods), DESIGN.md 9.2 / 8.10. Before step
// 9f only the Unadjusted method did; Masters, Romano-Wolf and Benjamini-Hochberg used the legacy
// defaults (no same-day exits, 8/8), and so did the survivors loaded in Bootstrap-only mode.

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "BacktesterStrategy.h"
#include "DateRange.h"
#include "PolicyFactory.h"
#include "PolicyRegistration.h"
#include "PolicyRegistry.h"
#include "Security.h"
#include "TestUtils.h"
#include "utils/OutputUtils.h"
#include "utils/StrategyRunOptions.h"

using namespace mkc_timeseries;
using statistics::PolicyFactory;

namespace
{
  constexpr const char* kPolicy = "RobustProfitFactorPolicy";
  constexpr unsigned long kPermutations = 10;

  struct Market
  {
    std::shared_ptr<Security<Num>> security;
    std::shared_ptr<PriceActionLabSystem> patterns;
    DateRange outOfSample;
  };

  const Market& qqq()
  {
    static const Market m = [] {
      auto series = readPALDataFile("QQQ.txt");
      auto security = std::make_shared<EquitySecurity<Num>>("QQQ", "Invesco QQQ", series);
      // The out-of-sample period of QQQ_config.txt.
      const DateRange oos(boost::gregorian::date(2021, 8, 20), boost::gregorian::date(2025, 3, 31));
      return Market{security, getPricePatterns("QQQ_IR_subset.txt"), oos};
    }();
    return m;
  }

  void requireOptions(const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies,
                      const StrategyOptions& expected, bool sameDayExits)
  {
    REQUIRE_FALSE(strategies.empty());
    for (const auto& s : strategies)
      {
        INFO(s->getStrategyName());
        CHECK(s->getStrategyOptions().getMaxHoldingPeriodLong() == expected.getMaxHoldingPeriodLong());
        CHECK(s->getStrategyOptions().getMaxHoldingPeriodShort() == expected.getMaxHoldingPeriodShort());
        CHECK(s->getStrategyOptions().isPyramidingEnabled() == expected.isPyramidingEnabled());
        CHECK(s->isSameDayExitsEnabled() == sameDayExits);
      }
  }

  std::vector<std::shared_ptr<PalStrategy<Num>>> testedStrategies(ValidationInterface& v)
  {
    const Market& m = qqq();
    v.runPermutationTests(m.security, m.patterns, m.outOfSample, Num("0.05"), false, false);
    std::vector<std::shared_ptr<PalStrategy<Num>>> result;
    // The Unadjusted method reports every pattern's outcome, tested or not (below the minimum,
    // untestable); getAllTestedStrategies holds only the tested ones.
    for (const auto& [strategy, outcome] : v.getPermutationOutcomes())
      result.push_back(strategy);
    if (!result.empty())
      return result;
    for (const auto& [strategy, pValue] : v.getAllTestedStrategies())
      result.push_back(strategy);
    return result;
  }

  using Factory = std::unique_ptr<ValidationInterface> (*)(bool, const StrategyOptions&);

  struct Method
  {
    const char* name;
    Factory withOptions;
    std::unique_ptr<ValidationInterface> (*legacy)();
  };

  const Method kMethods[] = {
    {"Masters",
     [](bool sd, const StrategyOptions& o) { return PolicyFactory::createMastersValidation(kPolicy, kPermutations, sd, o); },
     [] { return PolicyFactory::createMastersValidation(kPolicy, kPermutations); }},
    {"Romano-Wolf",
     [](bool sd, const StrategyOptions& o) { return PolicyFactory::createRomanoWolfValidation(kPolicy, kPermutations, sd, o); },
     [] { return PolicyFactory::createRomanoWolfValidation(kPolicy, kPermutations); }},
    {"Benjamini-Hochberg",
     [](bool sd, const StrategyOptions& o) {
       return PolicyFactory::createBenjaminiHochbergValidation(kPolicy, kPermutations, 0.1, sd, o);
     },
     [] { return PolicyFactory::createBenjaminiHochbergValidation(kPolicy, kPermutations, 0.1); }},
    {"Unadjusted",
     [](bool sd, const StrategyOptions& o) { return PolicyFactory::createUnadjustedValidation(kPolicy, kPermutations, sd, o); },
     [] { return PolicyFactory::createUnadjustedValidation(kPolicy, kPermutations); }},
  };
}

TEST_CASE("Every validation method builds its strategies with the given exit rules", "[ExitRules][PolicyFactory]")
{
  statistics::initializePolicyRegistry();
  const palvalidator::utils::StrategyRunOptions runOptions(true, 5, 12);
  const StrategyOptions options = runOptions.toStrategyOptions();

  for (const Method& method : kMethods)
    {
      DYNAMIC_SECTION(method.name << ": same-day exits, 5 / 12 bars")
        {
          auto validation = method.withOptions(runOptions.getSameDayExits(), options);
          requireOptions(testedStrategies(*validation), options, true);
        }
      DYNAMIC_SECTION(method.name << ": without options, the legacy defaults (no same-day exits, 8 / 8)")
        {
          auto validation = method.legacy();
          requireOptions(testedStrategies(*validation), defaultStrategyOptions, false);
        }
    }
}

TEST_CASE("Bootstrap-only mode loads the survivors with the given exit rules", "[ExitRules][OutputUtils]")
{
  const Market& m = qqq();
  const std::string file =
    (std::filesystem::temp_directory_path() / "palvalidator_exit_rules_survivors.txt").string();
  {
    auto validation = PolicyFactory::createUnadjustedValidation(kPolicy, kPermutations);
    palvalidator::utils::writePermutationTestSurvivors<Num>(testedStrategies(*validation), file);
  }
  const palvalidator::utils::StrategyRunOptions runOptions(true, 3, 7);
  const auto loaded = palvalidator::utils::loadPermutationTestSurvivors<Num>(
    file, m.security, runOptions.getSameDayExits(), runOptions.toStrategyOptions());
  requireOptions(loaded, runOptions.toStrategyOptions(), true);

  const auto legacy = palvalidator::utils::loadPermutationTestSurvivors<Num>(file, m.security);
  requireOptions(legacy, defaultStrategyOptions, false);
  std::filesystem::remove(file);
}

TEST_CASE("StrategyRunOptions describes the exit rules for the reports", "[ExitRules]")
{
  using palvalidator::utils::StrategyRunOptions;
  CHECK(StrategyRunOptions().describeExitRules() == "same-day exits no, max hold long 8, short 8");
  CHECK(StrategyRunOptions(true, 5, 12).describeExitRules() == "same-day exits yes, max hold long 5, short 12");
  CHECK(StrategyRunOptions(false, 0, 0).describeExitRules() == "same-day exits no, max hold long none, short none");
  // The default bundle builds the legacy defaultStrategyOptions.
  const StrategyOptions o = StrategyRunOptions().toStrategyOptions();
  CHECK(o.getMaxHoldingPeriodLong() == defaultStrategyOptions.getMaxHoldingPeriodLong());
  CHECK(o.getMaxHoldingPeriodShort() == defaultStrategyOptions.getMaxHoldingPeriodShort());
  CHECK(o.isPyramidingEnabled() == defaultStrategyOptions.isPyramidingEnabled());
}
