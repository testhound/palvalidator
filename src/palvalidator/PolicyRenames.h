// PolicyRenames.h - permutation-test policies renamed in December 2026 (DESIGN.md 8.13).
//
// Two policies were named BootStrapped... although they do not bootstrap: they compute their
// statistic once per permutation. Their class names changed; the old names are still accepted, with
// a warning, in the policy file ("enabled", "default", "groups"), in --permutation-policy and at the
// prompt, until the end of step 11 of the implementation plan (DESIGN.md 9), as was planned for
// policies.json (DESIGN.md 9.3). Then remove this file and its uses.

#pragma once

#include <optional>
#include <string>
#include <utility>

namespace palvalidator
{
  /// The current name of a renamed policy, given its old name; nothing for any other name.
  inline std::optional<std::string> renamedPolicy(const std::string& oldName)
  {
    static const std::pair<const char*, const char*> kRenames[] = {
      {"BootStrappedLogProfitFactorPolicy", "RegularizedLogProfitFactorPolicy"},
      {"BootStrappedSharpeRatioPolicy", "LogReturnSharpeRatioPolicy"},
    };
    for (const auto& [from, to] : kRenames)
      if (oldName == from)
        return std::string(to);
    return std::nullopt;
  }

  /// The warning for an old name.
  inline std::string renamedPolicyWarning(const std::string& oldName, const std::string& newName)
  {
    return "Warning: permutation-test policy " + oldName + " was renamed " + newName + "; use " + newName +
           " (the old name is accepted only until the end of step 11 of the implementation plan, DESIGN.md 9)";
  }
}
