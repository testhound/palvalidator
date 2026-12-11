// SettingsReport.cpp - the validation settings as palvalidator reports them (DESIGN.md 9.6). The
// lines are those of the configuration summary as it was (main.cpp), with each value's source.

#include "SettingsReport.h"

#include <sstream>

#include "DecimalConstants.h"
#include "utils/StrategyRunOptions.h"
#include "utils/ValidationTypes.h"
#include "filtering/ConfigSeeds.h"

namespace palvalidator
{
  using Num = num::DefaultNumber;
  using utils::PipelineMode;
  using utils::ValidationMethod;

  std::string profileReportLines(const std::string& profileSummaryLines)
  {
    return profileSummaryLines.empty() ? std::string("Profile: none\n") : profileSummaryLines;
  }

  std::string settingsReportLines(const ValidationSettings& s, const SettingsReportContext& context)
  {
    std::ostringstream os;
    const PipelineMode pipeline = *s.pipeline.value;
    const ValidationMethod method = *s.method.value;
    const bool permutationMode = isPermutationMode(pipeline);
    const bool bootstrapMode = isBootstrapMode(pipeline);
    // Settings a mode does not use keep the values they always had there.
    const bool partitionByFamily = s.partitionByFamily.value.value_or(false);
    const auto nullModel = s.nullModel.value.value_or(mkc_timeseries::SyntheticNullModel::N1_MaxDestruction);

    os << "Pipeline Mode: " << utils::getPipelineModeString(pipeline) << sourceSuffix(s.pipeline) << "\n";
    if (pipeline == PipelineMode::BootstrapOnly)
      os << "Monte Carlo Survivor Input File: " << s.survivorFile.value.value_or("") << sourceSuffix(s.survivorFile)
         << "\n";
    os << "Validation Method: " << utils::getValidationMethodString(method) << sourceSuffix(s.method) << "\n";
    os << "Computation Policy: " << context.policyLine << "\n";
    if (method == ValidationMethod::BenjaminiHochberg)
      os << "Pattern Partitioning: " << (partitionByFamily ? "By Detailed Family" : "None")
         << sourceSuffix(s.partitionByFamily) << "\n";
    else if (method == ValidationMethod::Masters || method == ValidationMethod::RomanoWolf)
      os << "Pattern Partitioning: " << (partitionByFamily ? "By Detailed Family" : "By Direction Only")
         << sourceSuffix(s.partitionByFamily) << "\n";
    else
      os << "Pattern Partitioning: None (not applicable for Unadjusted)\n";

    if (permutationMode) {
      os << "Permutations: " << s.permutations.value.value_or(10000) << sourceSuffix(s.permutations) << "\n";
      os << "Synthetic Null Model: " << utils::describeNullModel(method, nullModel) << sourceSuffix(s.nullModel)
         << "\n";
      if (method == ValidationMethod::Unadjusted && s.permutationSeed.isSet())
        os << "Permutation Seed: " << config::seedText(*s.permutationSeed.value) << sourceSuffix(s.permutationSeed)
           << "\n";
      if (method == ValidationMethod::Unadjusted) {
        auto orDefault = [](const auto& setting) {
          return setting.isSet() ? sourceSuffix(setting) : std::string(" (default)");
        };
        const PermutationDesign design = permutationDesign(s);
        os << "Permutation Design: " << permutationDesignText(design);
        if (design == PermutationDesign::kMatched)
          os << " (total log return; a permutation counts when its trade count is within +-"
             << s.matchTolerance.value.value_or(0.25) * 100.0 << "% of the real pattern's)";
        else
          os << " (the policy's statistic; a permutation counts when the statistic is defined on it)";
        os << orDefault(s.permutationDesign) << "\n";
        if (design == PermutationDesign::kMatched)
          os << "Match Tolerance: " << s.matchTolerance.value.value_or(0.25) << orDefault(s.matchTolerance) << "\n";
        os << "Sequential Stopping: Besag-Clifford " << s.besagCliffordExtremes.value.value_or(10u) << " extremes"
           << orDefault(s.besagCliffordExtremes) << ", target " << s.targetPermutations.value.value_or(1000u)
           << " accepted permutations" << orDefault(s.targetPermutations)
           << ", cap " << sequentialPermutationCap(s) << " permutations (" << sequentialPermutationCapSource(s)
           << "; at least " << mkc_timeseries::SequentialStoppingPolicy().getMinAcceptedAtCap()
           << " accepted there); patterns below the statistic's minimum trade count are not tested\n";
      }
      os << "P-Value Threshold: " << Num(s.pValueThreshold.value.value_or(0.05)) << sourceSuffix(s.pValueThreshold)
         << "\n";
      if (method == ValidationMethod::BenjaminiHochberg)
        os << "False Discovery Rate: " << Num(s.falseDiscoveryRate.value.value_or(0.10))
           << sourceSuffix(s.falseDiscoveryRate) << "\n";
    }

    if (bootstrapMode) {
      os << "Bootstrap Samples: " << s.bootstrapSamples.value.value_or(15000u) << sourceSuffix(s.bootstrapSamples)
         << "\n";
      os << "Bootstrap Type: "
         << (s.tradeLevelBootstrapping.value.value_or(true) ? "Trade Level Bootstrapping" : "Bar Level Bootstrapping")
         << sourceSuffix(s.tradeLevelBootstrapping) << "\n";
      if (context.bootstrapSeed)
        os << "Bootstrap Seed: " << config::seedText(*context.bootstrapSeed) << " (default)\n";
    }

    const utils::StrategyRunOptions exits = strategyRunOptions(s);
    os << "Same Day Exits: " << (exits.getSameDayExits() ? "Yes" : "No") << sourceSuffix(s.sameDayExits) << "\n";
    os << "Max Holding Period (Long):  " << exits.getMaxHoldingPeriodLong() << " bars"
       << sourceSuffix(s.maxHoldingBarsLong) << "\n";
    os << "Max Holding Period (Short): " << exits.getMaxHoldingPeriodShort() << " bars"
       << sourceSuffix(s.maxHoldingBarsShort) << "\n";
    if (context.searchExits)
      os << "Search Exit Rules (settings file): "
         << utils::StrategyRunOptions(context.searchExits->sameDayExits, context.searchExits->maxHoldingBarsLong,
                                      context.searchExits->maxHoldingBarsShort)
              .describeExitRules()
         << "\n";

    if (bootstrapMode) {
      const utils::RiskParameters risk = riskParameters(s);
      os << "Risk-Free Rate: " << (risk.riskFreeRate * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred)
         << "%" << sourceSuffix(s.riskFreeRatePercent) << "\n";
      os << "Risk Premium: " << (risk.riskPremium * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred) << "%"
         << sourceSuffix(s.riskPremiumPercent) << "\n";
      const std::string costSource = s.costModel.isSet() ? sourceSuffix(s.costModel) : " (default)";
      if (costModelKind(s) == CostModelKind::kTickAtr)
        os << "Cost Model: tick/ATR by exit type (one tick on entries and time exits, none on profit targets, "
              "stops 5% of the in-sample average true range)"
           << costSource << "\n";
      else
        os << "Cost Model: fixed per side, profit targets exempt" << costSource << "\n"
           << "Cost Per Side: " << (costPerSideFraction(s) * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred)
           << "%" << (s.costPerSidePercent.isSet() ? sourceSuffix(s.costPerSidePercent) : " (default)") << "\n";
    }

    if (!s.notUsedProfileKeys.empty()) {
      os << "Not used in this run (profile): ";
      for (std::size_t i = 0; i < s.notUsedProfileKeys.size(); ++i)
        os << (i ? ", " : "") << s.notUsedProfileKeys[i];
      os << "\n";
    }
    return os.str();
  }
}
