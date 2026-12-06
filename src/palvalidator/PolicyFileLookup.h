#pragma once

// PolicyFileLookup.h - which policies.json palvalidator uses (DESIGN.md 9.3, step 9g).
//
// Order: --policies FILE, then PALVALIDATOR_POLICIES, then ./policies.json in the working directory
// (the only place palvalidator looked before step 9g), then the installed file
// (<executable dir>/../share/palvalidator/policies.json), then the build-tree copy next to the
// executable. A file named by --policies or the variable must exist, and a file found must load:
// both are errors. Only if no file is found anywhere does palvalidator use the built-in defaults.

#include <filesystem>
#include <optional>
#include <string>

#include <ostream>
#include <stdexcept>

#include "PolicyConfiguration.h"
#include "ResourceLocator.h"

namespace palvalidator
{
  inline constexpr const char* kPoliciesEnvironmentVariable = "PALVALIDATOR_POLICIES";

  /// @throws mkc_palsetup::ResourceLocatorError if --policies or the variable names a missing file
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
   * @throws mkc_palsetup::ResourceLocatorError if --policies or the variable names a missing file
   * @throws PolicyFileError if the located file does not load
   */
  PolicyConfiguration loadPolicyConfiguration(const std::optional<std::string>& policiesOption,
                                              const std::filesystem::path& executableDir, std::ostream& log);
}
