// ExitRulesPrompt.cpp - palvalidator's exit-rule questions (DESIGN.md 9.2).

#include "ExitRulesPrompt.h"

#include <string>

namespace palvalidator
{
  namespace
  {
    std::string holdText(unsigned int bars) { return bars == 0 ? "0 = none" : std::to_string(bars); }
  }

  utils::StrategyRunOptions askExitRules(std::istream& in, std::ostream& out,
                                         const std::optional<mkc_palsetup::TradeExitSettings>& searchExits)
  {
    std::string input;

    if (searchExits)
      out << "\nThe search's exit rules (settings file, for reference): same-day exits "
          << (searchExits->sameDayExits ? "yes" : "no") << ", max hold long "
          << holdText(searchExits->maxHoldingBarsLong) << ", short " << holdText(searchExits->maxHoldingBarsShort)
          << ".\nChoose the exit rules to validate with." << std::endl;

    out << "\nEnable same day exits?";
    if (searchExits)
      out << " (the search used: " << (searchExits->sameDayExits ? "Yes" : "No") << ")";
    out << std::endl;
    out << "  1. No (default)" << std::endl;
    out << "  2. Yes" << std::endl;
    out << "Enter choice (1 or 2): ";
    std::getline(in, input);

    const bool sameDayExits = (input == "2");
    if (sameDayExits)
      out << "Selected: Same day exits enabled" << std::endl;
    else
      out << "Selected: Same day exits disabled (default)" << std::endl;

    auto searchHold = [&](unsigned int bars) {
      return searchExits ? "; the search used: " + std::to_string(bars) : std::string();
    };

    out << "\nEnter max holding period for LONG positions in bars (default: 8, 0 = unlimited"
        << (searchExits ? searchHold(searchExits->maxHoldingBarsLong) : "") << "): ";
    std::getline(in, input);
    const unsigned int maxHoldLong = input.empty() ? 8u : static_cast<unsigned int>(std::stoul(input));

    out << "Enter max holding period for SHORT positions in bars (default: 8, 0 = unlimited"
        << (searchExits ? searchHold(searchExits->maxHoldingBarsShort) : "") << "): ";
    std::getline(in, input);
    const unsigned int maxHoldShort = input.empty() ? 8u : static_cast<unsigned int>(std::stoul(input));

    const utils::StrategyRunOptions options(sameDayExits, maxHoldLong, maxHoldShort);
    if (options.isHoldingPeriodSymmetric())
      out << "Max holding period: " << options.getMaxHoldingPeriodLong() << " bars (symmetric)" << std::endl;
    else
      out << "Max holding period: long=" << options.getMaxHoldingPeriodLong()
          << " bars, short=" << options.getMaxHoldingPeriodShort() << " bars (asymmetric)" << std::endl;
    return options;
  }
}
