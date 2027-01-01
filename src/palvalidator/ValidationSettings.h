#pragma once

// ValidationSettings.h - palvalidator's validation settings, each with where its value came from
// (DESIGN.md 9.6).
//
// Every question palvalidator asks has a command-line option. A setting is taken from its option,
// otherwise asked, in the order and with the text palvalidator has always used; a question whose
// setting is already given is skipped. The source of every value is kept for the configuration
// summary. Profiles (step P-2) will add a source between the command line and the prompt.
//
// The permutation-test policy question stays in main (PolicySelector); its option is parsed here.

#include <cstdint>
#include <istream>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "SyntheticNullModel.h"
#include "TradeExitSettings.h"
#include "utils/StrategyRunOptions.h"
#include "utils/ValidationTypes.h"

namespace palvalidator
{
  /// A bad option or value, a setting given twice, or an option the run does not use. palvalidator
  /// prints "Error: " and the message and stops before the run.
  class ValidationSettingsError : public std::runtime_error
  {
  public:
    using std::runtime_error::runtime_error;
  };

  /// The trade cost model (DESIGN.md 9.7): tick/ATR by exit type (the default), or a fixed
  /// percentage per side.
  enum class CostModelKind
  {
    kTickAtr,
    kFixedPerSide
  };

  /// The Unadjusted method's permutation-test design (--permutation-design): which permutations
  /// count and with which statistic.
  enum class PermutationDesign
  {
    /// The total log return, with permutations whose trade count is within the matching tolerance
    /// of the real pattern's (the default).
    kMatched,
    /// The chosen permutation-test policy's statistic, with the permutations on which it is defined
    /// (at least its minimum trades and bars).
    kValidOnly
  };

  /// One setting: its value once known, and where the value came from: the option as typed
  /// ("--permutations"), "prompt", "prompt, default" (Enter) or a fixed source.
  template <typename T> struct Setting
  {
    std::optional<T> value;
    std::string source;

    bool isSet() const { return value.has_value(); }
    bool fromCommandLine() const { return source.rfind("--", 0) == 0; }
    void set(T v, std::string from)
    {
      value = std::move(v);
      source = std::move(from);
    }
  };

  struct ValidationSettings
  {
    Setting<utils::PipelineMode> pipeline;
    Setting<std::string> survivorFile;
    Setting<unsigned long> permutations;
    Setting<double> pValueThreshold;
    Setting<unsigned int> bootstrapSamples;
    Setting<bool> tradeLevelBootstrapping;
    Setting<bool> sameDayExits;
    Setting<unsigned int> maxHoldingBarsLong;
    Setting<unsigned int> maxHoldingBarsShort;
    Setting<utils::ValidationMethod> method;
    Setting<double> falseDiscoveryRate;
    Setting<bool> partitionByFamily;
    /// An enabled class name, or "default" (the policy file's default); resolved in main.
    Setting<std::string> permutationPolicy;
    Setting<mkc_timeseries::SyntheticNullModel> nullModel;
    /// The Unadjusted method's permutation master seed (--permutation-seed; DESIGN.md 8.9).
    Setting<std::uint64_t> permutationSeed;
    /// The Unadjusted method's permutation-test design (--permutation-design; default matched).
    Setting<PermutationDesign> permutationDesign;
    /// The matched design's trade-count tolerance (--match-tolerance; default 0.25, i.e. +-25%).
    Setting<double> matchTolerance;
    /// The Unadjusted method's Besag-Clifford count of extremes (--bc-extremes; default 10).
    Setting<unsigned int> besagCliffordExtremes;
    /// The Unadjusted method's target number of accepted permutations (--target-permutations;
    /// default 1000).
    Setting<unsigned int> targetPermutations;
    /// The Unadjusted method's cap on permutation draws (--max-permutations; default 20,000). See
    /// sequentialPermutationCap for its precedence over --permutations.
    Setting<unsigned long> maxPermutations;
    Setting<double> riskFreeRatePercent;
    Setting<double> riskPremiumPercent;
    Setting<CostModelKind> costModel;
    /// The fixed model's cost per side, in percent; used only with CostModelKind::kFixedPerSide.
    Setting<double> costPerSidePercent;

    /// Profile keys whose settings this run does not use (dropUnusedProfileSettings), in the order
    /// of the question table; listed in the summary and reports.
    std::vector<std::string> notUsedProfileKeys;
  };

  /// Every profile key, in the question table's order (DESIGN.md 9.6).
  std::vector<std::string> settingKeys();

  /// Parses one profile setting, given as text (a JSON string as is, a number in its shortest form,
  /// true/false as yes/no), with the checks of its option; the source is "profile" and messages name
  /// the key. Throws ValidationSettingsError.
  void parseProfileSetting(const std::string& key, const std::string& value, ValidationSettings& settings);

  /// Copies into `into` every setting `from` has and `into` has not (command line, then profile).
  void mergeSettings(ValidationSettings& into, const ValidationSettings& from);

  /// Removes the profile's settings that a run in this mode (and, once known, with this method) does
  /// not use, recording their keys in notUsedProfileKeys (DESIGN.md 9.6, decision 3).
  void dropUnusedProfileSettings(ValidationSettings& settings, utils::PipelineMode pipeline,
                                 std::optional<utils::ValidationMethod> method);

  /// For --no-prompts: the profile keys of the settings the run needs and nothing gives, in the
  /// question table's order. Without a pipeline mode, only "pipeline" (the rest depends on it);
  /// without a method in a permutation mode, "method" and the settings every method needs. The
  /// policy and the null model are never missing: they have defaults that are not answers.
  std::vector<std::string> missingSettings(const ValidationSettings& settings);

  /// Whether `option` is one of the validation-setting options (each takes a value).
  bool isValidationSettingOption(const std::string& option);

  /// Parses one validation-setting option and its value into `settings`. Throws
  /// ValidationSettingsError for a bad value, a setting given twice, or --max-hold together with
  /// --max-hold-long or --max-hold-short.
  void parseValidationSettingOption(const std::string& option, const std::string& value,
                                    ValidationSettings& settings);

  /// Throws ValidationSettingsError if an option given on the command line is not used by a run in
  /// this pipeline mode (and, once known, with this method). Without a method, only the checks that
  /// depend on the pipeline mode alone are made.
  void checkOptionsApply(const ValidationSettings& settings, utils::PipelineMode pipeline,
                         std::optional<utils::ValidationMethod> method);

  /// Asks, on `out` and from `in`, every question from the pipeline mode to the pattern
  /// partitioning whose setting is not set yet, in palvalidator's order and words: pipeline mode,
  /// survivor file, permutations, p-value threshold, bootstrap samples, bootstrap type, the exit
  /// rules, validation method, false discovery rate, partitioning. Questions that do not apply to the
  /// run are not asked and their settings stay unset (Bootstrap Analysis Only sets the method to
  /// Unadjusted). Checks the command-line options against the pipeline mode and the method as soon
  /// as each is known (checkOptionsApply). `searchExits`: the search's exit rules from the settings
  /// file, shown for reference.
  void askValidationSettings(std::istream& in, std::ostream& out, ValidationSettings& settings,
                             const std::optional<mkc_palsetup::TradeExitSettings>& searchExits);

  /// The exit-rule questions only (same-day exits, then each side's maximum holding period), for the
  /// settings not set yet; nothing is printed if all three are set.
  void askExitRuleSettings(std::istream& in, std::ostream& out, ValidationSettings& settings,
                           const std::optional<mkc_palsetup::TradeExitSettings>& searchExits);

  /// The risk-free rate and premium questions, asked only in the bootstrap modes (Full and
  /// Bootstrap Analysis Only), where the meta-strategy uses them (DESIGN.md 9.6, decision 6).
  void askRiskSettings(std::istream& in, std::ostream& out, ValidationSettings& settings);

  /// The risk parameters as fractions: the prompt's defaults exactly as before ("0.03", "0.05")
  /// when Enter was pressed, otherwise percent / 100. Zero for a setting not set.
  utils::RiskParameters riskParameters(const ValidationSettings& settings);

  /// The permutation-test design: the setting, or the matched design when it is not set.
  PermutationDesign permutationDesign(const ValidationSettings& settings);

  /// The Unadjusted method's default cap on permutation draws (kDefaultMaxPermutations).
  inline constexpr unsigned long kDefaultMaxPermutations = 20000;

  /// The Unadjusted method's cap on permutation draws, in order of precedence:
  /// --max-permutations on the command line; --permutations on the command line; maxPermutations
  /// in the profile; kDefaultMaxPermutations. A profile's permutations value (shared with the
  /// Benjamini-Hochberg, Masters and Romano-Wolf methods) does not set it.
  unsigned long sequentialPermutationCap(const ValidationSettings& settings);

  /// Where sequentialPermutationCap's value comes from: "--max-permutations", "--permutations",
  /// "profile" or "default".
  std::string sequentialPermutationCapSource(const ValidationSettings& settings);

  /// The design as reported: "matched" or "valid-only".
  std::string permutationDesignText(PermutationDesign design);

  /// The cost model: the setting, or tick/ATR when it is not set.
  CostModelKind costModelKind(const ValidationSettings& settings);

  /// The fixed model's cost per side as a fraction: 0.001 (0.10%) when not set, otherwise
  /// percent / 100.
  num::DefaultNumber costPerSideFraction(const ValidationSettings& settings);

  /// The exit rules; every exit setting must be set.
  utils::StrategyRunOptions strategyRunOptions(const ValidationSettings& settings);

  /// " (source)" for the summary; empty for a setting not set.
  template <typename T> std::string sourceSuffix(const Setting<T>& setting)
  {
    return setting.isSet() && !setting.source.empty() ? " (" + setting.source + ")" : std::string();
  }

  bool isPermutationMode(utils::PipelineMode mode);
  bool isBootstrapMode(utils::PipelineMode mode);
}
