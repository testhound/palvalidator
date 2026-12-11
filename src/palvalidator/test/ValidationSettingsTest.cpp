// ValidationSettingsTest.cpp - palvalidator's validation settings (DESIGN.md 9.6, step P-1): the
// command-line options, the questions skipped when an option gives the setting, the questions'
// text and order unchanged otherwise, each value's source, and options the run does not use.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "ValidationSettings.h"

using Catch::Matchers::ContainsSubstring;
using palvalidator::ValidationSettings;
using palvalidator::ValidationSettingsError;
using palvalidator::utils::PipelineMode;
using palvalidator::utils::ValidationMethod;

namespace
{
  ValidationSettings withOptions(const std::vector<std::pair<std::string, std::string>>& options)
  {
    ValidationSettings s;
    for (const auto& [option, value] : options)
      palvalidator::parseValidationSettingOption(option, value, s);
    return s;
  }

  // Asks every remaining question (askValidationSettings, then askRiskSettings, as main does) and
  // returns the text printed.
  std::string ask(ValidationSettings& s, const std::string& answers,
                  const std::optional<mkc_palsetup::TradeExitSettings>& search = std::nullopt)
  {
    std::istringstream in(answers);
    std::ostringstream out;
    palvalidator::askValidationSettings(in, out, s, search);
    palvalidator::askRiskSettings(in, out, s);
    return out.str();
  }

  const std::string kPipelineQuestion = "\nChoose pipeline execution mode:\n"
                                        "  1. Full Pipeline (Permutation + Bootstrap) - Default\n"
                                        "  2. Permutation Testing Only\n"
                                        "  3. Bootstrap Analysis Only\n"
                                        "Enter choice (1, 2, or 3): ";
  const std::string kPermutationQuestions =
    "\nEnter number of permutations (default: 10000): Enter p-value threshold (default: 0.05): ";
  const std::string kBootstrapQuestions = "\nEnter number of bootstrap samples (default: 15000): "
                                          "\nChoose bootstrapping type:\n"
                                          "  1. Bar Level Bootstrapping\n"
                                          "  2. Trade Level Bootstrapping (default)\n"
                                          "Enter choice (1 or 2): Selected: Trade Level Bootstrapping (default)\n";
  const std::string kExitQuestions =
    "\nEnable same day exits?\n"
    "  1. No (default)\n"
    "  2. Yes\n"
    "Enter choice (1 or 2): Selected: Same day exits disabled (default)\n"
    "\nEnter max holding period for LONG positions in bars (default: 8, 0 = unlimited): "
    "Enter max holding period for SHORT positions in bars (default: 8, 0 = unlimited): "
    "Max holding period: 8 bars (symmetric)\n";
  const std::string kMethodQuestion = "\nChoose validation method:\n"
                                      "  1. Masters\n"
                                      "  2. Romano-Wolf\n"
                                      "  3. Benjamini-Hochberg\n"
                                      "  4. Unadjusted (default)\n"
                                      "Enter choice (1, 2, 3, or 4): ";
  const std::string kRiskQuestions =
    "\nEnter risk-free rate of return in % (default: 3): Enter risk premium in % (default: 5): ";

  struct TempFile
  {
    std::filesystem::path path;
    explicit TempFile(const std::string& contents)
      : path(std::filesystem::temp_directory_path() / "palvalidator_validation_settings_survivors.txt")
    {
      std::ofstream(path) << contents;
    }
    ~TempFile() { std::filesystem::remove(path); }
  };
}

TEST_CASE("No options: every question, in the order and words palvalidator always used", "[ValidationSettings]")
{
  ValidationSettings s;
  const std::string text = ask(s, std::string(11, '\n'));
  CHECK(text == kPipelineQuestion + kPermutationQuestions + kBootstrapQuestions + kExitQuestions + kMethodQuestion +
                  kRiskQuestions);

  CHECK(*s.pipeline.value == PipelineMode::PermutationAndBootstrap);
  CHECK(*s.permutations.value == 10000);
  CHECK(*s.pValueThreshold.value == 0.05);
  CHECK(*s.bootstrapSamples.value == 15000);
  CHECK(*s.tradeLevelBootstrapping.value);
  CHECK_FALSE(*s.sameDayExits.value);
  CHECK(*s.maxHoldingBarsLong.value == 8);
  CHECK(*s.maxHoldingBarsShort.value == 8);
  CHECK(*s.method.value == ValidationMethod::Unadjusted);
  CHECK_FALSE(s.falseDiscoveryRate.isSet());
  CHECK_FALSE(s.partitionByFamily.isSet());
  CHECK(s.pipeline.source == "prompt, default");
  CHECK(s.method.source == "prompt, default");
  CHECK(palvalidator::sourceSuffix(s.permutations) == " (prompt, default)");

  // Enter gives exactly the defaults palvalidator always used.
  const auto risk = palvalidator::riskParameters(s);
  CHECK(risk.riskFreeRate == num::DefaultNumber("0.03"));
  CHECK(risk.riskPremium == num::DefaultNumber("0.05"));
}

TEST_CASE("Typed answers: values and the source prompt", "[ValidationSettings]")
{
  ValidationSettings s;
  // Full; 2000 permutations, p 0.01; 500 samples, bar level; same-day exits, 5/12; BH, FDR 0.2,
  // family partitioning; risk-free 2.5, premium 4.
  ask(s, "1\n2000\n0.01\n500\n1\n2\n5\n12\n3\n0.2\n2\n2.5\n4\n");
  CHECK(*s.permutations.value == 2000);
  CHECK(*s.pValueThreshold.value == 0.01);
  CHECK(*s.bootstrapSamples.value == 500);
  CHECK_FALSE(*s.tradeLevelBootstrapping.value);
  CHECK(*s.sameDayExits.value);
  CHECK(*s.maxHoldingBarsLong.value == 5);
  CHECK(*s.maxHoldingBarsShort.value == 12);
  CHECK(*s.method.value == ValidationMethod::BenjaminiHochberg);
  CHECK(*s.falseDiscoveryRate.value == 0.2);
  CHECK(*s.partitionByFamily.value);
  CHECK(s.permutations.source == "prompt");
  CHECK(s.pipeline.source == "prompt");
  const auto risk = palvalidator::riskParameters(s);
  CHECK(risk.riskFreeRate == num::DefaultNumber(2.5 / 100.0));
  CHECK(risk.riskPremium == num::DefaultNumber(4.0 / 100.0));
}

TEST_CASE("Options answer their questions, which are not asked", "[ValidationSettings]")
{
  ValidationSettings s = withOptions({{"--pipeline", "full"},
                                      {"--permutations", "2000"},
                                      {"--p-value-threshold", "0.01"},
                                      {"--bootstrap-samples", "500"},
                                      {"--bootstrap-type", "bar"},
                                      {"--same-day-exits", "yes"},
                                      {"--max-hold-long", "5"},
                                      {"--max-hold-short", "12"},
                                      {"--method", "benjamini-hochberg"},
                                      {"--fdr", "0.2"},
                                      {"--partition-by-family", "yes"},
                                      {"--risk-free-rate", "2.5"},
                                      {"--risk-premium", "4"}});
  CHECK(ask(s, "") == "");
  CHECK(*s.permutations.value == 2000);
  CHECK(*s.pValueThreshold.value == 0.01);
  CHECK(*s.bootstrapSamples.value == 500);
  CHECK_FALSE(*s.tradeLevelBootstrapping.value);
  CHECK(*s.sameDayExits.value);
  CHECK(*s.maxHoldingBarsLong.value == 5);
  CHECK(*s.maxHoldingBarsShort.value == 12);
  CHECK(*s.method.value == ValidationMethod::BenjaminiHochberg);
  CHECK(*s.falseDiscoveryRate.value == 0.2);
  CHECK(*s.partitionByFamily.value);
  CHECK(s.falseDiscoveryRate.source == "--fdr");
  CHECK(palvalidator::sourceSuffix(s.method) == " (--method)");

  // The same values as answers typed give the same risk parameters.
  ValidationSettings typed;
  ask(typed, "1\n2000\n0.01\n500\n1\n2\n5\n12\n3\n0.2\n2\n2.5\n4\n");
  CHECK(palvalidator::riskParameters(s).riskFreeRate == palvalidator::riskParameters(typed).riskFreeRate);
  CHECK(palvalidator::riskParameters(s).riskPremium == palvalidator::riskParameters(typed).riskPremium);
}

TEST_CASE("Some options: the other questions are asked in order, each group opening with a blank line",
          "[ValidationSettings]")
{
  ValidationSettings s = withOptions({{"--permutations", "2000"}, {"--same-day-exits", "no"},
                                      {"--max-hold-long", "5"}, {"--risk-free-rate", "3"}});
  const std::string text = ask(s, std::string(8, '\n'));
  CHECK(text == kPipelineQuestion + "\nEnter p-value threshold (default: 0.05): " + kBootstrapQuestions +
                  "\nEnter max holding period for SHORT positions in bars (default: 8, 0 = unlimited): "
                  "Max holding period: long=5 bars, short=8 bars (asymmetric)\n" +
                  kMethodQuestion + "\nEnter risk premium in % (default: 5): ");
  CHECK(s.sameDayExits.source == "--same-day-exits");
  CHECK(s.maxHoldingBarsShort.source == "prompt, default");
}

TEST_CASE("Settings mode: the search's exit rules are shown only with the exit questions asked",
          "[ValidationSettings]")
{
  const mkc_palsetup::TradeExitSettings search{true, 0, 0};
  ValidationSettings all = withOptions({{"--pipeline", "permutation-only"}, {"--max-hold", "6"}});
  const std::string text = ask(all, std::string(6, '\n'), search);
  CHECK_THAT(text, ContainsSubstring("The search's exit rules (settings file, for reference)"));
  CHECK_THAT(text, ContainsSubstring("Enable same day exits? (the search used: Yes)"));
  CHECK_THAT(text, !ContainsSubstring("max holding period for LONG"));
  CHECK(*all.maxHoldingBarsLong.value == 6);
  CHECK(*all.maxHoldingBarsShort.value == 6);

  ValidationSettings none = withOptions({{"--pipeline", "permutation-only"}, {"--same-day-exits", "no"},
                                         {"--max-hold", "6"}});
  CHECK_THAT(ask(none, std::string(6, '\n'), search), !ContainsSubstring("exit rules"));
}

TEST_CASE("Permutation Testing Only: no bootstrap or risk questions (decision 6)", "[ValidationSettings]")
{
  ValidationSettings s;
  const std::string text = ask(s, "2\n\n\n\n\n\n\n");
  CHECK(text == kPipelineQuestion + kPermutationQuestions + kExitQuestions + kMethodQuestion);
  CHECK_FALSE(s.riskFreeRatePercent.isSet());
  CHECK_FALSE(s.bootstrapSamples.isSet());
}

TEST_CASE("Bootstrap Analysis Only: the survivor file; the method is Unadjusted", "[ValidationSettings]")
{
  TempFile survivors("some survivors\n");
  ValidationSettings s;
  const std::string text = ask(s, "3\n" + survivors.path.string() + "\n\n\n\n\n\n\n\n");
  CHECK(text == kPipelineQuestion + "Enter path to Monte Carlo survivor strategies file: " + kBootstrapQuestions +
                  kExitQuestions +
                  "\nBootstrap-only mode: Using Unadjusted validation method (no multiple testing correction)\n" +
                  kRiskQuestions);
  CHECK(*s.method.value == ValidationMethod::Unadjusted);
  CHECK(s.method.source == "Bootstrap Analysis Only");
  CHECK(*s.survivorFile.value == survivors.path.string());

  ValidationSettings missing;
  CHECK_THROWS_WITH(ask(missing, "3\n/no/such/survivors.txt\n"),
                    "Invalid or missing Monte Carlo survivor file: /no/such/survivors.txt");

  ValidationSettings given = withOptions({{"--pipeline", "bootstrap-only"}, {"--survivor-file", survivors.path.string()}});
  CHECK_THAT(ask(given, std::string(7, '\n')), !ContainsSubstring("survivor strategies file"));
  CHECK_THROWS_WITH(withOptions({{"--survivor-file", "/no/such/survivors.txt"}}),
                    "--survivor-file: invalid or missing Monte Carlo survivor file: /no/such/survivors.txt");
}

TEST_CASE("Bad option values are errors", "[ValidationSettings]")
{
  const std::vector<std::pair<std::string, std::string>> bad = {
    {"--pipeline", "both"},         {"--permutations", "0"},       {"--permutations", "10k"},
    {"--permutations", "-5"},       {"--p-value-threshold", "0"},  {"--p-value-threshold", "1"},
    {"--p-value-threshold", "x"},   {"--p-value-threshold", "0.05x"}, {"--bootstrap-samples", "0"},
    {"--bootstrap-type", "block"},  {"--same-day-exits", "true"},  {"--max-hold-long", "-1"},
    {"--max-hold", "8.5"},          {"--method", "holm"},          {"--fdr", "1.5"},
    {"--false-discovery-rate", "0"}, {"--partition-by-family", "1"}, {"--null-model", "N3"},
    {"--risk-free-rate", "100"},    {"--risk-premium", "nan"},     {"--permutation-policy", ""},
    {"--cost-model", "edge"},       {"--cost-per-side", "-0.1"},   {"--cost-per-side", "100"}};
  for (const auto& [option, value] : bad) {
    INFO(option << " " << value);
    CHECK_THROWS_AS(withOptions({{option, value}}), ValidationSettingsError);
  }

  // Case is ignored in words; 0 holding bars means unlimited.
  ValidationSettings ok = withOptions({{"--method", "Romano-Wolf"}, {"--same-day-exits", "YES"},
                                       {"--null-model", "n0"}, {"--max-hold-long", "0"}});
  CHECK(*ok.method.value == ValidationMethod::RomanoWolf);
  CHECK(*ok.sameDayExits.value);
  CHECK(*ok.maxHoldingBarsLong.value == 0);
  CHECK(palvalidator::isValidationSettingOption("--fdr"));
  CHECK_FALSE(palvalidator::isValidationSettingOption("--settings"));
}

TEST_CASE("A setting given twice is an error, including through an alias or --max-hold", "[ValidationSettings]")
{
  CHECK_THROWS_WITH(withOptions({{"--permutations", "100"}, {"--permutations", "200"}}),
                    "--permutations: given twice");
  CHECK_THROWS_WITH(withOptions({{"--fdr", "0.1"}, {"--false-discovery-rate", "0.2"}}),
                    "--false-discovery-rate: given twice (also as --fdr)");
  const std::string conflict =
    "--max-hold sets both holding periods; give it or --max-hold-long/--max-hold-short, not both";
  CHECK_THROWS_WITH(withOptions({{"--max-hold", "5"}, {"--max-hold-long", "6"}}), conflict);
  CHECK_THROWS_WITH(withOptions({{"--max-hold-short", "6"}, {"--max-hold", "5"}}), conflict);
  CHECK_THROWS_WITH(withOptions({{"--max-hold", "5"}, {"--max-hold", "6"}}), "--max-hold: given twice");
  CHECK_NOTHROW(withOptions({{"--max-hold-long", "5"}, {"--max-hold-short", "6"}}));
}

TEST_CASE("An option the run does not use is an error, before the questions it would follow",
          "[ValidationSettings]")
{
  auto error = [](const std::vector<std::pair<std::string, std::string>>& options, const std::string& answers) {
    ValidationSettings s = withOptions(options);
    std::istringstream in(answers);
    std::ostringstream out;
    try {
      palvalidator::askValidationSettings(in, out, s, std::nullopt);
      palvalidator::askRiskSettings(in, out, s);
    }
    catch (const ValidationSettingsError& e) {
      return std::make_pair(std::string(e.what()), out.str());
    }
    return std::make_pair(std::string(), out.str());
  };

  // Decided by options alone: nothing is asked.
  auto [fdrMasters, asked1] = error({{"--method", "masters"}, {"--fdr", "0.1"}, {"--pipeline", "full"}}, "");
  CHECK_THAT(fdrMasters, ContainsSubstring("--fdr is not used by this run: it applies only with the "
                                           "Benjamini-Hochberg method"));
  CHECK(asked1.empty());
  CHECK_THAT(error({{"--pipeline", "permutation-only"}, {"--bootstrap-samples", "100"}}, "").first,
             ContainsSubstring("--bootstrap-samples is not used by this run: it applies only in the bootstrap modes"));
  CHECK_THAT(error({{"--pipeline", "permutation-only"}, {"--risk-free-rate", "3"}}, "").first,
             ContainsSubstring("--risk-free-rate is not used by this run"));
  CHECK_THAT(error({{"--pipeline", "bootstrap-only"}, {"--method", "masters"}}, "").first,
             ContainsSubstring("Bootstrap Analysis Only always uses the Unadjusted method"));
  CHECK_THAT(error({{"--pipeline", "bootstrap-only"}, {"--null-model", "N0"}}, "").first,
             ContainsSubstring("--null-model is not used by this run"));
  CHECK_THAT(error({{"--pipeline", "bootstrap-only"}, {"--permutation-policy", "default"}}, "").first,
             ContainsSubstring("--permutation-policy is not used by this run"));
  CHECK_THAT(error({{"--pipeline", "full"}, {"--survivor-file", __FILE__}}, "").first,
             ContainsSubstring("--survivor-file is not used by this run: it applies only in Bootstrap Analysis Only"));
  CHECK_THAT(error({{"--method", "unadjusted"}, {"--partition-by-family", "no"}, {"--pipeline", "full"}}, "").first,
             ContainsSubstring("--partition-by-family is not used by this run"));
  CHECK_THAT(error({{"--method", "romano-wolf"}, {"--null-model", "N2"}, {"--pipeline", "full"}}, "").first,
             ContainsSubstring("the other methods always use N1_MaxDestruction"));

  // The method answered at the prompt: the error comes right after that answer.
  auto [fdrPrompt, asked2] = error({{"--fdr", "0.1"}, {"--pipeline", "permutation-only"}}, "\n\n\n\n\n1\n");
  CHECK_THAT(fdrPrompt, ContainsSubstring("--fdr is not used by this run"));
  CHECK_THAT(asked2, ContainsSubstring("Enter choice (1, 2, 3, or 4): "));
  CHECK_THAT(asked2, !ContainsSubstring("Pattern Partitioning"));

  // The pipeline mode answered at the prompt: the error comes right after it.
  auto [samplesPrompt, asked3] = error({{"--bootstrap-samples", "100"}}, "2\n");
  CHECK_THAT(samplesPrompt, ContainsSubstring("--bootstrap-samples is not used by this run"));
  CHECK(asked3 == kPipelineQuestion);

  // Used settings are fine.
  CHECK(error({{"--pipeline", "full"}, {"--method", "benjamini-hochberg"}, {"--fdr", "0.1"},
               {"--partition-by-family", "no"}, {"--permutation-policy", "default"}},
              std::string(10, '\n')).first.empty());
  CHECK(error({{"--pipeline", "permutation-only"}, {"--method", "unadjusted"}, {"--null-model", "N0"}},
              std::string(10, '\n')).first.empty());
}

TEST_CASE("The cost model options", "[ValidationSettings]")
{
  ValidationSettings fixed = withOptions({{"--cost-model", "Fixed"}, {"--cost-per-side", "0"}});
  CHECK(palvalidator::costModelKind(fixed) == palvalidator::CostModelKind::kFixedPerSide);
  CHECK(palvalidator::costPerSideFraction(fixed) == num::DefaultNumber("0"));
  CHECK_NOTHROW(palvalidator::checkOptionsApply(fixed, PipelineMode::BootstrapOnly, ValidationMethod::Unadjusted));

  CHECK(palvalidator::costModelKind(ValidationSettings{}) == palvalidator::CostModelKind::kTickAtr);

  // The percentage applies only to the fixed model; the model only to the bootstrap modes.
  ValidationSettings percentOnly = withOptions({{"--cost-per-side", "0.2"}});
  CHECK_THROWS_WITH(palvalidator::checkOptionsApply(percentOnly, PipelineMode::BootstrapOnly,
                                                    ValidationMethod::Unadjusted),
                    ContainsSubstring("--cost-per-side is not used by this run: it applies only with the fixed "
                                      "cost model"));
  ValidationSettings model = withOptions({{"--cost-model", "tick-atr"}});
  CHECK_THROWS_WITH(palvalidator::checkOptionsApply(model, PipelineMode::PermutationOnly, std::nullopt),
                    ContainsSubstring("--cost-model is not used by this run"));
}

TEST_CASE("The Unadjusted method's cap on permutation draws", "[ValidationSettings]")
{
  using palvalidator::sequentialPermutationCap;
  using palvalidator::sequentialPermutationCapSource;

  // Nothing given: the default, 20,000.
  CHECK(sequentialPermutationCap(ValidationSettings{}) == 20000);
  CHECK(sequentialPermutationCapSource(ValidationSettings{}) == "default");

  // A profile's permutations value (shared with the other methods) does not set the cap; its
  // maxPermutations does.
  ValidationSettings profile;
  palvalidator::parseProfileSetting("permutations", "5000", profile);
  CHECK(sequentialPermutationCap(profile) == 20000);
  palvalidator::parseProfileSetting("maxPermutations", "15000", profile);
  CHECK(sequentialPermutationCap(profile) == 15000);
  CHECK(sequentialPermutationCapSource(profile) == "profile");

  // --permutations on the command line overrides the profile's maxPermutations.
  ValidationSettings permutationsOption = withOptions({{"--permutations", "25000"}});
  palvalidator::parseProfileSetting("maxPermutations", "15000", permutationsOption);
  CHECK(sequentialPermutationCap(permutationsOption) == 25000);
  CHECK(sequentialPermutationCapSource(permutationsOption) == "--permutations");

  // --max-permutations on the command line comes first.
  ValidationSettings both = withOptions({{"--permutations", "20000"}, {"--max-permutations", "30000"}});
  CHECK(sequentialPermutationCap(both) == 30000);
  CHECK(sequentialPermutationCapSource(both) == "--max-permutations");

  // It applies only to the Unadjusted method.
  ValidationSettings masters = withOptions({{"--max-permutations", "30000"}});
  CHECK_THROWS_WITH(palvalidator::checkOptionsApply(masters, PipelineMode::PermutationOnly, ValidationMethod::Masters),
                    ContainsSubstring("--max-permutations is not used by this run"));
}
