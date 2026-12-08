#pragma once

// PolicyFileLookup.h - which permutation_test_policies.json palvalidator uses (DESIGN.md 9.3,
// step 9g): the permutation-test policies the interactive selection offers, and the default.
//
// Order: --permutation-policy-file FILE, then PALVALIDATOR_PERMUTATION_POLICIES, then the working
// directory, then the installed file (<executable dir>/../share/palvalidator), then the build-tree
// copy next to the executable. A file named by the option or the variable must exist, and a file
// found must load: both are errors. Only if no file is found anywhere does palvalidator use the
// built-in defaults.
//
// The file was called policies.json until step 9g; the old name was accepted, with a warning,
// until 2026-12-07 and is no longer looked for.

#include <filesystem>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>

#include "PolicyConfiguration.h"
#include "ResourceLocator.h"

namespace palvalidator
{
  inline constexpr const char* kPermutationPoliciesFileName = "permutation_test_policies.json";
  inline constexpr const char* kPermutationPoliciesOption = "--permutation-policy-file";
  inline constexpr const char* kPermutationPoliciesEnvironmentVariable = "PALVALIDATOR_PERMUTATION_POLICIES";

  /// @throws mkc_palsetup::ResourceLocatorError if the option or the variable names a missing file
  mkc_palsetup::ResourceSearch locatePolicyFile(const std::optional<std::string>& policiesOption,
                                                const std::filesystem::path& executableDir);

  /// A policy file that was found but does not load.
  class PolicyFileError : public std::runtime_error
  {
  public:
    explicit PolicyFileError(const std::string& msg) : std::runtime_error(msg) {}
  };

  /**
   * @brief The policy configuration palvalidator uses: the located file, or the built-in defaults
   *        if no file is found anywhere. Reports which to `log`.
   * @throws mkc_palsetup::ResourceLocatorError if the option or the variable names a missing file
   * @throws PolicyFileError if the located file does not load
   */
  PolicyConfiguration loadPolicyConfiguration(const std::optional<std::string>& policiesOption,
                                              const std::filesystem::path& executableDir, std::ostream& log);
}
