// PolicySelectorTest.cpp - the permutation-test policy menu, its default, and what a choice may be
// (DESIGN.md 8.13).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "PolicyConfiguration.h"
#include "PolicyFactory.h"
#include "PolicyRegistration.h"
#include "PolicyRegistry.h"
#include "PolicySelector.h"

using namespace palvalidator;
using namespace statistics;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
  struct Registry
  {
    Registry()
    {
      PolicyRegistry::clear();
      PolicyFactory::clear();
      initializePolicyRegistry();
    }
    ~Registry()
    {
      PolicyRegistry::clear();
      PolicyFactory::clear();
    }
  };

  PolicyConfiguration repositoryFile()
  {
    PolicyConfiguration c;
    REQUIRE(c.loadFromFile(PALVALIDATOR_POLICIES_FILE));
    return c;
  }

  /// The repository's file with its "default" value replaced (or the line removed).
  PolicyConfiguration withDefault(const std::string& replacement)
  {
    std::ifstream in(PALVALIDATOR_POLICIES_FILE);
    std::stringstream text;
    text << in.rdbuf();
    const std::string edited = std::regex_replace(text.str(), std::regex("\"default\": \"[A-Za-z]+\","), replacement);
    const fs::path file = fs::temp_directory_path() / "palvalidator_policy_selector_test.json";
    std::ofstream(file) << edited;
    PolicyConfiguration c;
    REQUIRE(c.loadFromFile(file.string()));
    fs::remove(file);
    return c;
  }

  const std::vector<std::string> kMenu = {
    "AllHighResLogPFPolicy",           "BootStrappedLogProfitFactorPolicy",
    "BootStrappedProfitFactorPolicy",  "BootStrappedProfitabilityPFPolicy",
    "BootStrappedSharpeRatioPolicy",
    "GatedPerformanceScaledPalPolicy", "GeoMeanPolicy",
    "MeanLogReturnPolicy",             "RobustProfitFactorPolicy"};
}

TEST_CASE("The menu: the file's enabled policies by class name; the default is number 2", "[PolicySelector]")
{
  Registry r;
  const PolicyConfiguration config = repositoryFile();
  const auto menu = PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &config);
  CHECK(menu == kMenu);
  CHECK(PolicySelector::defaultPolicy(config, menu) == "BootStrappedLogProfitFactorPolicy");
  CHECK(PolicySelector::describe("BootStrappedLogProfitFactorPolicy") ==
        "Regularized Log Profit Factor [BootStrappedLogProfitFactorPolicy]");
  CHECK(PolicySelector::describe("BootStrappedSharpeRatioPolicy") ==
        "Sharpe Ratio of Log Returns [BootStrappedSharpeRatioPolicy]");
  // The built-in defaults (no file found) have the same menu and default.
  const PolicyConfiguration builtIn = PolicyConfiguration::createDefault();
  const auto builtInMenu = PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &builtIn);
  CHECK(builtInMenu == kMenu);
  CHECK(PolicySelector::defaultPolicy(builtIn, builtInMenu) == "BootStrappedLogProfitFactorPolicy");
}

TEST_CASE("The configured default must be given, registered and offered", "[PolicySelector]")
{
  Registry r;
  const auto available = PolicyRegistry::getAvailablePolicies();
  auto check = [&](const PolicyConfiguration& c, const std::string& expected) {
    const auto menu = PolicySelector::menuPolicies(available, &c);
    CHECK_THROWS_WITH(PolicySelector::defaultPolicy(c, menu), ContainsSubstring(expected));
  };
  check(withDefault(""), "has no \"default\"");
  check(withDefault("\"default\": \"NoSuchPolicy\","), "NoSuchPolicy is not a registered policy");
  check(withDefault("\"default\": \"NonGranularProfitFactorPolicy\","),
        "NonGranularProfitFactorPolicy is not among the policies offered");
}

TEST_CASE("A typed choice: a number, a class name, or a unique prefix", "[PolicySelector]")
{
  Registry r;
  CHECK(PolicySelector::resolveChoice("2", kMenu) == "BootStrappedLogProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice(" 9 \r", kMenu) == "RobustProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice("BootStrappedLogProfitFactorPolicy", kMenu) ==
        "BootStrappedLogProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice("bootstrappedlogprofitf", kMenu) == "BootStrappedLogProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice("geo", kMenu) == "GeoMeanPolicy");
  CHECK_THROWS_WITH(PolicySelector::resolveChoice("0", kMenu), ContainsSubstring("between 1 and 9"));
  CHECK_THROWS_WITH(PolicySelector::resolveChoice("10", kMenu), ContainsSubstring("between 1 and 9"));
  CHECK_THROWS_WITH(PolicySelector::resolveChoice("2x", kMenu), ContainsSubstring("no policy offered"));
  CHECK_THROWS_WITH(PolicySelector::resolveChoice("BootStrappedP", kMenu),
                    ContainsSubstring("matches more than one policy"));
}

TEST_CASE("--permutation-policy: an exact class name the file enables", "[PolicySelector]")
{
  Registry r;
  CHECK(PolicySelector::resolvePolicyName("GeoMeanPolicy", kMenu) == "GeoMeanPolicy");
  CHECK_THROWS_WITH(PolicySelector::resolvePolicyName("NonGranularProfitFactorPolicy", kMenu),
                    ContainsSubstring("registered but not enabled"));
  // Disabled until it is redesigned (DESIGN.md 8.14).
  CHECK_THROWS_WITH(PolicySelector::resolvePolicyName("BootStrappedLogProfitabilityPFPolicy", kMenu),
                    ContainsSubstring("registered but not enabled"));
  CHECK_THROWS_WITH(PolicySelector::resolvePolicyName("geo", kMenu), ContainsSubstring("unknown policy geo"));
}

TEST_CASE("The prompt: Enter selects the configured default; invalid input asks again", "[PolicySelector]")
{
  Registry r;
  const PolicyConfiguration config = repositoryFile();
  const auto available = PolicyRegistry::getAvailablePolicies();
  auto select = [&](const std::string& typed) {
    std::istringstream in(typed);
    return PolicySelector::selectPolicy(available, &config, in);
  };
  CHECK(select("\n") == "BootStrappedLogProfitFactorPolicy");
  CHECK(select("") == "BootStrappedLogProfitFactorPolicy");   // end of input
  CHECK(select("1\n") == "AllHighResLogPFPolicy");
  CHECK(select("99\nBoot\nrobust\n") == "RobustProfitFactorPolicy");

  // The prompt names the default by number and class.
  std::ostringstream out;
  auto* old = std::cout.rdbuf(out.rdbuf());
  select("\n");
  std::cout.rdbuf(old);
  CHECK_THAT(out.str(), ContainsSubstring("(default: 2 = Regularized Log Profit Factor [BootStrappedLogProfitFactorPolicy])"));
  CHECK_THAT(out.str(), ContainsSubstring("  2. Regularized Log Profit Factor [BootStrappedLogProfitFactorPolicy] (default)"));
}
