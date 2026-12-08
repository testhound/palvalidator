// ExitRulesPrompt.cpp - palvalidator's exit-rule questions (DESIGN.md 9.2). The questions are
// asked by askExitRuleSettings (ValidationSettings.cpp, DESIGN.md 9.6); this asks all three.

#include "ExitRulesPrompt.h"

#include "ValidationSettings.h"

namespace palvalidator
{
  utils::StrategyRunOptions askExitRules(std::istream& in, std::ostream& out,
                                         const std::optional<mkc_palsetup::TradeExitSettings>& searchExits)
  {
    ValidationSettings settings;
    askExitRuleSettings(in, out, settings, searchExits);
    return strategyRunOptions(settings);
  }
}
