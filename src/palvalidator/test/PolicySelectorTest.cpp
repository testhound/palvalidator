// PolicySelectorTest.cpp - the permutation-test policy menu, its default, and what a choice may be
// (DESIGN.md 8.13).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <optional>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "PolicyConfiguration.h"
#include "PolicyFactory.h"
#include "PolicyRegistration.h"
#include "PolicyRegistry.h"
#include "PolicyRenames.h"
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

  /// The repository's file with every current name of a renamed policy replaced by its old name.
  std::string withOldNames()
  {
    std::ifstream in(PALVALIDATOR_POLICIES_FILE);
    std::stringstream text;
    text << in.rdbuf();
    std::string edited = std::regex_replace(text.str(), std::regex("RegularizedLogProfitFactorPolicy"),
                                            "BootStrappedLogProfitFactorPolicy");
    return std::regex_replace(edited, std::regex("LogReturnSharpeRatioPolicy"), "BootStrappedSharpeRatioPolicy");
  }

  /// The menu: the enabled list's order, the default first.
  const std::vector<std::string> kMenu = {
    "RegularizedLogProfitFactorPolicy", "RobustProfitFactorPolicy",
    "AllHighResLogPFPolicy",            "GatedPerformanceScaledPalPolicy",
    "BootStrappedProfitFactorPolicy",   "BootStrappedProfitabilityPFPolicy",
    "LogReturnSharpeRatioPolicy",       "GeoMeanPolicy",
    "MeanLogReturnPolicy"};
}

TEST_CASE("The menu: the file's enabled policies by class name; the default is number 1", "[PolicySelector]")
{
  Registry r;
  const PolicyConfiguration config = repositoryFile();
  const auto menu = PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &config);
  CHECK(menu == kMenu);
  CHECK(PolicySelector::defaultPolicy(config, menu) == "RegularizedLogProfitFactorPolicy");
  CHECK(PolicySelector::describe("RegularizedLogProfitFactorPolicy") ==
        "Regularized Log Profit Factor [RegularizedLogProfitFactorPolicy]");
  CHECK(PolicySelector::describe("LogReturnSharpeRatioPolicy") ==
        "Sharpe Ratio of Log Returns [LogReturnSharpeRatioPolicy]");
  // The built-in defaults (no file found) have the same menu and default.
  const PolicyConfiguration builtIn = PolicyConfiguration::createDefault();
  const auto builtInMenu = PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &builtIn);
  CHECK(builtInMenu == kMenu);
  CHECK(PolicySelector::defaultPolicy(builtIn, builtInMenu) == "RegularizedLogProfitFactorPolicy");
}

TEST_CASE("The menu follows the enabled list's order, not the class names", "[PolicySelector]")
{
  Registry r;
  // The enabled list reversed: the menu is reversed too.
  std::ifstream in(PALVALIDATOR_POLICIES_FILE);
  std::stringstream text;
  text << in.rdbuf();
  std::string reversedList;
  for (auto it = kMenu.rbegin(); it != kMenu.rend(); ++it)
    reversedList += (reversedList.empty() ? "" : ", ") + ("\"" + *it + "\"");
  const std::string edited =
      std::regex_replace(text.str(), std::regex("\"enabled\": \\[[^\\]]*\\]"), "\"enabled\": [" + reversedList + "]");
  const fs::path file = fs::temp_directory_path() / "palvalidator_policy_order_test.json";
  std::ofstream(file) << edited;
  PolicyConfiguration c;
  REQUIRE(c.loadFromFile(file.string()));
  fs::remove(file);
  const std::vector<std::string> reversed(kMenu.rbegin(), kMenu.rend());
  CHECK(PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &c) == reversed);

  // A registered policy the list does not enable is not offered; the numbers do not move.
  PolicyConfiguration builtIn = PolicyConfiguration::createDefault();
  CHECK(PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &builtIn) == kMenu);
  CHECK(PolicyRegistry::isPolicyAvailable("NonGranularProfitFactorPolicy"));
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
  CHECK(PolicySelector::resolveChoice("1", kMenu) == "RegularizedLogProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice(" 9 \r", kMenu) == "MeanLogReturnPolicy");
  CHECK(PolicySelector::resolveChoice("RegularizedLogProfitFactorPolicy", kMenu) ==
        "RegularizedLogProfitFactorPolicy");
  CHECK(PolicySelector::resolveChoice("regularizedlog", kMenu) == "RegularizedLogProfitFactorPolicy");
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
  CHECK(PolicySelector::resolvePolicyName("RegularizedLogProfitFactorPolicy", kMenu) ==
        "RegularizedLogProfitFactorPolicy");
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
  CHECK(select("\n") == "RegularizedLogProfitFactorPolicy");
  CHECK(select("") == "RegularizedLogProfitFactorPolicy");   // end of input
  CHECK(select("3\n") == "AllHighResLogPFPolicy");
  CHECK(select("99\nBoot\nrobust\n") == "RobustProfitFactorPolicy");

  // The prompt names the default by number and class.
  std::ostringstream out;
  auto* old = std::cout.rdbuf(out.rdbuf());
  select("\n");
  std::cout.rdbuf(old);
  CHECK_THAT(out.str(), ContainsSubstring("(default: 1 = Regularized Log Profit Factor [RegularizedLogProfitFactorPolicy])"));
  CHECK_THAT(out.str(), ContainsSubstring("  1. Regularized Log Profit Factor [RegularizedLogProfitFactorPolicy] (default)"));
}

TEST_CASE("Renamed policies: the old names are accepted, with a warning (DESIGN.md 8.13)", "[PolicySelector]")
{
  Registry r;
  CHECK(renamedPolicy("BootStrappedLogProfitFactorPolicy") == std::optional<std::string>("RegularizedLogProfitFactorPolicy"));
  CHECK(renamedPolicy("BootStrappedSharpeRatioPolicy") == std::optional<std::string>("LogReturnSharpeRatioPolicy"));
  // The policies that do bootstrap keep their names.
  CHECK_FALSE(renamedPolicy("BootStrappedProfitFactorPolicy").has_value());
  CHECK_FALSE(renamedPolicy("BootStrappedLogProfitabilityPFPolicy").has_value());
  // Only the new names are registered.
  CHECK_FALSE(PolicyRegistry::isPolicyAvailable("BootStrappedLogProfitFactorPolicy"));
  CHECK_FALSE(PolicyRegistry::isPolicyAvailable("BootStrappedSharpeRatioPolicy"));

  SECTION("in the policy file: enabled, default and groups")
  {
    const fs::path file = fs::temp_directory_path() / "palvalidator_policy_old_names_test.json";
    std::ofstream(file) << withOldNames();
    PolicyConfiguration c;
    REQUIRE(c.loadFromFile(file.string()));
    fs::remove(file);
    CHECK(c.getDefaultPolicy() == "RegularizedLogProfitFactorPolicy");
    CHECK(PolicySelector::menuPolicies(PolicyRegistry::getAvailablePolicies(), &c) == kMenu);
    REQUIRE(c.getWarnings().size() == 2);   // one per old name, however often it appears
    CHECK_THAT(c.getWarnings()[0], ContainsSubstring("BootStrappedLogProfitFactorPolicy was renamed "
                                                     "RegularizedLogProfitFactorPolicy"));
    CHECK_THAT(c.getWarnings()[1], ContainsSubstring("BootStrappedSharpeRatioPolicy was renamed "
                                                     "LogReturnSharpeRatioPolicy"));
    for (const auto& [name, group] : c.getPolicyGroups())
      for (const auto& policy : group.policies)
        CHECK_FALSE(renamedPolicy(policy).has_value());
  }

  SECTION("the repository's file and the built-in defaults use the new names")
  {
    CHECK(repositoryFile().getWarnings().empty());
  }

  SECTION("--permutation-policy and the prompt")
  {
    std::ostringstream out;
    auto* old = std::cout.rdbuf(out.rdbuf());
    const std::string byOption = PolicySelector::resolvePolicyName("BootStrappedSharpeRatioPolicy", kMenu);
    const std::string typed = PolicySelector::resolveChoice("BootStrappedLogProfitFactorPolicy", kMenu);
    std::cout.rdbuf(old);
    CHECK(byOption == "LogReturnSharpeRatioPolicy");
    CHECK(typed == "RegularizedLogProfitFactorPolicy");
    CHECK_THAT(out.str(), ContainsSubstring("Warning: permutation-test policy BootStrappedSharpeRatioPolicy was "
                                            "renamed LogReturnSharpeRatioPolicy"));
    CHECK_THAT(out.str(), ContainsSubstring("BootStrappedLogProfitFactorPolicy was renamed"));
  }
}
