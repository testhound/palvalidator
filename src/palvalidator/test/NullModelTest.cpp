// NullModelTest.cpp - the Unadjusted method's synthetic null model (--null-model): N1_MaxDestruction
// by default (Masters' method, as the other methods use), N0_PairedDay and N2_BlockDays for
// robustness checks.

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>

#include "BacktesterStrategy.h"
#include "DateRange.h"
#include "PolicyFactory.h"
#include "PolicyRegistration.h"
#include "Security.h"
#include "SyntheticNullModel.h"
#include "TestUtils.h"
#include "utils/ValidationTypes.h"

using namespace mkc_timeseries;
using palvalidator::utils::ValidationMethod;
using palvalidator::utils::describeNullModel;

TEST_CASE("Null model names: N0, N1, N2 or the full name, case ignored", "[NullModel]")
{
  CHECK(parseSyntheticNullModel("N1") == SyntheticNullModel::N1_MaxDestruction);
  CHECK(parseSyntheticNullModel("n1_maxdestruction") == SyntheticNullModel::N1_MaxDestruction);
  CHECK(parseSyntheticNullModel("N0") == SyntheticNullModel::N0_PairedDay);
  CHECK(parseSyntheticNullModel("N0_PairedDay") == SyntheticNullModel::N0_PairedDay);
  CHECK(parseSyntheticNullModel("n2") == SyntheticNullModel::N2_BlockDays);
  CHECK(parseSyntheticNullModel("N2_BlockDays") == SyntheticNullModel::N2_BlockDays);
  CHECK_FALSE(parseSyntheticNullModel("N3").has_value());
  CHECK_FALSE(parseSyntheticNullModel("").has_value());
  CHECK_FALSE(parseSyntheticNullModel("PairedDay").has_value());

  for (auto model : {SyntheticNullModel::N0_PairedDay, SyntheticNullModel::N1_MaxDestruction,
                     SyntheticNullModel::N2_BlockDays})
    CHECK(parseSyntheticNullModel(syntheticNullModelName(model)) == model);
}

TEST_CASE("The summary and report line: the Unadjusted method's model; N1 for the others", "[NullModel]")
{
  CHECK(describeNullModel(ValidationMethod::Unadjusted, SyntheticNullModel::N1_MaxDestruction) ==
        "N1_MaxDestruction (gaps and day shapes shuffled independently (Masters))");
  CHECK(describeNullModel(ValidationMethod::Unadjusted, SyntheticNullModel::N0_PairedDay) ==
        "N0_PairedDay (whole days shuffled: each gap stays with its day's shape)");
  CHECK(describeNullModel(ValidationMethod::Unadjusted, SyntheticNullModel::N2_BlockDays) ==
        "N2_BlockDays (blocks of whole days shuffled: keeps local volatility regimes)");
  for (auto method : {ValidationMethod::Masters, ValidationMethod::RomanoWolf, ValidationMethod::BenjaminiHochberg})
    CHECK(describeNullModel(method, SyntheticNullModel::N0_PairedDay) ==
          "N1_MaxDestruction (gaps and day shapes shuffled independently (Masters)), fixed for this method");
}

TEST_CASE("The output folder names N0 and N2; N1, the default, keeps the plain name", "[NullModel]")
{
  using palvalidator::utils::getValidationMethodDirectoryName;
  CHECK(getValidationMethodDirectoryName(ValidationMethod::Unadjusted, true) == "Unadjusted_SameDayExit_True");
  CHECK(getValidationMethodDirectoryName(ValidationMethod::Unadjusted, true, SyntheticNullModel::N1_MaxDestruction) ==
        "Unadjusted_SameDayExit_True");
  CHECK(getValidationMethodDirectoryName(ValidationMethod::Unadjusted, true, SyntheticNullModel::N0_PairedDay) ==
        "Unadjusted_SameDayExit_True_N0");
  CHECK(getValidationMethodDirectoryName(ValidationMethod::Unadjusted, false, SyntheticNullModel::N2_BlockDays) ==
        "Unadjusted_SameDayExit_False_N2");
  CHECK(getValidationMethodDirectoryName(ValidationMethod::Masters, false) == "Masters_SameDayExit_False");
}

TEST_CASE("The Unadjusted method runs with each null model", "[NullModel][PolicyFactory]")
{
  statistics::initializePolicyRegistry();
  auto series = readPALDataFile("QQQ.txt");
  auto security = std::make_shared<EquitySecurity<Num>>("QQQ", "Invesco QQQ", series);
  const DateRange oos(boost::gregorian::date(2021, 8, 20), boost::gregorian::date(2025, 3, 31));
  auto patterns = getPricePatterns("QQQ_IR_subset.txt");

  for (auto model : {SyntheticNullModel::N1_MaxDestruction, SyntheticNullModel::N0_PairedDay,
                     SyntheticNullModel::N2_BlockDays})
    {
      DYNAMIC_SECTION(syntheticNullModelName(model))
        {
          auto validation = statistics::PolicyFactory::createUnadjustedValidation(
            "RobustProfitFactorPolicy", 20, false, defaultStrategyOptions, model);
          validation->runPermutationTests(security, patterns, oos, Num("0.05"), false, false);
          const auto tested = validation->getAllTestedStrategies();
          REQUIRE_FALSE(tested.empty());
          for (const auto& [strategy, pValue] : tested)
            {
              CHECK(pValue > Num(0));
              CHECK(pValue <= Num(1));
            }
        }
    }
}
