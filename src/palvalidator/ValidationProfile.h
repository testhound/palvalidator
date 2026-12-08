#pragma once

// ValidationProfile.h - palvalidator's validation profiles (DESIGN.md 9.6): a JSON file of named
// validation settings, loaded with --profile NAME|FILE. For each setting the command-line option
// comes first, then the profile, then the question.
//
//   { "profileVersion": 1, "description": "...", "settings": { "pipeline": "full", ... } }
//
// Keys starting with "_" are comments. Unknown keys, a wrong JSON type and invalid values are errors
// (each value has its option's checks), even for settings a run would not use.

#include <filesystem>
#include <optional>
#include <string>

#include "ValidationSettings.h"

namespace palvalidator
{
  /// The profile version this palvalidator reads.
  inline constexpr int kProfileVersion = 1;

  /// A profile that cannot be found, read or checked. palvalidator prints "Error: " and the message
  /// and stops before any question.
  class ValidationProfileError : public std::runtime_error
  {
  public:
    using std::runtime_error::runtime_error;
  };

  /// Where a profile was found.
  struct LocatedProfile
  {
    std::string argument;          ///< --profile's value, as given
    std::filesystem::path file;    ///< absolute
    std::string source;            ///< "--profile FILE", "working directory", "user", "installed", "build tree"
  };

  /// A profile read and checked.
  struct ValidationProfile
  {
    LocatedProfile location;
    std::string hash;              ///< FNV-1a 64 of the file's bytes
    std::string description;       ///< empty if none
    ValidationSettings settings;   ///< every setting the profile gives, with source "profile"

    /// "Profile: standard (/…/standard.json, installed; FNV-1a 64 …)", then the description
    /// indented on its own line if there is one.
    std::string summaryLines() const;
  };

  /// Finds the profile. ARG is a file if it contains '/' or ends in ".json" (it must exist);
  /// otherwise a name (letters, digits, '.', '_', '-') looked for as NAME.json in the working
  /// directory, $XDG_CONFIG_HOME/palvalidator/profiles (default ~/.config), the installed
  /// <executable dir>/../share/palvalidator/profiles, then the build-tree copy
  /// <executable dir>/profiles. Throws ValidationProfileError if it is not found, listing every
  /// place looked.
  LocatedProfile locateProfile(const std::string& argument, const std::filesystem::path& executableDir);

  /// Reads and checks a profile file. Throws ValidationProfileError naming the file.
  ValidationProfile readValidationProfile(const LocatedProfile& location);

  /// Reads a profile from JSON text (for tests); `name` is used in messages.
  ValidationSettings parseValidationProfileText(const std::string& text, const std::string& name,
                                                std::string* description = nullptr);

  /// The known key nearest to an unknown one, if one is close enough to be a likely misspelling.
  std::optional<std::string> nearestKey(const std::string& unknown, const std::vector<std::string>& known);
}
