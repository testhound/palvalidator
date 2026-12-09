// ValidationProfileTest.cpp - palvalidator's validation profiles (DESIGN.md 9.6, step P-2): the
// reader and its checks, the lookup, precedence, settings a run does not use, --no-prompts'
// missing settings, the settings report, and the installed standard profile.

#include <algorithm>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "SettingsReport.h"
#include "ValidationProfile.h"

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::StartsWith;
using palvalidator::ValidationProfileError;
using palvalidator::ValidationSettings;
using palvalidator::utils::PipelineMode;
using palvalidator::utils::ValidationMethod;
namespace fs = std::filesystem;

namespace
{
  std::string profileText(const std::string& settings, const std::string& top = "")
  {
    return "{ \"profileVersion\": 1, " + top + "\"settings\": { " + settings + " } }";
  }

  ValidationSettings parse(const std::string& settings)
  {
    return palvalidator::parseValidationProfileText(profileText(settings), "p.json");
  }

  std::string parseError(const std::string& text)
  {
    try {
      palvalidator::parseValidationProfileText(text, "p.json");
    }
    catch (const ValidationProfileError& e) {
      return e.what();
    }
    return "";
  }

  std::string ask(ValidationSettings& s, const std::string& answers)
  {
    std::istringstream in(answers);
    std::ostringstream out;
    palvalidator::askValidationSettings(in, out, s, std::nullopt);
    palvalidator::askRiskSettings(in, out, s);
    return out.str();
  }

  fs::path sourceProfile(const std::string& name)
  {
    return fs::path(__FILE__).parent_path().parent_path() / "profiles" / (name + ".json");
  }

  // A scratch directory tree, removed afterwards; restores the working directory and the variables.
  struct Scratch
  {
    fs::path root;
    fs::path oldCwd = fs::current_path();
    std::optional<std::string> oldXdg, oldHome;

    Scratch()
    {
      root = fs::temp_directory_path() / "palvalidator_profile_lookup_test";
      fs::remove_all(root);
      fs::create_directories(root / "work");
      fs::create_directories(root / "prefix" / "bin" / "profiles");
      fs::create_directories(root / "prefix" / "share" / "palvalidator" / "profiles");
      fs::create_directories(root / "xdg" / "palvalidator" / "profiles");
      fs::create_directories(root / "home" / ".config" / "palvalidator" / "profiles");
      if (const char* v = std::getenv("XDG_CONFIG_HOME"))
        oldXdg = v;
      if (const char* v = std::getenv("HOME"))
        oldHome = v;
      fs::current_path(root / "work");
    }
    ~Scratch()
    {
      fs::current_path(oldCwd);
      restore("XDG_CONFIG_HOME", oldXdg);
      restore("HOME", oldHome);
      fs::remove_all(root);
    }
    static void restore(const char* name, const std::optional<std::string>& value)
    {
      if (value)
        setenv(name, value->c_str(), 1);
      else
        unsetenv(name);
    }
    fs::path bin() const { return root / "prefix" / "bin"; }
    static void write(const fs::path& file, const std::string& description)
    {
      std::ofstream(file) << profileText("\"permutations\": 100", "\"description\": \"" + description + "\", ");
    }
  };
}

TEST_CASE("A profile's settings: values, types and the source profile", "[ValidationProfile]")
{
  const ValidationSettings s = parse(
    "\"pipeline\": \"permutation-only\", \"permutations\": 2000, \"pValueThreshold\": 0.01, "
    "\"sameDayExits\": true, \"maxHoldingBarsLong\": 0, \"method\": \"Romano-Wolf\", \"partitionByFamily\": false, "
    "\"nullModel\": \"n2\", \"permutationPolicy\": \"default\", \"riskFreeRatePercent\": 2.5, \"_note\": \"x\"");
  CHECK(*s.pipeline.value == PipelineMode::PermutationOnly);
  CHECK(*s.permutations.value == 2000);
  CHECK(*s.pValueThreshold.value == 0.01);
  CHECK(*s.sameDayExits.value);
  CHECK(*s.maxHoldingBarsLong.value == 0);
  CHECK(*s.method.value == ValidationMethod::RomanoWolf);
  CHECK_FALSE(*s.partitionByFamily.value);
  CHECK(*s.nullModel.value == mkc_timeseries::SyntheticNullModel::N2_BlockDays);
  CHECK(*s.permutationPolicy.value == "default");
  CHECK(*s.riskFreeRatePercent.value == 2.5);
  CHECK(s.permutations.source == "profile");
  CHECK_FALSE(s.permutations.fromCommandLine());
  CHECK_FALSE(s.bootstrapSamples.isSet());
}

TEST_CASE("Profile errors: version, unknown keys, types, values", "[ValidationProfile]")
{
  CHECK_THAT(parseError("[1]"), ContainsSubstring("expected a JSON object"));
  CHECK_THAT(parseError("{ \"profileVersion\": 1, "), ContainsSubstring("not valid JSON"));
  CHECK_THAT(parseError("{ \"settings\": {} }"), ContainsSubstring("profileVersion is missing"));
  CHECK_THAT(parseError("{ \"profileVersion\": 2, \"settings\": {} }"),
             ContainsSubstring("profileVersion 2 is not one this palvalidator reads (it reads version 1)"));
  CHECK_THAT(parseError("{ \"profileVersion\": \"1\", \"settings\": {} }"), ContainsSubstring("profileVersion a string"));
  CHECK_THAT(parseError("{ \"profileVersion\": 1 }"), ContainsSubstring("settings: expected an object"));
  CHECK_THAT(parseError(profileText("", "\"description\": 3, ")), ContainsSubstring("description: expected a string"));
  CHECK_THAT(parseError(profileText("", "\"setings\": {}, ")),
             ContainsSubstring("profile p.json: setings: unknown key; did you mean settings?"));
  CHECK_THAT(parseError(profileText("", "\"_comment\": \"fine\", ")), Catch::Matchers::Equals(""));

  // Unknown settings keys, with the nearest key when one is close.
  CHECK(parseError(profileText("\"pValue\": 0.05")) ==
        "profile p.json: settings.pValue: unknown key; did you mean pValueThreshold?");
  CHECK_THAT(parseError(profileText("\"maxHoldLong\": 8")), ContainsSubstring("did you mean maxHoldingBarsLong?"));
  CHECK_THAT(parseError(profileText("\"permutation\": 8")), ContainsSubstring("did you mean permutations?"));
  CHECK_THAT(parseError(profileText("\"colour\": 8")), ContainsSubstring("colour: unknown key") &&
                                                         !ContainsSubstring("did you mean"));

  // Types: a number written as a string, a fraction where a whole number is needed, and so on.
  CHECK(parseError(profileText("\"permutations\": \"10000\"")) ==
        "profile p.json: settings.permutations: expected a whole number, got a string");
  CHECK_THAT(parseError(profileText("\"permutations\": 100.5")), ContainsSubstring("expected a whole number"));
  CHECK_THAT(parseError(profileText("\"sameDayExits\": \"yes\"")), ContainsSubstring("expected true or false"));
  CHECK_THAT(parseError(profileText("\"pipeline\": 1")), ContainsSubstring("expected a string, got a number"));
  CHECK_THAT(parseError(profileText("\"pValueThreshold\": null")), ContainsSubstring("expected a number, got null"));

  // Values: the options' checks, naming the key.
  CHECK(parseError(profileText("\"pValueThreshold\": 1.5")) ==
        "profile p.json: settings.pValueThreshold: expected a number between 0 and 1, got '1.5'");
  CHECK_THAT(parseError(profileText("\"permutations\": 0")), ContainsSubstring("expected a whole number from 1"));
  CHECK_THAT(parseError(profileText("\"maxHoldingBarsShort\": -1")), ContainsSubstring("got '-1'"));
  CHECK_THAT(parseError(profileText("\"method\": \"holm\"")), ContainsSubstring("settings.method: expected masters"));
  CHECK_THAT(parseError(profileText("\"nullModel\": \"N3\"")), ContainsSubstring("settings.nullModel must be N1"));
  CHECK_THAT(parseError(profileText("\"survivorFile\": \"/no/such/file.txt\"")),
             ContainsSubstring("settings.survivorFile: invalid or missing Monte Carlo survivor file"));
  CHECK_THAT(parseError(profileText("\"permutations\": 10, \"permutations\": 20")),
             ContainsSubstring("settings.permutations: given twice"));
  // A setting the run would not use is still checked.
  CHECK_THAT(parseError(profileText("\"method\": \"masters\", \"falseDiscoveryRate\": 2")),
             ContainsSubstring("falseDiscoveryRate"));
}

TEST_CASE("Precedence: option, then profile, then the question", "[ValidationProfile]")
{
  ValidationSettings s;
  palvalidator::parseValidationSettingOption("--permutations", "500", s);
  palvalidator::mergeSettings(s, parse("\"pipeline\": \"permutation-only\", \"permutations\": 2000, "
                                       "\"sameDayExits\": true, \"method\": \"unadjusted\""));
  CHECK(*s.permutations.value == 500);
  CHECK(s.permutations.source == "--permutations");
  CHECK(*s.sameDayExits.value);
  CHECK(s.sameDayExits.source == "profile");

  // Asked: the p-value threshold and both holding periods, nothing else.
  const std::string text = ask(s, "0.02\n\n7\n");
  CHECK(text == "\nEnter p-value threshold (default: 0.05): "
                "\nEnter max holding period for LONG positions in bars (default: 8, 0 = unlimited): "
                "Enter max holding period for SHORT positions in bars (default: 8, 0 = unlimited): "
                "Max holding period: long=8 bars, short=7 bars (asymmetric)\n");
  CHECK(s.pValueThreshold.source == "prompt");
  CHECK(s.maxHoldingBarsLong.source == "prompt, default");
}

TEST_CASE("Profile settings the run does not use are dropped and listed; options are errors",
          "[ValidationProfile]")
{
  // Unadjusted, Permutation Testing Only: the FDR, partitioning, bootstrap and risk settings are
  // not used; listed in the question table's order and not applied.
  ValidationSettings s = parse(
    "\"pipeline\": \"permutation-only\", \"method\": \"unadjusted\", \"falseDiscoveryRate\": 0.2, "
    "\"partitionByFamily\": true, \"bootstrapSamples\": 100, \"riskFreeRatePercent\": 2, \"sameDayExits\": false, "
    "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8, \"permutations\": 10, \"pValueThreshold\": 0.05");
  CHECK(ask(s, "") == "");
  CHECK(s.notUsedProfileKeys ==
        std::vector<std::string>{"bootstrapSamples", "falseDiscoveryRate", "partitionByFamily", "riskFreeRatePercent"});
  CHECK_FALSE(s.falseDiscoveryRate.isSet());
  CHECK_FALSE(s.bootstrapSamples.isSet());

  // The method answered at the prompt: dropped after that answer.
  ValidationSettings p = parse("\"pipeline\": \"permutation-only\", \"falseDiscoveryRate\": 0.2, \"nullModel\": \"N0\"");
  ask(p, "\n\n\n\n\n1\n\n");   // Masters
  CHECK(p.notUsedProfileKeys == std::vector<std::string>{"falseDiscoveryRate", "nullModel"});

  // Bootstrap Analysis Only: the profile's method is not used; the method is Unadjusted.
  ValidationSettings b = parse("\"pipeline\": \"bootstrap-only\", \"method\": \"masters\", \"permutations\": 10, "
                               "\"survivorFile\": \"" + std::string(__FILE__) + "\"");
  ask(b, std::string(9, '\n'));
  CHECK(*b.method.value == ValidationMethod::Unadjusted);
  CHECK(b.method.source == "Bootstrap Analysis Only");
  CHECK(b.notUsedProfileKeys == std::vector<std::string>{"permutations", "method"});

  // The same setting as an option is an error.
  ValidationSettings o;
  palvalidator::parseValidationSettingOption("--fdr", "0.2", o);
  palvalidator::mergeSettings(o, parse("\"pipeline\": \"permutation-only\", \"method\": \"unadjusted\""));
  CHECK_THROWS_WITH(ask(o, ""), ContainsSubstring("--fdr is not used by this run"));
}

TEST_CASE("--no-prompts: the settings a run needs that nothing gives", "[ValidationProfile]")
{
  using palvalidator::missingSettings;
  CHECK(missingSettings(ValidationSettings{}) == std::vector<std::string>{"pipeline"});

  CHECK(missingSettings(parse("\"pipeline\": \"full\"")) ==
        std::vector<std::string>{"permutations", "pValueThreshold", "bootstrapSamples", "bootstrapType",
                                 "sameDayExits", "maxHoldingBarsLong", "maxHoldingBarsShort", "method",
                                 "riskFreeRatePercent", "riskPremiumPercent"});
  // Benjamini-Hochberg needs the FDR and the partitioning; the policy and null model never count.
  CHECK(missingSettings(parse("\"pipeline\": \"permutation-only\", \"method\": \"benjamini-hochberg\", "
                              "\"permutations\": 10, \"pValueThreshold\": 0.1, \"sameDayExits\": false, "
                              "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8")) ==
        std::vector<std::string>{"falseDiscoveryRate", "partitionByFamily"});
  // Permutation Testing Only does not need the risk settings (decision 6).
  CHECK(missingSettings(parse("\"pipeline\": \"permutation-only\", \"method\": \"unadjusted\", "
                              "\"permutations\": 10, \"pValueThreshold\": 0.1, \"sameDayExits\": false, "
                              "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8")).empty());
  // Bootstrap Analysis Only needs the survivor file, not the method.
  CHECK(missingSettings(parse("\"pipeline\": \"bootstrap-only\"")) ==
        std::vector<std::string>{"survivorFile", "bootstrapSamples", "bootstrapType", "sameDayExits",
                                 "maxHoldingBarsLong", "maxHoldingBarsShort", "riskFreeRatePercent",
                                 "riskPremiumPercent"});

  // The standard profile needs nothing more, for any method given as an option.
  for (const char* method : {"masters", "romano-wolf", "benjamini-hochberg", "unadjusted"}) {
    ValidationSettings s;
    palvalidator::parseValidationSettingOption("--method", method, s);
    palvalidator::mergeSettings(s, palvalidator::readValidationProfile(
                                     {"standard", sourceProfile("standard"), "--profile FILE"}).settings);
    INFO(method);
    CHECK(missingSettings(s).empty());
    CHECK(ask(s, "") == "");
  }
}

TEST_CASE("The standard profile answers every question as Enter does", "[ValidationProfile]")
{
  const auto profile = palvalidator::readValidationProfile({"standard", sourceProfile("standard"), "installed"});
  const ValidationSettings& p = profile.settings;
  CHECK(profile.hash.size() == 16);
  CHECK_FALSE(profile.description.empty());

  // Every question but the survivor file, with Enter: Full, Unadjusted; then Benjamini-Hochberg
  // for its FDR and partitioning.
  ValidationSettings enter;
  ask(enter, std::string(11, '\n'));
  ValidationSettings bh;
  palvalidator::parseValidationSettingOption("--method", "benjamini-hochberg", bh);
  ask(bh, std::string(12, '\n'));

  CHECK(p.pipeline.value == enter.pipeline.value);
  CHECK(p.permutations.value == enter.permutations.value);
  CHECK(p.pValueThreshold.value == enter.pValueThreshold.value);
  CHECK(p.bootstrapSamples.value == enter.bootstrapSamples.value);
  CHECK(p.tradeLevelBootstrapping.value == enter.tradeLevelBootstrapping.value);
  CHECK(p.sameDayExits.value == enter.sameDayExits.value);
  CHECK(p.maxHoldingBarsLong.value == enter.maxHoldingBarsLong.value);
  CHECK(p.maxHoldingBarsShort.value == enter.maxHoldingBarsShort.value);
  CHECK(p.method.value == enter.method.value);
  CHECK(p.falseDiscoveryRate.value == bh.falseDiscoveryRate.value);
  CHECK(p.partitionByFamily.value == bh.partitionByFamily.value);
  CHECK(*p.permutationPolicy.value == "default");
  CHECK(*p.nullModel.value == mkc_timeseries::SyntheticNullModel::N1_MaxDestruction);
  // The trade cost model: tick/ATR (DESIGN.md 9.7).
  CHECK(*p.costModel.value == palvalidator::CostModelKind::kTickAtr);
  CHECK_FALSE(p.costPerSidePercent.isSet());
  // The risk parameters equal Enter's exact defaults.
  const auto fromProfile = palvalidator::riskParameters(p);
  const auto fromEnter = palvalidator::riskParameters(enter);
  CHECK(fromProfile.riskFreeRate == fromEnter.riskFreeRate);
  CHECK(fromProfile.riskPremium == fromEnter.riskPremium);
  // Every key is given except the survivor file.
  ValidationSettings copy = p;
  CHECK(palvalidator::missingSettings(copy).empty());
  CHECK_FALSE(p.survivorFile.isSet());

  // The build-tree copy is the same file.
  const fs::path buildCopy = fs::current_path() / "profiles" / "standard.json";
  if (fs::exists(buildCopy))
    CHECK(palvalidator::readValidationProfile({"standard", buildCopy, "build tree"}).hash == profile.hash);
}

TEST_CASE("Lookup: a file as given; a name in the working directory, user, installed, build tree",
          "[ValidationProfile]")
{
  Scratch t;
  setenv("XDG_CONFIG_HOME", (t.root / "xdg").c_str(), 1);
  setenv("HOME", (t.root / "home").c_str(), 1);
  const fs::path bin = t.bin();

  auto found = [&](const std::string& arg) { return palvalidator::locateProfile(arg, bin); };
  auto error = [&](const std::string& arg) {
    try {
      palvalidator::locateProfile(arg, bin);
    }
    catch (const ValidationProfileError& e) {
      return std::string(e.what());
    }
    return std::string();
  };

  // Nowhere: every place is listed.
  const std::string none = error("daily");
  CHECK_THAT(none, StartsWith("validation profile daily not found (looked at: "));
  CHECK_THAT(none, ContainsSubstring("work/daily.json (working directory): not found"));
  CHECK_THAT(none, ContainsSubstring("xdg/palvalidator/profiles/daily.json (user): not found"));
  CHECK_THAT(none, ContainsSubstring("share/palvalidator/profiles/daily.json (installed): not found"));
  CHECK_THAT(none, ContainsSubstring("bin/profiles/daily.json (build tree): not found"));
  CHECK_THAT(none, !ContainsSubstring("--profile: not given"));

  // Each place, from last to first: the earlier one wins.
  Scratch::write(bin / "profiles" / "daily.json", "build");
  CHECK(found("daily").source == "build tree");
  Scratch::write(t.root / "prefix" / "share" / "palvalidator" / "profiles" / "daily.json", "installed");
  CHECK(found("daily").source == "installed");
  Scratch::write(t.root / "xdg" / "palvalidator" / "profiles" / "daily.json", "user");
  CHECK(found("daily").source == "user");
  Scratch::write(t.root / "work" / "daily.json", "work");
  const auto work = found("daily");
  CHECK(work.source == "working directory");
  CHECK(work.file == t.root / "work" / "daily.json");
  CHECK(work.argument == "daily");

  // Without XDG_CONFIG_HOME, ~/.config.
  fs::remove(t.root / "work" / "daily.json");
  fs::remove(t.root / "xdg" / "palvalidator" / "profiles" / "daily.json");
  unsetenv("XDG_CONFIG_HOME");
  Scratch::write(t.root / "home" / ".config" / "palvalidator" / "profiles" / "daily.json", "home");
  CHECK(found("daily").file == t.root / "home" / ".config" / "palvalidator" / "profiles" / "daily.json");

  // A file: as given, relative to the working directory; missing is an error.
  Scratch::write(t.root / "work" / "mine.json", "mine");
  CHECK(found("mine.json").source == "--profile FILE");
  CHECK(found("./mine.json").file == t.root / "work" / "mine.json");
  CHECK_THAT(error("other.json"), ContainsSubstring("--profile other.json does not exist"));
  CHECK_THAT(error("sub/daily"), ContainsSubstring("does not exist"));

  // A name with other characters is neither.
  CHECK_THAT(error("my profile"), ContainsSubstring("a profile name has only letters"));

  // Reading: the summary lines.
  const auto profile = palvalidator::readValidationProfile(found("mine.json"));
  CHECK(profile.summaryLines() == "Profile: " + (t.root / "work" / "mine.json").string() +
                                    " (--profile FILE; FNV-1a 64 " + profile.hash + ")\n  mine\n");
  Scratch::write(t.root / "work" / "named.json", "");
  const auto named = palvalidator::readValidationProfile(found("named"));
  CHECK(named.summaryLines() == "Profile: named (" + (t.root / "work" / "named.json").string() +
                                  ", working directory; FNV-1a 64 " + named.hash + ")\n");
}

TEST_CASE("The settings report: every setting used, its source, and the profile settings not used",
          "[ValidationProfile]")
{
  ValidationSettings s;
  palvalidator::parseValidationSettingOption("--method", "benjamini-hochberg", s);
  palvalidator::mergeSettings(s, parse("\"pipeline\": \"full\", \"permutations\": 2000, \"pValueThreshold\": 0.1, "
                                       "\"bootstrapSamples\": 3000, \"bootstrapType\": \"bar\", "
                                       "\"sameDayExits\": true, \"maxHoldingBarsLong\": 5, "
                                       "\"maxHoldingBarsShort\": 12, \"falseDiscoveryRate\": 0.2, "
                                       "\"partitionByFamily\": false, \"nullModel\": \"N1\", "
                                       "\"riskFreeRatePercent\": 3"));
  ask(s, "4\n");
  const std::string lines = palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt});
  CHECK(lines == "Pipeline Mode: PermutationAndBootstrap (profile)\n"
                 "Validation Method: BenjaminiHochberg (--method)\n"
                 "Computation Policy: Some Policy (profile)\n"
                 "Pattern Partitioning: None (profile)\n"
                 "Permutations: 2000 (profile)\n"
                 "Synthetic Null Model: N1_MaxDestruction (gaps and day shapes shuffled independently (Masters)), "
                 "fixed for this method\n"
                 "P-Value Threshold: 0.10000000 (profile)\n"
                 "False Discovery Rate: 0.20000000 (profile)\n"
                 "Bootstrap Samples: 3000 (profile)\n"
                 "Bootstrap Type: Bar Level Bootstrapping (profile)\n"
                 "Same Day Exits: Yes (profile)\n"
                 "Max Holding Period (Long):  5 bars (profile)\n"
                 "Max Holding Period (Short): 12 bars (profile)\n"
                 "Risk-Free Rate: 3.00000000% (profile)\n"
                 "Risk Premium: 4.00000000% (prompt)\n"
                 "Cost Model: tick/ATR by exit type (one tick on entries and time exits, none on profit "
                 "targets, stops 5% of the in-sample average true range) (default)\n"
                 "Not used in this run (profile): nullModel\n");
  CHECK(palvalidator::profileReportLines("") == "Profile: none\n");
}

TEST_CASE("The settings report shows the bootstrap seed in bootstrap modes", "[ValidationProfile]")
{
  ValidationSettings s;
  palvalidator::mergeSettings(s, parse("\"pipeline\": \"full\", \"permutations\": 2000, \"pValueThreshold\": 0.1, "
                                       "\"bootstrapSamples\": 3000, \"bootstrapType\": \"trade\", "
                                       "\"sameDayExits\": false, \"maxHoldingBarsLong\": 8, "
                                       "\"maxHoldingBarsShort\": 8, \"method\": \"unadjusted\", "
                                       "\"nullModel\": \"N1\", \"riskFreeRatePercent\": 3, "
                                       "\"riskPremiumPercent\": 5"));
  ask(s, "");
  const std::string withSeed =
    palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt, 0xBEEFBEEFC0FFEE00ull});
  CHECK_THAT(withSeed, ContainsSubstring("Bootstrap Type: Trade Level Bootstrapping (profile)\n"
                                         "Bootstrap Seed: 0xbeefbeefc0ffee00 (default)\n"));
  CHECK_THAT(palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt}),
             !ContainsSubstring("Bootstrap Seed"));

  ValidationSettings permutationOnly;
  palvalidator::mergeSettings(permutationOnly, parse("\"pipeline\": \"permutation-only\", \"permutations\": 2000, "
                                                     "\"pValueThreshold\": 0.1, \"sameDayExits\": false, "
                                                     "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8, "
                                                     "\"method\": \"unadjusted\", \"nullModel\": \"N1\""));
  ask(permutationOnly, "");
  CHECK_THAT(palvalidator::settingsReportLines(permutationOnly,
                                               {"Some Policy (profile)", std::nullopt, 0xBEEFBEEFC0FFEE00ull}),
             !ContainsSubstring("Bootstrap Seed"));
}

TEST_CASE("The permutation seed: option, profile key, where it applies, and the report", "[ValidationProfile]")
{
  using palvalidator::ValidationSettingsError;

  // The option: decimal or 0x hexadecimal, the full 64-bit range
  ValidationSettings decimal;
  palvalidator::parseValidationSettingOption("--permutation-seed", "12345", decimal);
  CHECK(*decimal.permutationSeed.value == 12345u);
  CHECK(decimal.permutationSeed.source == "--permutation-seed");
  ValidationSettings hex;
  palvalidator::parseValidationSettingOption("--permutation-seed", "0xBEEFBEEFC0FFEE00", hex);
  CHECK(*hex.permutationSeed.value == 0xBEEFBEEFC0FFEE00ull);
  ValidationSettings largest;
  palvalidator::parseValidationSettingOption("--permutation-seed", "18446744073709551615", largest);
  CHECK(*largest.permutationSeed.value == 18446744073709551615ull);
  for (const std::string bad : {"", "-1", "0x", "12a", "1.5", "18446744073709551616", "0xG1"})
  {
    INFO("value '" << bad << "'");
    ValidationSettings s;
    CHECK_THROWS_WITH(palvalidator::parseValidationSettingOption("--permutation-seed", bad, s),
                      ContainsSubstring("--permutation-seed: expected a whole number from 0 to 2^64-1"));
  }
  CHECK_THROWS_AS(palvalidator::parseValidationSettingOption("--permutation-seed", "7", decimal),
                  ValidationSettingsError);

  // The profile key: a JSON whole number, read without loss
  CHECK(*parse("\"permutationSeed\": 18446744073709551615").permutationSeed.value == 18446744073709551615ull);
  CHECK(parse("\"permutationSeed\": 42").permutationSeed.source == "profile");
  CHECK_THAT(parseError(profileText("\"permutationSeed\": \"0x2a\"")), ContainsSubstring("expected a whole number"));

  // Only the Unadjusted method's permutation test uses it
  CHECK_NOTHROW(palvalidator::checkOptionsApply(decimal, PipelineMode::PermutationAndBootstrap,
                                                ValidationMethod::Unadjusted));
  CHECK_THROWS_WITH(palvalidator::checkOptionsApply(decimal, PipelineMode::PermutationAndBootstrap,
                                                    ValidationMethod::Masters),
                    ContainsSubstring("--permutation-seed is not used by this run"));
  CHECK_THROWS_WITH(palvalidator::checkOptionsApply(decimal, PipelineMode::BootstrapOnly, std::nullopt),
                    ContainsSubstring("--permutation-seed is not used by this run"));

  // Never a missing setting: it has a default
  ValidationSettings s;
  palvalidator::mergeSettings(s, parse("\"pipeline\": \"permutation-only\", \"permutations\": 2000, "
                                       "\"pValueThreshold\": 0.1, \"sameDayExits\": false, "
                                       "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8, "
                                       "\"method\": \"unadjusted\", \"nullModel\": \"N1\""));
  CHECK(palvalidator::missingSettings(s).empty());

  // The report: after the null model, with its source, for the Unadjusted method
  ask(s, "");
  CHECK_THAT(palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt}),
             !ContainsSubstring("Permutation Seed"));
  s.permutationSeed.set(0xBEEFBEEFC0FFEE00ull, "default");
  CHECK_THAT(palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt}),
             ContainsSubstring("Synthetic Null Model: N1_MaxDestruction (gaps and day shapes shuffled independently "
                               "(Masters)) (profile)\nPermutation Seed: 0xbeefbeefc0ffee00 (default)\n"));
}

TEST_CASE("The cost model settings: profile keys, the fixed model's percentage, and the report",
          "[ValidationProfile]")
{
  const std::string base = "\"pipeline\": \"bootstrap-only\", \"bootstrapSamples\": 3000, "
                           "\"bootstrapType\": \"trade\", \"sameDayExits\": false, "
                           "\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8, "
                           "\"riskFreeRatePercent\": 3, \"riskPremiumPercent\": 5";
  auto report = [](ValidationSettings& s) {
    s.survivorFile.set("survivors.txt", "--survivor-file");
    return palvalidator::settingsReportLines(s, {"Some Policy (profile)", std::nullopt});
  };

  SECTION("the fixed model with its percentage")
  {
    ValidationSettings s = parse(base + ", \"costModel\": \"fixed\", \"costPerSidePercent\": 0.25");
    s.method.set(ValidationMethod::Unadjusted, "Bootstrap Analysis Only");
    palvalidator::dropUnusedProfileSettings(s, PipelineMode::BootstrapOnly, ValidationMethod::Unadjusted);
    CHECK(palvalidator::costModelKind(s) == palvalidator::CostModelKind::kFixedPerSide);
    CHECK(palvalidator::costPerSideFraction(s) == num::DefaultNumber("0.0025"));
    CHECK_THAT(report(s), ContainsSubstring("Cost Model: fixed per side, profit targets exempt (profile)\n"
                                            "Cost Per Side: 0.25000000% (profile)\n"));
  }
  SECTION("the fixed model's default percentage is 0.10%, exactly")
  {
    ValidationSettings s = parse(base + ", \"costModel\": \"fixed\"");
    s.method.set(ValidationMethod::Unadjusted, "Bootstrap Analysis Only");
    CHECK(palvalidator::costPerSideFraction(s) == num::DefaultNumber("0.001"));
    CHECK_THAT(report(s), ContainsSubstring("Cost Per Side: 0.10000000% (default)\n"));
  }
  SECTION("a profile's percentage is not used with the tick/ATR model, and is listed")
  {
    ValidationSettings s = parse(base + ", \"costPerSidePercent\": 0.25");
    palvalidator::dropUnusedProfileSettings(s, PipelineMode::BootstrapOnly, ValidationMethod::Unadjusted);
    CHECK_FALSE(s.costPerSidePercent.isSet());
    CHECK(s.notUsedProfileKeys == std::vector<std::string>{"costPerSidePercent"});
  }
  SECTION("the cost settings are not used in Permutation Testing Only mode")
  {
    ValidationSettings s = parse("\"pipeline\": \"permutation-only\", \"costModel\": \"fixed\"");
    palvalidator::dropUnusedProfileSettings(s, PipelineMode::PermutationOnly, std::nullopt);
    CHECK_FALSE(s.costModel.isSet());
    CHECK(s.notUsedProfileKeys == std::vector<std::string>{"costModel"});
  }
  SECTION("the cost settings are never missing")
  {
    const auto missing = palvalidator::missingSettings(parse(base));
    CHECK(std::find(missing.begin(), missing.end(), "costModel") == missing.end());
    CHECK(std::find(missing.begin(), missing.end(), "costPerSidePercent") == missing.end());
  }
  SECTION("bad values")
  {
    CHECK_THAT(parseError(profileText("\"costModel\": \"edge\"")), ContainsSubstring("tick-atr or fixed"));
    CHECK_THAT(parseError(profileText("\"costPerSidePercent\": \"0.1\"")), ContainsSubstring("a number"));
  }
}
