#include "PolicyFactory.h"
#include "ValidationInterface.h"
#include "PALMastersMonteCarloValidation.h"
#include "PALRomanoWolfMonteCarloValidation.h"
#include "PALMonteCarloValidation.h"
#include "MonteCarloPermutationTest.h"
#include "MultipleTestingCorrection.h"
#include "MonteCarloTestPolicy.h"
#include "PermutationAcceptancePolicy.h"
#include "PermutationTestOutcome.h"
#include "PermutationStatisticsCollector.h"
#include "BacktesterStrategy.h"   // mkc_timeseries::StrategyOptions, defaultStrategyOptions
#include "number.h"

using namespace mkc_timeseries;
using Num = num::DefaultNumber;

namespace statistics
{

  // Static member definitions
  std::unordered_map<std::string, PolicyFactory::MastersFactoryFunction> PolicyFactory::mastersFactories_;
  std::unordered_map<std::string, PolicyFactory::RomanoWolfFactoryFunction> PolicyFactory::romanoWolfFactories_;
  std::unordered_map<std::string, PolicyFactory::BenjaminiHochbergFactoryFunction> PolicyFactory::benjaminiHochbergFactories_;
  std::unordered_map<std::string, PolicyFactory::UnadjustedFactoryFunction> PolicyFactory::unadjustedFactories_;

  // Masters Validation Wrapper Template
  template<template<typename> class PolicyType>
  class MastersValidationWrapper : public ValidationInterface
  {
  private:
    PALMastersMonteCarloValidation<Num, PolicyType<Num>> validation;
  public:
    explicit MastersValidationWrapper(unsigned long p) : validation(p) {}

    void runPermutationTests(std::shared_ptr<Security<Num>> baseSecurity,
                             std::shared_ptr<PriceActionLabSystem> patterns,
                             const DateRange& dateRange,
                             const Num& pvalThreshold,
                             bool verbose = false,
                             bool partitionByFamily = false) override
    {
      validation.runPermutationTests(baseSecurity, patterns, dateRange, pvalThreshold, verbose, partitionByFamily);
    }

    std::vector<std::shared_ptr<PalStrategy<Num>>> getSurvivingStrategies() const override
    {
      std::vector<std::shared_ptr<PalStrategy<Num>>> s;
      for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
        s.push_back(*it);
      return s;
    }

    int getNumSurvivingStrategies() const override
    {
      return validation.getNumSurvivingStrategies();
    }

    const PermutationStatisticsCollector<Num>& getStatisticsCollector() const override
    {
      return validation.getStatisticsCollector();
    }

    std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, Num>> getAllTestedStrategies() const override
    {
      return validation.getAllTestedStrategies();
    }

    Num getStrategyPValue(std::shared_ptr<PalStrategy<Num>> s) const override
    {
      return validation.getStrategyPValue(s);
    }

    void setStrategyOptions(const mkc_timeseries::StrategyOptions& strategyOptions,
                            bool sameDayExits) override
    {
      validation.setStrategyOptions(strategyOptions, sameDayExits);
    }
  };

  // Romano-Wolf Validation Wrapper Template
  template<template<typename> class PolicyType>
  class RomanoWolfValidationWrapper : public ValidationInterface
  {
  private:
    PALRomanoWolfMonteCarloValidation<Num, PolicyType<Num>> validation;
  public:
    explicit RomanoWolfValidationWrapper(unsigned long p) : validation(p) {}

    void runPermutationTests(std::shared_ptr<Security<Num>> baseSecurity,
                             std::shared_ptr<PriceActionLabSystem> patterns,
                             const DateRange& dateRange,
                             const Num& pvalThreshold,
                             bool verbose = false,
                             bool partitionByFamily = false) override
    {
      validation.runPermutationTests(baseSecurity, patterns, dateRange, pvalThreshold, verbose, partitionByFamily);
    }

    std::vector<std::shared_ptr<PalStrategy<Num>>> getSurvivingStrategies() const override
    {
      std::vector<std::shared_ptr<PalStrategy<Num>>> s;
      for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
        s.push_back(*it);
      return s;
    }

    int getNumSurvivingStrategies() const override
    {
      return validation.getNumSurvivingStrategies();
    }

    const PermutationStatisticsCollector<Num>& getStatisticsCollector() const override
    {
      throw std::runtime_error("Not supported for RomanoWolf");
    }

    std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, Num>> getAllTestedStrategies() const override
    {
      return validation.getAllTestedStrategies();
    }

    Num getStrategyPValue(std::shared_ptr<PalStrategy<Num>> s) const override
    {
      return validation.getStrategyPValue(s);
    }

    void setStrategyOptions(const mkc_timeseries::StrategyOptions& strategyOptions,
                            bool sameDayExits) override
    {
      validation.setStrategyOptions(strategyOptions, sameDayExits);
    }
  };

  // Benjamini-Hochberg Validation Wrapper Template
  template<template<typename> class PolicyType>
  class BenjaminiHochbergValidationWrapper : public ValidationInterface
  {
  private:
    using BenjaminiMcpt = MonteCarloPermuteMarketChanges<
    Num,
    PolicyType,
    DefaultPermuteMarketChangesPolicy<Num, PolicyType<Num>>
    >;
    PALMonteCarloValidation<Num, BenjaminiMcpt, AdaptiveBenjaminiHochbergYr2000> validation;

  public:
    explicit BenjaminiHochbergValidationWrapper(unsigned long p, const Num& fdr)
      : validation(p, fdr) {}

    void runPermutationTests(std::shared_ptr<Security<Num>> baseSecurity,
                             std::shared_ptr<PriceActionLabSystem> patterns,
                             const DateRange& dateRange,
                             const Num& pvalThreshold,
                             bool verbose = false,
                             bool partitionByFamily = false) override
    {
      validation.runPermutationTests(baseSecurity, patterns, dateRange, pvalThreshold, verbose, partitionByFamily);
    }

    std::vector<std::shared_ptr<PalStrategy<Num>>> getSurvivingStrategies() const override
    {
      std::vector<std::shared_ptr<PalStrategy<Num>>> s;
      for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
        s.push_back(*it);
      return s;
    }

    int getNumSurvivingStrategies() const override
    {
      return validation.getNumSurvivingStrategies();
    }

    const PermutationStatisticsCollector<Num>& getStatisticsCollector() const override
    {
      return validation.getStatisticsCollector();
    }

    std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, Num>> getAllTestedStrategies() const override
    {
      return validation.getAllTestedStrategies();
    }

    Num getStrategyPValue(std::shared_ptr<PalStrategy<Num>> s) const override
    {
      return validation.getStrategyPValue(s);
    }

    void setStrategyOptions(const mkc_timeseries::StrategyOptions& strategyOptions,
                            bool sameDayExits) override
    {
      validation.setStrategyOptions(strategyOptions, sameDayExits);
    }
  };

  // Unadjusted Validation Wrapper Template
  //
  // Now accepts a mkc_timeseries::StrategyOptions so the user-configured
  // long/short max-holding-period values flow into PALMonteCarloValidation
  // and ultimately into every PalStrategy constructed during permutation
  // testing. Defaults to mkc_timeseries::defaultStrategyOptions, preserving
  // the legacy symmetric 8-bar configuration for any caller that doesn't
  // pass a value.
  //
  // NullModel is the synthetic null model (how the permuted series are shuffled):
  // N1_MaxDestruction by default (Masters' method, as the other methods use), N0_PairedDay or
  // N2_BlockDays for robustness checks (--null-model; makeUnadjustedValidationWrapper).
  //
  // The permutation test is sequential (SequentialStoppingPolicy: Besag-Clifford, a target and a
  // cap; the cap is palvalidator::sequentialPermutationCap, default 20,000, and at least 40
  // accepted permutations are needed there) with the point-estimate p-value; Acceptance decides
  // which permutations count: TradeCountMatchedAcceptance in the matched design (with
  // TotalLogReturnPolicy), MinimumTradesAcceptance<PolicyType> in the valid-only design. Patterns
  // below the statistic's minimum trade count, or untestable at the cap, are not tested: they do
  // not reach the selection policy, and getPermutationOutcomes reports them.
  template<template<typename> class PolicyType, SyntheticNullModel NullModel, class Acceptance>
  class UnadjustedValidationWrapper : public ValidationInterface
  {
  private:
    using UnadjustedMcpt = MonteCarloPermuteMarketChanges<
    Num,
    PolicyType,
    DefaultPermuteMarketChangesPolicy<Num, PolicyType<Num>,
                                      OutcomeReturnPolicy<Num>,
                                      PermutationTestingNullTestStatisticPolicy<Num>,
                                      concurrency::SingleThreadExecutor,
                                      StandardPValueComputationPolicy<Num>,
                                      NullModel,
                                      SequentialStoppingPolicy,
                                      Acceptance>
    >;
    PALMonteCarloValidation<Num, UnadjustedMcpt, UnadjustedPValueStrategySelection, concurrency::ThreadPoolExecutor<>> validation;

  public:
    explicit UnadjustedValidationWrapper(unsigned long p,
                                         bool sameDayExits,
                                         const mkc_timeseries::StrategyOptions& strategyOptions,
                                         std::optional<std::uint64_t> permutationSeed,
                                         const SequentialTestParameters& sequentialParameters)
      : validation(p, sameDayExits, strategyOptions, permutationSeed, sequentialParameters) {}

    std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, PermutationTestOutcome<Num>>>
    getPermutationOutcomes() const override
    {
      return validation.getPermutationOutcomes();
    }

    void runPermutationTests(std::shared_ptr<Security<Num>> baseSecurity,
                             std::shared_ptr<PriceActionLabSystem> patterns,
                             const DateRange& dateRange,
                             const Num& pvalThreshold,
                             bool verbose = false,
                             bool partitionByFamily = false) override
    {
      validation.runPermutationTests(baseSecurity, patterns, dateRange, pvalThreshold, verbose, partitionByFamily);
    }

    std::vector<std::shared_ptr<PalStrategy<Num>>> getSurvivingStrategies() const override
    {
      std::vector<std::shared_ptr<PalStrategy<Num>>> s;
      for (auto it = validation.beginSurvivingStrategies(); it != validation.endSurvivingStrategies(); ++it)
        s.push_back(*it);
      return s;
    }

    int getNumSurvivingStrategies() const override
    {
      return validation.getNumSurvivingStrategies();
    }

    const PermutationStatisticsCollector<Num>& getStatisticsCollector() const override
    {
      return validation.getStatisticsCollector();
    }

    std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, Num>> getAllTestedStrategies() const override
    {
      return validation.getAllTestedStrategies();
    }

    Num getStrategyPValue(std::shared_ptr<PalStrategy<Num>> s) const override
    {
      return validation.getStrategyPValue(s);
    }

    void setStrategyOptions(const mkc_timeseries::StrategyOptions& strategyOptions,
                            bool sameDayExits) override
    {
      validation.setStrategyOptions(strategyOptions, sameDayExits);
    }
  };

  // Template specializations for all policy types
  // Basic Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>>(permutations);
  }

  // Return-based Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>>(permutations);
  }

  // PAL-specific Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>>(permutations);
  }

  // Enhanced and Hybrid Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>>(permutations);
  }

  // Swing Trading Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>>(permutations);
  }

  // Bootstrap-based Policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>(unsigned long permutations)
  {
    return std::make_unique<MastersValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>>(permutations);
  }

  // Romano-Wolf specializations for all policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>>(permutations);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>(unsigned long permutations)
  {
    return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>>(permutations);
  }

  // Benjamini-Hochberg specializations for all policies
  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>(
                                                                                                                                      unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>(
                                                                                                                                         unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>(
                                                                                                                                              unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>(
                                                                                                                                       unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>(
                                                                                                                                       unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>(
                                                                                                                                             unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>(
                                                                                                                                       unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>(
                                                                                                                                                unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>(
                                                                                                                                            unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>(
                                                                                                                                       unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>(
                                                                                                                                               unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>(
                                                                                                                                             unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>(
                                                                                                                                       unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>(
                                                                                                                                             unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>(
                                                                                                                                               unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>(
                                                                                                                                                  unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>(
                                                                                                                                                  unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>(
                                                                                                                                                     unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>(
                                                                                                                                              unsigned long permutations, double falseDiscoveryRate)
  {
    return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>>(permutations, Num(falseDiscoveryRate));
  }

  // Unadjusted specializations for all policies
  //
  // Each specialization now forwards a mkc_timeseries::StrategyOptions to the
  // UnadjustedValidationWrapper constructor, in addition to the existing
  // permutations count and sameDayExits flag.
  // The Unadjusted wrapper for the null model chosen at run time.
  // Acceptance defaults to the valid-only design's (the registered policies);
  // createUnadjustedMatchedValidation gives TradeCountMatchedAcceptance.
  template<template<typename> class PolicyType, class Acceptance = MinimumTradesAcceptance<PolicyType<Num>>>
  std::unique_ptr<ValidationInterface> makeUnadjustedValidationWrapper(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    switch (nullModel)
      {
      case SyntheticNullModel::N0_PairedDay:
        return std::make_unique<UnadjustedValidationWrapper<PolicyType, SyntheticNullModel::N0_PairedDay, Acceptance>>(
            permutations, sameDayExits, strategyOptions, permutationSeed, sequentialParameters);
      case SyntheticNullModel::N2_BlockDays:
        return std::make_unique<UnadjustedValidationWrapper<PolicyType, SyntheticNullModel::N2_BlockDays, Acceptance>>(
            permutations, sameDayExits, strategyOptions, permutationSeed, sequentialParameters);
      case SyntheticNullModel::N1_MaxDestruction:
        return std::make_unique<UnadjustedValidationWrapper<PolicyType, SyntheticNullModel::N1_MaxDestruction,
                                                            Acceptance>>(
            permutations, sameDayExits, strategyOptions, permutationSeed, sequentialParameters);
      }
    throw std::invalid_argument("unknown synthetic null model");
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::AllHighResLogPFPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::RobustProfitFactorPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::NonGranularProfitFactorPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::CumulativeReturnPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::NormalizedReturnPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::PessimisticReturnRatioPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::PalProfitabilityPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::GatedPerformanceScaledPalPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::ConfidenceAdjustedPalPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::EnhancedBarScorePolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::HybridEnhancedTradeAwarePolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::AccumulationSwingIndexPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::HybridSwingTradePolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::ProfitFactorGatedSwingPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::BootStrappedProfitFactorPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::RegularizedLogProfitFactorPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::BootStrappedProfitabilityPFPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::BootStrappedLogProfitabilityPFPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  template<>
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::LogReturnSharpeRatioPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  // GeoMeanPolicy
  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createMastersValidationWrapper<mkc_timeseries::GeoMeanPolicy>(unsigned long permutations)
  { return std::make_unique<MastersValidationWrapper<mkc_timeseries::GeoMeanPolicy>>(permutations); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::GeoMeanPolicy>(unsigned long permutations)
  { return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::GeoMeanPolicy>>(permutations); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::GeoMeanPolicy>(unsigned long permutations,
                                                                                         double falseDiscoveryRate)
  { return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::GeoMeanPolicy>>(permutations, Num(falseDiscoveryRate)); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::GeoMeanPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  { return makeUnadjustedValidationWrapper<mkc_timeseries::GeoMeanPolicy>(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters); }

  // MeanLogReturnPolicy
  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createMastersValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>(unsigned long permutations)
  { return std::make_unique<MastersValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>>(permutations); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createRomanoWolfValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>(unsigned long permutations)
  { return std::make_unique<RomanoWolfValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>>(permutations); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createBenjaminiHochbergValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>(
                                                                                               unsigned long permutations, double falseDiscoveryRate)
  { return std::make_unique<BenjaminiHochbergValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>>(permutations, Num(falseDiscoveryRate)); }

  template<>
  std::unique_ptr<ValidationInterface>
  PolicyFactory::createUnadjustedValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>(
      unsigned long permutations, bool sameDayExits, const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel, std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::MeanLogReturnPolicy>(permutations, sameDayExits,
                                                                              strategyOptions, nullModel,
                                                                              permutationSeed, sequentialParameters);
  }

  // Public factory methods
  std::unique_ptr<ValidationInterface> PolicyFactory::createMastersValidation(
                                                                              const std::string& policyName,
                                                                              unsigned long permutations,
                                                                              bool sameDayExits,
                                                                              const mkc_timeseries::StrategyOptions& strategyOptions)
  {
    auto it = mastersFactories_.find(policyName);
    if (it == mastersFactories_.end()) {
      throw std::invalid_argument("Policy not registered for Masters validation: " + policyName);
    }
    auto validation = it->second(permutations);
    validation->setStrategyOptions(strategyOptions, sameDayExits);
    return validation;
  }

  std::unique_ptr<ValidationInterface> PolicyFactory::createRomanoWolfValidation(
                                                                                 const std::string& policyName,
                                                                                 unsigned long permutations,
                                                                                 bool sameDayExits,
                                                                                 const mkc_timeseries::StrategyOptions& strategyOptions)
  {
    auto it = romanoWolfFactories_.find(policyName);
    if (it == romanoWolfFactories_.end()) {
      throw std::invalid_argument("Policy not registered for Romano-Wolf validation: " + policyName);
    }
    auto validation = it->second(permutations);
    validation->setStrategyOptions(strategyOptions, sameDayExits);
    return validation;
  }

  std::unique_ptr<ValidationInterface> PolicyFactory::createBenjaminiHochbergValidation(
                                                                                        const std::string& policyName,
                                                                                        unsigned long permutations,
                                                                                        double falseDiscoveryRate,
                                                                                        bool sameDayExits,
                                                                                        const mkc_timeseries::StrategyOptions& strategyOptions)
  {
    auto it = benjaminiHochbergFactories_.find(policyName);
    if (it == benjaminiHochbergFactories_.end()) {
      throw std::invalid_argument("Policy not registered for Benjamini-Hochberg validation: " + policyName);
    }
    auto validation = it->second(permutations, falseDiscoveryRate);
    validation->setStrategyOptions(strategyOptions, sameDayExits);
    return validation;
  }

  // Unadjusted validation factory.
  //
  // Now accepts a mkc_timeseries::StrategyOptions for asymmetric long/short
  // max-holding-period configuration. The default value
  // (mkc_timeseries::defaultStrategyOptions) preserves the legacy symmetric
  // 8-bar configuration for any caller that doesn't pass a value.
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedValidation(
                                                                                 const std::string& policyName,
                                                                                 unsigned long permutations,
                                                                                 bool sameDayExits,
                                                                                 const mkc_timeseries::StrategyOptions& strategyOptions,
                                                                                 SyntheticNullModel nullModel,
                                                                                 std::optional<std::uint64_t> permutationSeed,
                                                                                 const SequentialTestParameters& sequentialParameters)
  {
    auto it = unadjustedFactories_.find(policyName);
    if (it == unadjustedFactories_.end()) {
      throw std::invalid_argument("Policy not registered for Unadjusted validation: " + policyName);
    }
    return it->second(permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }

  // The matched design: TotalLogReturnPolicy with trade-count-matched permutations.
  std::unique_ptr<ValidationInterface> PolicyFactory::createUnadjustedMatchedValidation(
      unsigned long permutations,
      bool sameDayExits,
      const mkc_timeseries::StrategyOptions& strategyOptions,
      SyntheticNullModel nullModel,
      std::optional<std::uint64_t> permutationSeed,
      const SequentialTestParameters& sequentialParameters)
  {
    return makeUnadjustedValidationWrapper<mkc_timeseries::TotalLogReturnPolicy, TradeCountMatchedAcceptance>(
        permutations, sameDayExits, strategyOptions, nullModel, permutationSeed, sequentialParameters);
  }
} // namespace statistics
