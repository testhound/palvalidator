#pragma once

// SettingsReport.h - the validation settings as palvalidator reports them (DESIGN.md 9.6): every
// setting a run uses, its value and its source, and the profile settings it does not use. One
// function writes them for the configuration summary, the detailed surviving-patterns report and
// the bootstrap log, so the three cannot differ.

#include <cstdint>
#include <optional>
#include <string>

#include "TradeExitSettings.h"
#include "ValidationSettings.h"

namespace palvalidator
{
  struct SettingsReportContext
  {
    /// "Computation Policy:" value: the policy's description and its source in parentheses.
    std::string policyLine;
    /// The search's exit rules from the settings file, shown for reference (settings mode).
    std::optional<mkc_palsetup::TradeExitSettings> searchExits;
    /// The bootstraps' master seed, shown in bootstrap modes when set (DESIGN.md 8.9).
    std::optional<std::uint64_t> bootstrapSeed;
  };

  /// "Profile: none\n", or the profile's summary lines.
  std::string profileReportLines(const std::string& profileSummaryLines);

  /// The settings lines, from "Pipeline Mode:" to the risk premium, then "Not used in this run
  /// (profile): ..." if the profile gave settings the run does not use. Each line ends in "\n".
  /// The settings must be final: the pipeline mode, method, exit rules and (for Unadjusted
  /// permutation runs) the null model set.
  std::string settingsReportLines(const ValidationSettings& settings, const SettingsReportContext& context);
}
