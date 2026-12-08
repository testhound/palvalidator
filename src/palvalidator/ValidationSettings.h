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
    Setting<double> riskFreeRatePercent;
    Setting<double> riskPremiumPercent;
  };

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
