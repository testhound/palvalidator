// ExitRulesPromptTest.cpp - palvalidator's exit-rule questions in both modes (DESIGN.md 9.2,
// decision 2 reversed): always asked, with the same defaults; in settings mode the search's exit
// rules from the file are shown for reference and never used as the answer.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <optional>
#include <sstream>
#include <string>

#include "ExitRulesPrompt.h"

using Catch::Matchers::ContainsSubstring;
using palvalidator::askExitRules;
using palvalidator::utils::StrategyRunOptions;

namespace
{
  struct Asked
  {
    StrategyRunOptions options;
    std::string text;
  };

  Asked ask(const std::string& answers, const std::optional<mkc_palsetup::TradeExitSettings>& search)
  {
    std::istringstream in(answers);
    std::ostringstream out;
    StrategyRunOptions options = askExitRules(in, out, search);
    return {options, out.str()};
  }

  // PAL's rules, palsearch's default search exit rules.
  const mkc_palsetup::TradeExitSettings kPalSearch{true, 0, 0};
}

TEST_CASE("Config-CSV mode: the questions and defaults as before", "[ExitRulesPrompt]")
{
  const Asked a = ask("\n\n\n", std::nullopt);
  CHECK_FALSE(a.options.getSameDayExits());
  CHECK(a.options.getMaxHoldingPeriodLong() == 8);
  CHECK(a.options.getMaxHoldingPeriodShort() == 8);
  // the exact text the config-CSV mode has always printed
  CHECK(a.text ==
        "\nEnable same day exits?\n"
        "  1. No (default)\n"
        "  2. Yes\n"
        "Enter choice (1 or 2): Selected: Same day exits disabled (default)\n"
        "\nEnter max holding period for LONG positions in bars (default: 8, 0 = unlimited): "
        "Enter max holding period for SHORT positions in bars (default: 8, 0 = unlimited): "
        "Max holding period: 8 bars (symmetric)\n");

  const Asked b = ask("2\n0\n12\n", std::nullopt);
  CHECK(b.options.getSameDayExits());
  CHECK(b.options.getMaxHoldingPeriodLong() == 0);
  CHECK(b.options.getMaxHoldingPeriodShort() == 12);
  CHECK_THAT(b.text, ContainsSubstring("Max holding period: long=0 bars, short=12 bars (asymmetric)"));
}

TEST_CASE("Settings mode: asked, with the search's exit rules shown for reference", "[ExitRulesPrompt]")
{
  // Enter everywhere: the validation defaults, not the search's rules.
  const Asked a = ask("\n\n\n", kPalSearch);
  CHECK_FALSE(a.options.getSameDayExits());
  CHECK(a.options.getMaxHoldingPeriodLong() == 8);
  CHECK(a.options.getMaxHoldingPeriodShort() == 8);
  CHECK_THAT(a.text, ContainsSubstring("The search's exit rules (settings file, for reference): same-day exits yes, "
                                       "max hold long 0 = none, short 0 = none."));
  CHECK_THAT(a.text, ContainsSubstring("Enable same day exits? (the search used: Yes)\n"));
  CHECK_THAT(a.text, ContainsSubstring("LONG positions in bars (default: 8, 0 = unlimited; the search used: 0): "));
  CHECK_THAT(a.text, ContainsSubstring("SHORT positions in bars (default: 8, 0 = unlimited; the search used: 0): "));

  // The answers decide, whatever the search used.
  const Asked b = ask("2\n0\n0\n", mkc_palsetup::TradeExitSettings{false, 8, 6});
  CHECK(b.options.getSameDayExits());
  CHECK(b.options.getMaxHoldingPeriodLong() == 0);
  CHECK(b.options.getMaxHoldingPeriodShort() == 0);
  CHECK_THAT(b.text, ContainsSubstring("(the search used: No)"));
  CHECK_THAT(b.text, ContainsSubstring("max hold long 8, short 6."));
  CHECK_THAT(b.text, ContainsSubstring("SHORT positions in bars (default: 8, 0 = unlimited; the search used: 6): "));
}
