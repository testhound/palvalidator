// ValidationSettings.cpp - palvalidator's validation settings and their questions (DESIGN.md 9.6).
//
// The question text and order are those main.cpp has always used (moved here unchanged), except
// that the risk questions are no longer asked in Permutation Testing Only mode (decision 6).

#include "ValidationSettings.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <limits>
#include <type_traits>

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

    std::string badValue(const std::string& label, const std::string& value, const std::string& expected)
    {
      return label + ": expected " + expected + ", got '" + value + "'";
    }

    unsigned long parseCount(const std::string& label, const std::string& value, unsigned long minimum,
                             unsigned long maximum)
    {
      const std::string expected = "a whole number from " + std::to_string(minimum);
      if (value.empty() || value.size() > 18 ||
          !std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c); }))
        throw ValidationSettingsError(badValue(label, value, expected));
      const unsigned long n = std::stoul(value);
      if (n < minimum || n > maximum)
        throw ValidationSettingsError(badValue(label, value, expected));
      return n;
    }

    // A 64-bit seed: a whole number, in decimal or with 0x in hexadecimal.
    std::uint64_t parseSeed(const std::string& label, const std::string& value)
    {
      const std::string expected = "a whole number from 0 to 2^64-1 (decimal, or hexadecimal with 0x)";
      const bool hex = value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X');
      const char* first = value.data() + (hex ? 2 : 0);
      const char* last = value.data() + value.size();
      std::uint64_t seed = 0;
      const auto [ptr, ec] = std::from_chars(first, last, seed, hex ? 16 : 10);
      if (first == last || ec != std::errc() || ptr != last)
        throw ValidationSettingsError(badValue(label, value, expected));
      return seed;
    }

    // A finite number strictly between `low` and `high`.
    double parseNumber(const std::string& label, const std::string& value, double low, double high,
                       const std::string& expected)
    {
      std::size_t used = 0;
      double x = 0.0;
      try {
        x = std::stod(value, &used);
      }
      catch (const std::exception&) {
        throw ValidationSettingsError(badValue(label, value, expected));
      }
      if (used != value.size() || !std::isfinite(x) || !(x > low && x < high))
        throw ValidationSettingsError(badValue(label, value, expected));
      return x;
    }

    bool parseYesNo(const std::string& label, const std::string& value)
    {
      const std::string v = lower(value);
      if (v == "yes")
        return true;
      if (v == "no")
        return false;
      throw ValidationSettingsError(badValue(label, value, "yes or no"));
    }

    // `label` names the setting in messages (the option, or the profile key); `source` is recorded.
    template <typename T>
    void setOnce(Setting<T>& setting, T value, const std::string& label, const std::string& source)
    {
      if (setting.isSet())
        throw ValidationSettingsError(label + ": given twice" +
                                      (setting.source != source ? " (also as " + setting.source + ")" : ""));
      setting.set(std::move(value), source);
    }

    std::string answer(std::istream& in)
    {
      std::string input;
      std::getline(in, input);
      return input;
    }

    const char* sourceOf(const std::string& input) { return input.empty() ? "prompt, default" : "prompt"; }

    // Which runs use a setting: in which pipeline modes, and (if it depends on it) with which
    // methods. `where` completes "it applies only ...".
    struct Use
    {
      bool permutationModes;
      bool bootstrapModes;
      bool bootstrapOnlyMode;   // Bootstrap Analysis Only and no other
      bool (*method)(ValidationMethod);   // nullptr: any method
      std::string where;
    };

    bool isBH(ValidationMethod m) { return m == ValidationMethod::BenjaminiHochberg; }
    bool isUnadjusted(ValidationMethod m) { return m == ValidationMethod::Unadjusted; }
    bool isCorrected(ValidationMethod m) { return m != ValidationMethod::Unadjusted; }

    // Calls f(setting, key, use) for every setting, in the question table's order (DESIGN.md 9.6).
    template <typename S, typename F> void forEachSetting(S& s, F f)
    {
      const Use always{true, true, false, nullptr, ""};
      const Use permutation{true, false, false, nullptr, kPermutationModes};
      const Use bootstrap{false, true, false, nullptr, kBootstrapModes};
      f(s.pipeline, "pipeline", always);
      f(s.survivorFile, "survivorFile", Use{false, false, true, nullptr, "in Bootstrap Analysis Only mode"});
      f(s.permutations, "permutations", permutation);
      f(s.pValueThreshold, "pValueThreshold", permutation);
      f(s.bootstrapSamples, "bootstrapSamples", bootstrap);
      f(s.tradeLevelBootstrapping, "bootstrapType", bootstrap);
      f(s.sameDayExits, "sameDayExits", always);
      f(s.maxHoldingBarsLong, "maxHoldingBarsLong", always);
      f(s.maxHoldingBarsShort, "maxHoldingBarsShort", always);
      f(s.method, "method",
        Use{true, false, false, nullptr,
            std::string(kPermutationModes) + " (Bootstrap Analysis Only always uses the Unadjusted method)"});
      f(s.falseDiscoveryRate, "falseDiscoveryRate",
        Use{true, false, false, isBH, "with the Benjamini-Hochberg method, " + std::string(kPermutationModes)});
      f(s.partitionByFamily, "partitionByFamily",
        Use{true, false, false, isCorrected,
            "with the Masters, Romano-Wolf and Benjamini-Hochberg methods, " + std::string(kPermutationModes)});
      f(s.permutationPolicy, "permutationPolicy", permutation);
      f(s.nullModel, "nullModel",
        Use{true, false, false, isUnadjusted,
            "to the Unadjusted method's permutation test (the other methods always use N1_MaxDestruction)"});
      f(s.permutationSeed, "permutationSeed",
        Use{true, false, false, isUnadjusted,
            "to the Unadjusted method's permutation test (the other methods' permutations are not seeded)"});
      f(s.permutationDesign, "permutationDesign",
        Use{true, false, false, isUnadjusted, "to the Unadjusted method's permutation test"});
      f(s.matchTolerance, "matchTolerance",
        Use{true, false, false, isUnadjusted, "to the Unadjusted method's matched permutation design"});
      f(s.besagCliffordExtremes, "bcExtremes",
        Use{true, false, false, isUnadjusted, "to the Unadjusted method's permutation test"});
      f(s.targetPermutations, "targetPermutations",
        Use{true, false, false, isUnadjusted, "to the Unadjusted method's permutation test"});
      f(s.maxPermutations, "maxPermutations",
        Use{true, false, false, isUnadjusted, "to the Unadjusted method's permutation test"});
      f(s.riskFreeRatePercent, "riskFreeRatePercent", bootstrap);
      f(s.riskPremiumPercent, "riskPremiumPercent", bootstrap);
      f(s.costModel, "costModel", bootstrap);
      f(s.costPerSidePercent, "costPerSidePercent", bootstrap);
    }

    // Whether a run uses the setting; nothing if that depends on a method not known yet.
    std::optional<bool> used(const Use& use, PipelineMode pipeline, std::optional<ValidationMethod> method)
    {
      bool inMode = pipeline == PipelineMode::BootstrapOnly ? (use.bootstrapModes || use.bootstrapOnlyMode)
                    : pipeline == PipelineMode::PermutationOnly ? use.permutationModes
                    : (use.permutationModes || use.bootstrapModes);
      if (use.bootstrapOnlyMode)
        inMode = pipeline == PipelineMode::BootstrapOnly;
      if (!inMode)
        return false;
      if (!use.method)
        return true;
      if (!method)
        return std::nullopt;
      return use.method(*method);
    }

    const char* const kSettingKeys[] = {
      "pipeline", "survivorFile", "permutations", "pValueThreshold", "bootstrapSamples", "bootstrapType",
      "sameDayExits", "maxHoldingBarsLong", "maxHoldingBarsShort", "method", "falseDiscoveryRate",
      "partitionByFamily", "permutationPolicy", "nullModel", "permutationSeed", "permutationDesign", "matchTolerance",
      "bcExtremes", "targetPermutations", "maxPermutations", "riskFreeRatePercent", "riskPremiumPercent",
      "costModel", "costPerSidePercent"};

    // The option for each profile key, for the shared value checks.
    const char* optionForKey(const std::string& key)
    {
      static const std::pair<const char*, const char*> kKeys[] = {
        {"pipeline", "--pipeline"},
        {"survivorFile", "--survivor-file"},
        {"permutations", "--permutations"},
        {"pValueThreshold", "--p-value-threshold"},
        {"bootstrapSamples", "--bootstrap-samples"},
        {"bootstrapType", "--bootstrap-type"},
        {"sameDayExits", "--same-day-exits"},
        {"maxHoldingBarsLong", "--max-hold-long"},
        {"maxHoldingBarsShort", "--max-hold-short"},
        {"method", "--method"},
        {"falseDiscoveryRate", "--false-discovery-rate"},
        {"partitionByFamily", "--partition-by-family"},
        {"permutationPolicy", "--permutation-policy"},
        {"nullModel", "--null-model"},
        {"permutationSeed", "--permutation-seed"},
        {"permutationDesign", "--permutation-design"},
        {"matchTolerance", "--match-tolerance"},
        {"bcExtremes", "--bc-extremes"},
        {"targetPermutations", "--target-permutations"},
        {"maxPermutations", "--max-permutations"},
        {"riskFreeRatePercent", "--risk-free-rate"},
        {"riskPremiumPercent", "--risk-premium"},
        {"costModel", "--cost-model"},
        {"costPerSidePercent", "--cost-per-side"}};
      for (const auto& [k, option] : kKeys)
        if (key == k)
          return option;
      return nullptr;
    }

    void applySetting(const std::string& option, const std::string& value, ValidationSettings& s,
                      const std::string& label, const std::string& source)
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
          throw ValidationSettingsError(badValue(label, value, "full, permutation-only or bootstrap-only"));
        setOnce(s.pipeline, mode, label, source);
      }
      else if (option == "--survivor-file") {
        if (value.empty())
          throw ValidationSettingsError(label + ": expected a file name");
        if (!utils::validateSurvivorFile(value))
          throw ValidationSettingsError(label + ": invalid or missing Monte Carlo survivor file: " + value);
        setOnce(s.survivorFile, value, label, source);
      }
      else if (option == "--permutations")
        setOnce(s.permutations, parseCount(label, value, 1, std::numeric_limits<unsigned long>::max()), label,
                source);
      else if (option == "--p-value-threshold")
        setOnce(s.pValueThreshold, parseNumber(label, value, 0.0, 1.0, "a number between 0 and 1"), label, source);
      else if (option == "--bootstrap-samples")
        setOnce(s.bootstrapSamples, static_cast<unsigned int>(parseCount(label, value, 1, kMaxUnsigned)), label,
                source);
      else if (option == "--bootstrap-type") {
        if (v != "trade" && v != "bar")
          throw ValidationSettingsError(badValue(label, value, "trade or bar"));
        setOnce(s.tradeLevelBootstrapping, v == "trade", label, source);
      }
      else if (option == "--same-day-exits")
        setOnce(s.sameDayExits, parseYesNo(label, value), label, source);
      else if (option == "--max-hold-long" || option == "--max-hold-short" || option == "--max-hold") {
        const auto bars = static_cast<unsigned int>(parseCount(label, value, 0, kMaxUnsigned));
        const std::string conflict =
          "--max-hold sets both holding periods; give it or --max-hold-long/--max-hold-short, not both";
        std::vector<Setting<unsigned int>*> sides;
        if (option != "--max-hold-short")
          sides.push_back(&s.maxHoldingBarsLong);
        if (option != "--max-hold-long")
          sides.push_back(&s.maxHoldingBarsShort);
        for (const auto* side : sides)
          if (side->isSet() && side->fromCommandLine() && side->source != source &&
              (option == "--max-hold" || side->source == "--max-hold"))
            throw ValidationSettingsError(conflict);
        for (auto* side : sides)
          setOnce(*side, bars, label, source);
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
            badValue(label, value, "masters, romano-wolf, benjamini-hochberg or unadjusted"));
        setOnce(s.method, method, label, source);
      }
      else if (option == "--false-discovery-rate" || option == "--fdr")
        setOnce(s.falseDiscoveryRate, parseNumber(label, value, 0.0, 1.0, "a number between 0 and 1"), label,
                source);
      else if (option == "--partition-by-family")
        setOnce(s.partitionByFamily, parseYesNo(label, value), label, source);
      else if (option == "--permutation-policy") {
        if (value.empty())
          throw ValidationSettingsError(label + ": expected a policy class name or default");
        setOnce(s.permutationPolicy, value, label, source);
      }
      else if (option == "--null-model") {
        const auto model = mkc_timeseries::parseSyntheticNullModel(value);
        if (!model)
          throw ValidationSettingsError(label + " must be N1 (N1_MaxDestruction), N0 (N0_PairedDay) or N2 "
                                                "(N2_BlockDays); got " + value + ".");
        setOnce(s.nullModel, *model, label, source);
      }
      else if (option == "--permutation-seed")
        setOnce(s.permutationSeed, parseSeed(label, value), label, source);
      else if (option == "--permutation-design") {
        PermutationDesign design;
        if (v == "matched")
          design = PermutationDesign::kMatched;
        else if (v == "valid-only")
          design = PermutationDesign::kValidOnly;
        else
          throw ValidationSettingsError(badValue(label, value, "matched or valid-only"));
        setOnce(s.permutationDesign, design, label, source);
      }
      else if (option == "--match-tolerance")
        setOnce(s.matchTolerance, parseNumber(label, value, 0.0, 10.0, "a number greater than 0 and below 10"), label,
                source);
      else if (option == "--bc-extremes")
        setOnce(s.besagCliffordExtremes, static_cast<unsigned int>(parseCount(label, value, 1, 1000000)), label,
                source);
      else if (option == "--target-permutations")
        setOnce(s.targetPermutations, static_cast<unsigned int>(parseCount(label, value, 1, kMaxUnsigned)), label,
                source);
      else if (option == "--max-permutations")
        setOnce(s.maxPermutations, parseCount(label, value, 1, std::numeric_limits<unsigned long>::max()), label,
                source);
      else if (option == "--risk-free-rate")
        setOnce(s.riskFreeRatePercent,
                parseNumber(label, value, -100.0, 100.0, "a percentage between -100 and 100"), label, source);
      else if (option == "--risk-premium")
        setOnce(s.riskPremiumPercent,
                parseNumber(label, value, -100.0, 100.0, "a percentage between -100 and 100"), label, source);
      else if (option == "--cost-model") {
        CostModelKind kind;
        if (v == "tick-atr")
          kind = CostModelKind::kTickAtr;
        else if (v == "fixed")
          kind = CostModelKind::kFixedPerSide;
        else
          throw ValidationSettingsError(badValue(label, value, "tick-atr or fixed"));
        setOnce(s.costModel, kind, label, source);
      }
      else if (option == "--cost-per-side")
        setOnce(s.costPerSidePercent, parseNumber(label, value, -1e-300, 100.0, "a percentage from 0 to 100"), label,
                source);
      else
        throw ValidationSettingsError("unknown validation option " + option);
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

  PermutationDesign permutationDesign(const ValidationSettings& settings)
  {
    return settings.permutationDesign.value.value_or(PermutationDesign::kMatched);
  }

  std::string permutationDesignText(PermutationDesign design)
  {
    return design == PermutationDesign::kMatched ? "matched" : "valid-only";
  }

  bool isValidationSettingOption(const std::string& option)
  {
    return option == "--max-hold" || option == "--fdr" ||
           std::any_of(std::begin(kSettingKeys), std::end(kSettingKeys),
                       [&](const char* key) { return option == optionForKey(key); });
  }

  std::vector<std::string> settingKeys() { return {std::begin(kSettingKeys), std::end(kSettingKeys)}; }

  void parseValidationSettingOption(const std::string& option, const std::string& value, ValidationSettings& s)
  {
    applySetting(option, value, s, option, option);
  }

  void parseProfileSetting(const std::string& key, const std::string& value, ValidationSettings& s)
  {
    const char* option = optionForKey(key);
    if (!option)
      throw ValidationSettingsError(key + ": unknown key");
    applySetting(option, value, s, key, "profile");
  }

  void mergeSettings(ValidationSettings& into, const ValidationSettings& from)
  {
    ValidationSettings copy = from;
    forEachSetting(into, [&](auto& setting, const char* key, const Use&) {
      forEachSetting(copy, [&](auto& other, const char* otherKey, const Use&) {
        if constexpr (std::is_same_v<std::decay_t<decltype(setting)>, std::decay_t<decltype(other)>>)
          if (std::string(key) == otherKey && !setting.isSet() && other.isSet())
            setting = other;
      });
    });
  }

  void checkOptionsApply(const ValidationSettings& s, PipelineMode pipeline, std::optional<ValidationMethod> method)
  {
    forEachSetting(s, [&](const auto& setting, const char*, const Use& use) {
      if (!setting.fromCommandLine())
        return;
      if (used(use, pipeline, method) == std::optional<bool>(false))
        throw ValidationSettingsError(setting.source + " is not used by this run: it applies only " + use.where +
                                      ".");
    });
    if (s.costPerSidePercent.fromCommandLine() && isBootstrapMode(pipeline) &&
        costModelKind(s) != CostModelKind::kFixedPerSide)
      throw ValidationSettingsError(s.costPerSidePercent.source +
                                    " is not used by this run: it applies only with the fixed cost model "
                                    "(--cost-model fixed).");
    if (s.matchTolerance.fromCommandLine() && permutationDesign(s) != PermutationDesign::kMatched)
      throw ValidationSettingsError(s.matchTolerance.source +
                                    " is not used by this run: it applies only with the matched permutation "
                                    "design (--permutation-design matched).");
  }

  unsigned long sequentialPermutationCap(const ValidationSettings& s)
  {
    if (s.maxPermutations.fromCommandLine())
      return *s.maxPermutations.value;
    if (s.permutations.fromCommandLine())
      return *s.permutations.value;
    return s.maxPermutations.value.value_or(kDefaultMaxPermutations);
  }

  std::string sequentialPermutationCapSource(const ValidationSettings& s)
  {
    if (s.maxPermutations.fromCommandLine())
      return s.maxPermutations.source;
    if (s.permutations.fromCommandLine())
      return s.permutations.source;
    return s.maxPermutations.isSet() ? s.maxPermutations.source : std::string("default");
  }

  void dropUnusedProfileSettings(ValidationSettings& s, PipelineMode pipeline, std::optional<ValidationMethod> method)
  {
    forEachSetting(s, [&](auto& setting, const char* key, const Use& use) {
      if (!setting.isSet() || setting.source != "profile")
        return;
      if (used(use, pipeline, method) == std::optional<bool>(false)) {
        setting.value.reset();
        setting.source.clear();
        s.notUsedProfileKeys.push_back(key);
      }
    });
    if (s.costPerSidePercent.isSet() && s.costPerSidePercent.source == "profile" && isBootstrapMode(pipeline) &&
        costModelKind(s) != CostModelKind::kFixedPerSide) {
      s.costPerSidePercent.value.reset();
      s.costPerSidePercent.source.clear();
      s.notUsedProfileKeys.push_back("costPerSidePercent");
    }
    if (s.matchTolerance.isSet() && s.matchTolerance.source == "profile" &&
        permutationDesign(s) != PermutationDesign::kMatched) {
      s.matchTolerance.value.reset();
      s.matchTolerance.source.clear();
      s.notUsedProfileKeys.push_back("matchTolerance");
    }
  }

  std::vector<std::string> missingSettings(const ValidationSettings& s)
  {
    if (!s.pipeline.isSet())
      return {"pipeline"};
    const PipelineMode pipeline = *s.pipeline.value;
    const std::optional<ValidationMethod> method =
      pipeline == PipelineMode::BootstrapOnly ? std::optional<ValidationMethod>(ValidationMethod::Unadjusted)
                                              : s.method.value;
    std::vector<std::string> missing;
    forEachSetting(s, [&](const auto& setting, const char* key, const Use& use) {
      const std::string k = key;
      // Not questions without an answer: the policy file's default, the null model's and the
      // permutation seed's defaults, and the cost model's (tick/ATR; the fixed model's 0.10%).
      if (setting.isSet() || k == "permutationPolicy" || k == "nullModel" || k == "permutationSeed" ||
          k == "permutationDesign" || k == "matchTolerance" || k == "bcExtremes" || k == "targetPermutations" ||
          k == "maxPermutations" ||
          k == "costModel" || k == "costPerSidePercent")
        return;
      if (k == "method" && pipeline == PipelineMode::BootstrapOnly)
        return;
      if (used(use, pipeline, method).value_or(false))
        missing.push_back(k);
    });
    return missing;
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
    dropUnusedProfileSettings(s, pipeline, s.method.value);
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
    dropUnusedProfileSettings(s, pipeline, method);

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

  CostModelKind costModelKind(const ValidationSettings& s)
  {
    return s.costModel.value.value_or(CostModelKind::kTickAtr);
  }

  num::DefaultNumber costPerSideFraction(const ValidationSettings& s)
  {
    using Num = num::DefaultNumber;
    if (!s.costPerSidePercent.isSet())
      return Num("0.001");
    return Num(*s.costPerSidePercent.value / 100.0);
  }

  utils::StrategyRunOptions strategyRunOptions(const ValidationSettings& s)
  {
    return utils::StrategyRunOptions(*s.sameDayExits.value, *s.maxHoldingBarsLong.value,
                                     *s.maxHoldingBarsShort.value);
  }
}
