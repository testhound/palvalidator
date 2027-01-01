// ValidationProfile.cpp - palvalidator's validation profiles (DESIGN.md 9.6).

#include "ValidationProfile.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

#include "ResourceLocator.h"
#include "SettingsFile.h"

namespace palvalidator
{
  namespace
  {
    bool isComment(const std::string& key) { return !key.empty() && key[0] == '_'; }

    std::string unknownKey(const std::string& where, const std::string& key, const std::vector<std::string>& known)
    {
      std::string message = where + key + ": unknown key";
      if (const auto near = nearestKey(key, known))
        message += "; did you mean " + *near + "?";
      return message;
    }

    std::string jsonTypeName(const rapidjson::Value& v)
    {
      if (v.IsString())
        return "a string";
      if (v.IsBool())
        return "true/false";
      if (v.IsNumber())
        return "a number";
      if (v.IsNull())
        return "null";
      if (v.IsArray())
        return "an array";
      return "an object";
    }

    // The JSON type each key takes.
    enum class Kind { Text, WholeNumber, Number, Boolean };

    Kind kindOf(const std::string& key)
    {
      if (key == "permutations" || key == "bootstrapSamples" || key == "maxHoldingBarsLong" ||
          key == "maxHoldingBarsShort" || key == "permutationSeed" || key == "bcExtremes" ||
          key == "targetPermutations" || key == "maxPermutations")
        return Kind::WholeNumber;
      if (key == "pValueThreshold" || key == "falseDiscoveryRate" || key == "riskFreeRatePercent" ||
          key == "riskPremiumPercent" || key == "costPerSidePercent" || key == "matchTolerance")
        return Kind::Number;
      if (key == "sameDayExits" || key == "partitionByFamily")
        return Kind::Boolean;
      return Kind::Text;
    }

    // The value as the text its option takes; throws for a wrong JSON type.
    std::string valueText(const std::string& key, const rapidjson::Value& v)
    {
      auto wrongType = [&](const char* expected) {
        return ValidationSettingsError(key + ": expected " + std::string(expected) + ", got " + jsonTypeName(v));
      };
      switch (kindOf(key)) {
      case Kind::Text:
        if (!v.IsString())
          throw wrongType("a string");
        return v.GetString();
      case Kind::Boolean:
        if (!v.IsBool())
          throw wrongType("true or false");
        return v.GetBool() ? "yes" : "no";
      case Kind::WholeNumber:
        if (v.IsUint64())
          return std::to_string(v.GetUint64());
        if (v.IsInt64())
          return std::to_string(v.GetInt64());   // negative: the option's check rejects it
        throw wrongType("a whole number");
      case Kind::Number: {
        if (!v.IsNumber())
          throw wrongType("a number");
        // The shortest text that reads back as the same double, so 0.05 is "0.05".
        char buffer[64];
        const auto result = std::to_chars(buffer, buffer + sizeof buffer, v.GetDouble());
        return std::string(buffer, result.ptr);
      }
      }
      return {};
    }

    bool validName(const std::string& name)
    {
      return !name.empty() && std::all_of(name.begin(), name.end(), [](unsigned char c) {
        return std::isalnum(c) || c == '.' || c == '_' || c == '-';
      });
    }

    // Whether every letter of `abbreviation` appears in `key` in order, case ignored.
    bool isAbbreviation(const std::string& abbreviation, const std::string& key)
    {
      std::size_t j = 0;
      for (char c : key)
        if (j < abbreviation.size() &&
            std::tolower(static_cast<unsigned char>(c)) == std::tolower(static_cast<unsigned char>(abbreviation[j])))
          ++j;
      return j == abbreviation.size();
    }

    std::size_t editDistance(const std::string& a, const std::string& b)
    {
      std::vector<std::size_t> row(b.size() + 1);
      for (std::size_t j = 0; j <= b.size(); ++j)
        row[j] = j;
      for (std::size_t i = 1; i <= a.size(); ++i) {
        std::size_t diagonal = row[0];
        row[0] = i;
        for (std::size_t j = 1; j <= b.size(); ++j) {
          const std::size_t above = row[j];
          const bool same = std::tolower(static_cast<unsigned char>(a[i - 1])) ==
                            std::tolower(static_cast<unsigned char>(b[j - 1]));
          row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (same ? 0 : 1)});
          diagonal = above;
        }
      }
      return row[b.size()];
    }
  }

  std::optional<std::string> nearestKey(const std::string& unknown, const std::vector<std::string>& known)
  {
    std::optional<std::string> best;
    std::size_t bestDistance = 0;
    for (const auto& key : known) {
      std::size_t d = editDistance(unknown, key);
      // An abbreviation of a key, its letters in order (pValue for pValueThreshold, maxHoldLong for
      // maxHoldingBarsLong), is as good as a close spelling.
      if (unknown.size() >= 4 && key.size() > unknown.size() && isAbbreviation(unknown, key))
        d = std::min<std::size_t>(d, 1);
      if (!best || d < bestDistance) {
        best = key;
        bestDistance = d;
      }
    }
    if (best && bestDistance <= std::max<std::size_t>(2, unknown.size() / 4))
      return best;
    return std::nullopt;
  }

  ValidationSettings parseValidationProfileText(const std::string& text, const std::string& name,
                                                std::string* description)
  {
    const std::string where = "profile " + name + ": ";
    rapidjson::Document doc;
    doc.Parse(text.c_str(), text.size());
    if (doc.HasParseError())
      throw ValidationProfileError(where + "not valid JSON (" + rapidjson::GetParseError_En(doc.GetParseError()) +
                                   " at offset " + std::to_string(doc.GetErrorOffset()) + ")");
    if (!doc.IsObject())
      throw ValidationProfileError(where + "expected a JSON object");

    const std::vector<std::string> topKeys = {"profileVersion", "description", "settings"};
    for (auto it = doc.MemberBegin(); it != doc.MemberEnd(); ++it) {
      const std::string key = it->name.GetString();
      if (!isComment(key) && std::find(topKeys.begin(), topKeys.end(), key) == topKeys.end())
        throw ValidationProfileError(unknownKey(where, key, topKeys));
    }

    if (!doc.HasMember("profileVersion"))
      throw ValidationProfileError(where + "profileVersion is missing (this palvalidator reads version " +
                                   std::to_string(kProfileVersion) + ")");
    const auto& version = doc["profileVersion"];
    if (!version.IsInt() || version.GetInt() != kProfileVersion)
      throw ValidationProfileError(where + "profileVersion " +
                                   (version.IsInt() ? std::to_string(version.GetInt()) : jsonTypeName(version)) +
                                   " is not one this palvalidator reads (it reads version " +
                                   std::to_string(kProfileVersion) + ")");

    if (doc.HasMember("description")) {
      if (!doc["description"].IsString())
        throw ValidationProfileError(where + "description: expected a string");
      if (description)
        *description = doc["description"].GetString();
    }

    if (!doc.HasMember("settings") || !doc["settings"].IsObject())
      throw ValidationProfileError(where + "settings: expected an object of settings");

    const std::vector<std::string> known = settingKeys();
    ValidationSettings settings;
    for (auto it = doc["settings"].MemberBegin(); it != doc["settings"].MemberEnd(); ++it) {
      const std::string key = it->name.GetString();
      if (isComment(key))
        continue;
      if (std::find(known.begin(), known.end(), key) == known.end())
        throw ValidationProfileError(unknownKey(where + "settings.", key, known));
      try {
        parseProfileSetting(key, valueText(key, it->value), settings);
      }
      catch (const ValidationSettingsError& e) {
        throw ValidationProfileError(where + "settings." + e.what());
      }
    }
    return settings;
  }

  LocatedProfile locateProfile(const std::string& argument, const std::filesystem::path& executableDir)
  {
    const bool isFile = argument.find('/') != std::string::npos ||
                        (argument.size() > 5 && argument.compare(argument.size() - 5, 5, ".json") == 0);
    mkc_palsetup::ResourceRequest request;
    request.what = "validation profile";
    request.optionName = "--profile";
    if (isFile) {
      request.optionValue = argument;
      try {
        const auto search = mkc_palsetup::locateResource(request);
        return {argument, search.found->file, "--profile FILE"};
      }
      catch (const mkc_palsetup::ResourceLocatorError& e) {
        throw ValidationProfileError(e.what());
      }
    }
    if (!validName(argument))
      throw ValidationProfileError("--profile " + argument +
                                   ": a profile name has only letters, digits, '.', '_' and '-' (or give a file: a "
                                   "path with '/' or ending in .json)");

    const std::string file = argument + ".json";
    request.places.push_back({"working directory", std::filesystem::current_path() / file});
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    if (xdg && *xdg)
      request.places.push_back({"user", std::filesystem::path(xdg) / "palvalidator" / "profiles" / file});
    else if (home && *home)
      request.places.push_back(
        {"user", std::filesystem::path(home) / ".config" / "palvalidator" / "profiles" / file});
    if (!executableDir.empty()) {
      request.places.push_back(
        {"installed", mkc_palsetup::installedDataDirectory(executableDir) / "profiles" / file});
      request.places.push_back({"build tree", executableDir / "profiles" / file});
    }
    auto search = mkc_palsetup::locateResource(request);
    if (!search.found) {
      search.looked.erase(search.looked.begin());   // "--profile: not given"
      throw ValidationProfileError("validation profile " + argument + " not found (looked at: " + search.lookedText() +
                                   ")");
    }
    return {argument, search.found->file, search.found->source};
  }

  ValidationProfile readValidationProfile(const LocatedProfile& location)
  {
    std::ifstream in(location.file, std::ios::binary);
    if (!in)
      throw ValidationProfileError("profile " + location.file.string() + ": cannot be read");
    std::ostringstream text;
    text << in.rdbuf();

    ValidationProfile profile;
    profile.location = location;
    profile.settings = parseValidationProfileText(text.str(), location.file.string(), &profile.description);
    profile.hash = mkc_palsetup::fileContentHash(location.file);
    return profile;
  }

  std::string ValidationProfile::summaryLines() const
  {
    // A name: where it was found; a file: the file (absolute) and the option.
    std::string lines = location.source == "--profile FILE"
      ? "Profile: " + location.file.string() + " (--profile FILE; FNV-1a 64 " + hash + ")\n"
      : "Profile: " + location.argument + " (" + location.file.string() + ", " + location.source + "; FNV-1a 64 " +
          hash + ")\n";
    if (!description.empty())
      lines += "  " + description + "\n";
    return lines;
  }
}
