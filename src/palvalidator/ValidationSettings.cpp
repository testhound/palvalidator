// ValidationSettings.cpp - palvalidator's validation settings and their questions (DESIGN.md 9.6).
//
// The question text and order are those main.cpp has always used (moved here unchanged), except
// that the risk questions are no longer asked in Permutation Testing Only mode (decision 6).

#include "ValidationSettings.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

#include "utils/OutputUtils.h"

namespace palvalidator
{
  using utils::PipelineMode;
  using utils::ValidationMethod;

  namespace
  {
    const char* const kPermutationModes = "in the permutation modes (Full Pipeline, Permutation Testing Only)";
    const char* const kBootstrapModes = "in the bootstrap modes (Full Pipeline, Bootstrap Analysis Only)";

    std::string lower(std::string s)
    {
      std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
      return s;
    }

    std::string badValue(const std::string& option, const std::string& value, const std::string& expected)
    {
      return option + ": expected " + expected + ", got '" + value + "'";
    }

    unsigned long parseCount(const std::string& option, const std::string& value, unsigned long minimum,
                             unsigned long maximum)
    {
      const std::string expected = "a whole number from " + std::to_string(minimum);
      if (value.empty() || value.size() > 18 ||
          !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); }))
        throw ValidationSettingsError(badValue(option, value, expected));
      const unsigned long n = std::stoul(value);
      if (n < minimum || n > maximum)
        throw ValidationSettingsError(badValue(option, value, expected));
      return n;
    }

    // A finite number strictly between `low` and `high`.
    double parseNumber(const std::string& option, const std::string& value, double low, double high,
                       const std::string& expected)
    {
      std::size_t used = 0;
      double x = 0.0;
      try {
        x = std::stod(value, &used);
      }
      catch (const std::exception&) {
        throw ValidationSettingsError(badValue(option, value, expected));
      }
      if (used != value.size() || !std::isfinite(x) || !(x > low && x < high))
        throw ValidationSettingsError(badValue(option, value, expected));
      return x;
    }

    bool parseYesNo(const std::string& option, const std::string& value)
    {
      const std::string v = lower(value);
      if (v == "yes")
        return true;
      if (v == "no")
        return false;
      throw ValidationSettingsError(badValue(option, value, "yes or no"));
    }

    template <typename T> void setOnce(Setting<T>& setting, T value, const std::string& option)
    {
      if (setting.isSet())
        throw ValidationSettingsError(option + ": given twice" +
                                      (setting.source != option ? " (also as " + setting.source + ")" : ""));
      setting.set(std::move(value), option);
    }

    std::string answer(std::istream& in)
    {
      std::string input;
      std::getline(in, input);
      return input;
    }

    const char* sourceOf(const std::string& input) { return input.empty() ? "prompt, default" : "prompt"; }

    void checkApplies(bool given, bool used, const std::string& option, const std::string& where)
    {
      if (given && !used)
        throw ValidationSettingsError(option + " is not used by this run: it applies only " + where + ".");
    }
  }

  bool isPermutationMode(PipelineMode mode)
  {
    return mode == PipelineMode::PermutationAndBootstrap || mode == PipelineMode::PermutationOnly;
  }

  bool isBootstrapMode(PipelineMode mode)
  {
    return mode == PipelineMode::PermutationAndBootstrap || mode == PipelineMode::BootstrapOnly;
  }

  bool isValidationSettingOption(const std::string& option)
  {
    static const char* const kOptions[] = {
      "--pipeline", "--survivor-file", "--permutations", "--p-value-threshold", "--bootstrap-samples",
      "--bootstrap-type", "--same-day-exits", "--max-hold", "--max-hold-long", "--max-hold-short",
      "--method", "--false-discovery-rate", "--fdr", "--partition-by-family", "--permutation-policy",
      "--null-model", "--risk-free-rate", "--risk-premium"};
    return std::find_if(std::begin(kOptions), std::end(kOptions),
                        [&](const char* o) { return option == o; }) != std::end(kOptions);
  }

  void parseValidationSettingOption(const std::string& option, const std::string& value, ValidationSettings& s)
  {
    const unsigned int kMaxUnsigned = std::numeric_limits<unsigned int>::max();
    const std::string v = lower(value);

    if (option == "--pipeline") {
      PipelineMode mode;
      if (v == "full")
        mode = PipelineMode::PermutationAndBootstrap;
      else if (v == "permutation-only")
        mode = PipelineMode::PermutationOnly;
      else if (v == "bootstrap-only")
        mode = PipelineMode::BootstrapOnly;
      else
        throw ValidationSettingsError(badValue(option, value, "full, permutation-only or bootstrap-only"));
      setOnce(s.pipeline, mode, option);
    }
    else if (option == "--survivor-file") {
      if (value.empty())
        throw ValidationSettingsError(option + ": expected a file name");
      if (!utils::validateSurvivorFile(value))
        throw ValidationSettingsError("Invalid or missing Monte Carlo survivor file: " + value + " (" + option + ")");
      setOnce(s.survivorFile, value, option);
    }
    else if (option == "--permutations")
      setOnce(s.permutations, parseCount(option, value, 1, std::numeric_limits<unsigned long>::max()), option);
    else if (option == "--p-value-threshold")
      setOnce(s.pValueThreshold, parseNumber(option, value, 0.0, 1.0, "a number between 0 and 1"), option);
    else if (option == "--bootstrap-samples")
      setOnce(s.bootstrapSamples, static_cast<unsigned int>(parseCount(option, value, 1, kMaxUnsigned)), option);
    else if (option == "--bootstrap-type") {
      if (v != "trade" && v != "bar")
        throw ValidationSettingsError(badValue(option, value, "trade or bar"));
      setOnce(s.tradeLevelBootstrapping, v == "trade", option);
    }
    else if (option == "--same-day-exits")
      setOnce(s.sameDayExits, parseYesNo(option, value), option);
    else if (option == "--max-hold-long" || option == "--max-hold-short" || option == "--max-hold") {
      const auto bars = static_cast<unsigned int>(parseCount(option, value, 0, kMaxUnsigned));
      const std::string conflict =
        "--max-hold sets both holding periods; give it or --max-hold-long/--max-hold-short, not both";
      std::vector<Setting<unsigned int>*> sides;
      if (option != "--max-hold-short")
        sides.push_back(&s.maxHoldingBarsLong);
      if (option != "--max-hold-long")
        sides.push_back(&s.maxHoldingBarsShort);
      for (const auto* side : sides)
        if (side->isSet() && side->fromCommandLine() && side->source != option &&
            (option == "--max-hold" || side->source == "--max-hold"))
          throw ValidationSettingsError(conflict);
      for (auto* side : sides)
        setOnce(*side, bars, option);
    }
    else if (option == "--method") {
      ValidationMethod method;
      if (v == "masters")
        method = ValidationMethod::Masters;
      else if (v == "romano-wolf")
        method = ValidationMethod::RomanoWolf;
      else if (v == "benjamini-hochberg")
        method = ValidationMethod::BenjaminiHochberg;
      else if (v == "unadjusted")
        method = ValidationMethod::Unadjusted;
      else
        throw ValidationSettingsError(
          badValue(option, value, "masters, romano-wolf, benjamini-hochberg or unadjusted"));
      setOnce(s.method, method, option);
    }
    else if (option == "--false-discovery-rate" || option == "--fdr")
      setOnce(s.falseDiscoveryRate, parseNumber(option, value, 0.0, 1.0, "a number between 0 and 1"), option);
    else if (option == "--partition-by-family")
      setOnce(s.partitionByFamily, parseYesNo(option, value), option);
    else if (option == "--permutation-policy") {
      if (value.empty())
        throw ValidationSettingsError(option + ": expected a policy class name or default");
      setOnce(s.permutationPolicy, value, option);
    }
    else if (option == "--null-model") {
      const auto model = mkc_timeseries::parseSyntheticNullModel(value);
      if (!model)
        throw ValidationSettingsError("--null-model must be N1 (N1_MaxDestruction), N0 (N0_PairedDay) or N2 "
                                      "(N2_BlockDays); got " + value + ".");
      setOnce(s.nullModel, *model, option);
    }
    else if (option == "--risk-free-rate")
      setOnce(s.riskFreeRatePercent,
              parseNumber(option, value, -100.0, 100.0, "a percentage between -100 and 100"), option);
    else if (option == "--risk-premium")
      setOnce(s.riskPremiumPercent,
              parseNumber(option, value, -100.0, 100.0, "a percentage between -100 and 100"), option);
    else
      throw ValidationSettingsError("unknown validation option " + option);
  }

  void checkOptionsApply(const ValidationSettings& s, PipelineMode pipeline, std::optional<ValidationMethod> method)
  {
    const bool permutation = isPermutationMode(pipeline);
    const bool bootstrap = isBootstrapMode(pipeline);
    auto check = [](const auto& setting, bool used, const std::string& where) {
      checkApplies(setting.fromCommandLine(), used, setting.source, where);
    };

    check(s.survivorFile, pipeline == PipelineMode::BootstrapOnly, "in Bootstrap Analysis Only mode");
    check(s.permutations, permutation, kPermutationModes);
    check(s.pValueThreshold, permutation, kPermutationModes);
    check(s.method, permutation,
          std::string(kPermutationModes) + " (Bootstrap Analysis Only always uses the Unadjusted method)");
    check(s.permutationPolicy, permutation, kPermutationModes);
    check(s.bootstrapSamples, bootstrap, kBootstrapModes);
    check(s.tradeLevelBootstrapping, bootstrap, kBootstrapModes);
    check(s.riskFreeRatePercent, bootstrap, kBootstrapModes);
    check(s.riskPremiumPercent, bootstrap, kBootstrapModes);

    const std::string nullModelWhere =
      "to the Unadjusted method's permutation test (the other methods always use N1_MaxDestruction)";
    const std::string fdrWhere = "with the Benjamini-Hochberg method, " + std::string(kPermutationModes);
    const std::string partitionWhere =
      "with the Masters, Romano-Wolf and Benjamini-Hochberg methods, " + std::string(kPermutationModes);
    if (!permutation) {
      check(s.nullModel, false, nullModelWhere);
      check(s.falseDiscoveryRate, false, fdrWhere);
      check(s.partitionByFamily, false, partitionWhere);
      return;
    }
    if (!method)
      return;
    check(s.nullModel, *method == ValidationMethod::Unadjusted, nullModelWhere);
    check(s.falseDiscoveryRate, *method == ValidationMethod::BenjaminiHochberg, fdrWhere);
    check(s.partitionByFamily, *method != ValidationMethod::Unadjusted, partitionWhere);
  }

  void askExitRuleSettings(std::istream& in, std::ostream& out, ValidationSettings& s,
                           const std::optional<mkc_palsetup::TradeExitSettings>& searchExits)
  {
    const bool anyAsked =
      !s.sameDayExits.isSet() || !s.maxHoldingBarsLong.isSet() || !s.maxHoldingBarsShort.isSet();
    if (!anyAsked)
      return;

    auto holdText = [](unsigned int bars) { return bars == 0 ? std::string("0 = none") : std::to_string(bars); };
    if (searchExits)
      out << "\nThe search's exit rules (settings file, for reference): same-day exits "
          << (searchExits->sameDayExits ? "yes" : "no") << ", max hold long "
          << holdText(searchExits->maxHoldingBarsLong) << ", short " << holdText(searchExits->maxHoldingBarsShort)
          << ".\nChoose the exit rules to validate with." << std::endl;

    if (!s.sameDayExits.isSet()) {
      out << "\nEnable same day exits?";
      if (searchExits)
        out << " (the search used: " << (searchExits->sameDayExits ? "Yes" : "No") << ")";
      out << std::endl;
      out << "  1. No (default)" << std::endl;
      out << "  2. Yes" << std::endl;
      out << "Enter choice (1 or 2): ";
      const std::string input = answer(in);
      s.sameDayExits.set(input == "2", sourceOf(input));
      if (*s.sameDayExits.value)
        out << "Selected: Same day exits enabled" << std::endl;
      else
        out << "Selected: Same day exits disabled (default)" << std::endl;
    }

    auto searchHold = [&](unsigned int bars) {
      return searchExits ? "; the search used: " + std::to_string(bars) : std::string();
    };

    // The blank line before the holding-period questions belongs to the first one asked.
    bool first = true;
    if (!s.maxHoldingBarsLong.isSet()) {
      out << "\nEnter max holding period for LONG positions in bars (default: 8, 0 = unlimited"
          << (searchExits ? searchHold(searchExits->maxHoldingBarsLong) : "") << "): ";
      first = false;
      const std::string input = answer(in);
      s.maxHoldingBarsLong.set(input.empty() ? 8u : static_cast<unsigned int>(std::stoul(input)), sourceOf(input));
    }
    if (!s.maxHoldingBarsShort.isSet()) {
      out << (first ? "\n" : "") << "Enter max holding period for SHORT positions in bars (default: 8, 0 = unlimited"
          << (searchExits ? searchHold(searchExits->maxHoldingBarsShort) : "") << "): ";
      const std::string input = answer(in);
      s.maxHoldingBarsShort.set(input.empty() ? 8u : static_cast<unsigned int>(std::stoul(input)), sourceOf(input));
    }

    const utils::StrategyRunOptions options = strategyRunOptions(s);
    if (options.isHoldingPeriodSymmetric())
      out << "Max holding period: " << options.getMaxHoldingPeriodLong() << " bars (symmetric)" << std::endl;
    else
      out << "Max holding period: long=" << options.getMaxHoldingPeriodLong()
          << " bars, short=" << options.getMaxHoldingPeriodShort() << " bars (asymmetric)" << std::endl;
  }

  void askValidationSettings(std::istream& in, std::ostream& out, ValidationSettings& s,
                             const std::optional<mkc_palsetup::TradeExitSettings>& searchExits)
  {
    // Pipeline mode selection - asked first.
    if (!s.pipeline.isSet()) {
      out << "\nChoose pipeline execution mode:" << std::endl;
      out << "  1. Full Pipeline (Permutation + Bootstrap) - Default" << std::endl;
      out << "  2. Permutation Testing Only" << std::endl;
      out << "  3. Bootstrap Analysis Only" << std::endl;
      out << "Enter choice (1, 2, or 3): ";
      const std::string input = answer(in);
      PipelineMode mode = PipelineMode::PermutationAndBootstrap;
      if (input == "2")
        mode = PipelineMode::PermutationOnly;
      else if (input == "3")
        mode = PipelineMode::BootstrapOnly;
      s.pipeline.set(mode, sourceOf(input));
    }
    const PipelineMode pipeline = *s.pipeline.value;
    checkOptionsApply(s, pipeline, s.method.value);
    if (pipeline == PipelineMode::BootstrapOnly)
      s.method.set(ValidationMethod::Unadjusted, "Bootstrap Analysis Only");

    // Bootstrap-only mode: the Monte Carlo survivor file.
    if (pipeline == PipelineMode::BootstrapOnly && !s.survivorFile.isSet()) {
      out << "Enter path to Monte Carlo survivor strategies file: ";
      const std::string file = answer(in);
      if (!utils::validateSurvivorFile(file))
        throw ValidationSettingsError("Invalid or missing Monte Carlo survivor file: " + file);
      s.survivorFile.set(file, "prompt");
    }

    // Permutation parameters, only if permutation testing will be performed.
    if (isPermutationMode(pipeline)) {
      // Each group's first question asked opens with a blank line, as the first question always did.
      const bool permutationsAsked = !s.permutations.isSet();
      if (permutationsAsked) {
        out << "\nEnter number of permutations (default: 10000): ";
        const std::string input = answer(in);
        s.permutations.set(input.empty() ? 10000 : std::stoul(input), sourceOf(input));
      }
      if (!s.pValueThreshold.isSet()) {
        out << (permutationsAsked ? "" : "\n") << "Enter p-value threshold (default: 0.05): ";
        const std::string input = answer(in);
        s.pValueThreshold.set(input.empty() ? 0.05 : std::stod(input), sourceOf(input));
      }
    }

    // Bootstrap parameters, only if bootstrap analysis will be performed.
    if (isBootstrapMode(pipeline)) {
      if (!s.bootstrapSamples.isSet()) {
        out << "\nEnter number of bootstrap samples (default: 15000): ";
        const std::string input = answer(in);
        s.bootstrapSamples.set(input.empty() ? 15000u : static_cast<unsigned int>(std::stoul(input)),
                               sourceOf(input));
      }
      if (!s.tradeLevelBootstrapping.isSet()) {
        out << "\nChoose bootstrapping type:" << std::endl;
        out << "  1. Bar Level Bootstrapping" << std::endl;
        out << "  2. Trade Level Bootstrapping (default)" << std::endl;
        out << "Enter choice (1 or 2): ";
        const std::string input = answer(in);
        if (input == "1") {
          s.tradeLevelBootstrapping.set(false, sourceOf(input));
          out << "Selected: Bar Level Bootstrapping" << std::endl;
        }
        else {
          s.tradeLevelBootstrapping.set(true, sourceOf(input));
          out << "Selected: Trade Level Bootstrapping (default)" << std::endl;
        }
      }
    }

    // Exit rules, asked in every pipeline mode: the permutation tests, the bootstrap stages and the
    // reports all build their strategies with them (DESIGN.md 9.2).
    askExitRuleSettings(in, out, s, searchExits);

    if (pipeline == PipelineMode::BootstrapOnly) {
      out << "\nBootstrap-only mode: Using Unadjusted validation method (no multiple testing correction)"
          << std::endl;
      return;
    }

    if (!s.method.isSet()) {
      out << "\nChoose validation method:" << std::endl;
      out << "  1. Masters" << std::endl;
      out << "  2. Romano-Wolf" << std::endl;
      out << "  3. Benjamini-Hochberg" << std::endl;
      out << "  4. Unadjusted (default)" << std::endl;
      out << "Enter choice (1, 2, 3, or 4): ";
      const std::string input = answer(in);
      ValidationMethod method = ValidationMethod::Unadjusted;
      if (input == "1")
        method = ValidationMethod::Masters;
      else if (input == "2")
        method = ValidationMethod::RomanoWolf;
      else if (input == "3")
        method = ValidationMethod::BenjaminiHochberg;
      s.method.set(method, sourceOf(input));
    }
    const ValidationMethod method = *s.method.value;
    checkOptionsApply(s, pipeline, method);

    if (method == ValidationMethod::BenjaminiHochberg && !s.falseDiscoveryRate.isSet()) {
      out << "Enter False Discovery Rate (FDR) for Benjamini-Hochberg (default: 0.10): ";
      const std::string input = answer(in);
      s.falseDiscoveryRate.set(input.empty() ? 0.10 : std::stod(input), sourceOf(input));
    }

    // Pattern partitioning for Masters, Romano-Wolf and Benjamini-Hochberg.
    if (method != ValidationMethod::Unadjusted && !s.partitionByFamily.isSet()) {
      out << "\nPattern Partitioning Options:" << std::endl;
      if (method == ValidationMethod::BenjaminiHochberg) {
        out << "  1. No Partitioning (all patterns tested together) - Default" << std::endl;
        out << "  2. By Detailed Family (Category, SubType, Direction)" << std::endl;
      }
      else {
        out << "  1. By Direction Only (Long vs Short) - Default" << std::endl;
        out << "  2. By Detailed Family (Category, SubType, Direction)" << std::endl;
      }
      out << "Choose partitioning method (1 or 2): ";
      const std::string input = answer(in);
      if (input == "2") {
        s.partitionByFamily.set(true, sourceOf(input));
        out << "Selected: Detailed family partitioning" << std::endl;
      }
      else {
        s.partitionByFamily.set(false, sourceOf(input));
        if (method == ValidationMethod::BenjaminiHochberg)
          out << "Selected: No partitioning (default)" << std::endl;
        else
          out << "Selected: Direction-only partitioning (default)" << std::endl;
      }
    }
  }

  void askRiskSettings(std::istream& in, std::ostream& out, ValidationSettings& s)
  {
    if (!s.pipeline.isSet() || !isBootstrapMode(*s.pipeline.value))
      return;
    const bool rateAsked = !s.riskFreeRatePercent.isSet();
    if (rateAsked) {
      out << "\nEnter risk-free rate of return in % (default: 3): ";
      const std::string input = answer(in);
      s.riskFreeRatePercent.set(input.empty() ? 3.0 : std::stod(input), sourceOf(input));
    }
    if (!s.riskPremiumPercent.isSet()) {
      out << (rateAsked ? "" : "\n") << "Enter risk premium in % (default: 5): ";
      const std::string input = answer(in);
      s.riskPremiumPercent.set(input.empty() ? 5.0 : std::stod(input), sourceOf(input));
    }
  }

  utils::RiskParameters riskParameters(const ValidationSettings& s)
  {
    using Num = num::DefaultNumber;
    // Enter takes the defaults exactly as palvalidator always has; a value typed or given is
    // percent / 100, as a typed answer always was.
    auto fraction = [](const Setting<double>& setting, const char* defaultText) {
      if (!setting.isSet())
        return Num(0);
      if (setting.source == "prompt, default")
        return Num(defaultText);
      return Num(*setting.value / 100.0);
    };
    utils::RiskParameters params;
    params.riskFreeRate = fraction(s.riskFreeRatePercent, "0.03");
    params.riskPremium = fraction(s.riskPremiumPercent, "0.05");
    return params;
  }

  utils::StrategyRunOptions strategyRunOptions(const ValidationSettings& s)
  {
    return utils::StrategyRunOptions(*s.sameDayExits.value, *s.maxHoldingBarsLong.value,
                                     *s.maxHoldingBarsShort.value);
  }
}
