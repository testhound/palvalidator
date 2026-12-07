#pragma once

// ExitRulesPrompt.h - palvalidator's exit-rule questions (same-day exits, maximum holding periods).
//
// Asked in both modes, the same questions with the same defaults (no same-day exits, 8 bars per
// side). In settings mode the settings file's exits section, the exit rules the search used, is
// shown in the prompt text for reference only: the validation exit rules are chosen at validation
// time (DESIGN.md 9.2, decision 2, reversed).

#include <istream>
#include <optional>
#include <ostream>

#include "TradeExitSettings.h"
#include "utils/StrategyRunOptions.h"

namespace palvalidator
{
  /// Asks the exit-rule questions on `out` and reads the answers from `in` (an empty answer takes
  /// the default). `searchExits`: the search's exit rules from the settings file, shown for
  /// reference; none in the config-CSV mode, or for a settings file without an exits section, and
  /// then the questions read exactly as they always have.
  utils::StrategyRunOptions askExitRules(std::istream& in, std::ostream& out,
                                         const std::optional<mkc_palsetup::TradeExitSettings>& searchExits);
}
