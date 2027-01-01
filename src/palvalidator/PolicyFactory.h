#pragma once

#include "TemplateRegistry.h"
#include "PolicyRegistry.h"
#include "ValidationInterface.h"
#include "BacktesterStrategy.h"   // mkc_timeseries::StrategyOptions, defaultStrategyOptions
#include "SyntheticNullModel.h"   // mkc_timeseries::SyntheticNullModel
#include "SequentialStoppingPolicy.h"   // mkc_timeseries::SequentialTestParameters
#include <cstdint>
#include <optional>
#include <memory>
#include <functional>
#include <stdexcept>

namespace statistics {

/**
 * @brief Factory for creating validation objects with specific policies
 * 
 * This factory uses the policy registry and template registry to dynamically
 * create validation objects based on policy names at runtime.
 */
class PolicyFactory {
public:
    /**
     * @brief Validation wrapper factory function type
     * 
     * This function type creates a validation wrapper for a specific policy type.
     * It takes the validation parameters and returns a ValidationInterface.
     */
    template<typename PolicyType>
    using ValidationWrapperFactory = std::function<std::unique_ptr<ValidationInterface>(unsigned long)>;
    
    /**
     * @brief Create a validation object for Masters validation
     * 
     * @param policyName The name of the policy to use
     * @param permutations Number of permutations for the validation
     * @param sameDayExits Whether stop and target are active on the entry bar
     * @param strategyOptions Options for every strategy built from the patterns (maximum holding
     *        periods); the default is the legacy symmetric 8-bar configuration
     * @return Unique pointer to ValidationInterface
     * @throws std::invalid_argument if policy not found or not registered
     */
    static std::unique_ptr<ValidationInterface> createMastersValidation(
        const std::string& policyName,
        unsigned long permutations,
        bool sameDayExits = false,
        const mkc_timeseries::StrategyOptions& strategyOptions = mkc_timeseries::defaultStrategyOptions);
    
    /**
     * @brief Create a validation object for Romano-Wolf validation
     * 
     * @param policyName The name of the policy to use
     * @param permutations Number of permutations for the validation
     * @param sameDayExits Whether stop and target are active on the entry bar
     * @param strategyOptions Options for every strategy built from the patterns (maximum holding
     *        periods); the default is the legacy symmetric 8-bar configuration
     * @return Unique pointer to ValidationInterface
     * @throws std::invalid_argument if policy not found or not registered
     */
    static std::unique_ptr<ValidationInterface> createRomanoWolfValidation(
        const std::string& policyName,
        unsigned long permutations,
        bool sameDayExits = false,
        const mkc_timeseries::StrategyOptions& strategyOptions = mkc_timeseries::defaultStrategyOptions);
    
    /**
     * @brief Create a validation object for Benjamini-Hochberg validation
     *
     * @param policyName The name of the policy to use
     * @param permutations Number of permutations for the validation
     * @param falseDiscoveryRate FDR parameter for Benjamini-Hochberg
     * @param sameDayExits Whether stop and target are active on the entry bar
     * @param strategyOptions Options for every strategy built from the patterns (maximum holding
     *        periods); the default is the legacy symmetric 8-bar configuration
     * @return Unique pointer to ValidationInterface
     * @throws std::invalid_argument if policy not found or not registered
     */
    static std::unique_ptr<ValidationInterface> createBenjaminiHochbergValidation(
        const std::string& policyName,
        unsigned long permutations,
        double falseDiscoveryRate,
        bool sameDayExits = false,
        const mkc_timeseries::StrategyOptions& strategyOptions = mkc_timeseries::defaultStrategyOptions);
    
    /**
     * @brief Create a validation object for Unadjusted validation
     *
     * @param policyName       The name of the policy to use
     * @param permutations     Number of permutations for the validation
     * @param sameDayExits     Whether to enable same-day stop/limit evaluation on the entry bar
     * @param strategyOptions  Strategy-construction options applied to every PalStrategy
     *                         created during permutation testing. Defaults to
     *                         mkc_timeseries::defaultStrategyOptions, which preserves the
     *                         legacy symmetric 8-bar holding period configuration.
     * @param nullModel        The synthetic null model (how the permuted series are shuffled).
     * @param permutationSeed  The permutations' master seed (DESIGN.md 8.9; --permutation-seed):
     *                         every strategy's permutations then come from streams keyed on it and
     *                         the strategy's pattern, independent of threads and scheduling.
     *                         std::nullopt (the default) for unseeded permutations.
     * @return Unique pointer to ValidationInterface
     * @throws std::invalid_argument if policy not found or not registered
     */
    static std::unique_ptr<ValidationInterface> createUnadjustedValidation(
        const std::string& policyName,
        unsigned long permutations,
        bool sameDayExits = false,
        const mkc_timeseries::StrategyOptions& strategyOptions = mkc_timeseries::defaultStrategyOptions,
        mkc_timeseries::SyntheticNullModel nullModel = mkc_timeseries::SyntheticNullModel::N1_MaxDestruction,
        std::optional<std::uint64_t> permutationSeed = std::nullopt,
        const mkc_timeseries::SequentialTestParameters& sequentialParameters =
            mkc_timeseries::SequentialTestParameters());

    /**
     * @brief Create the Unadjusted validation of the matched design (the default): the total log
     *        return (TotalLogReturnPolicy), with permutations whose trade count is within the
     *        matching tolerance of the real pattern's, and sequential stopping.
     *
     * @param permutations         The cap on permutations drawn per pattern.
     * @param sameDayExits         Same-day exits.
     * @param strategyOptions      The strategies' options (maximum holding periods).
     * @param nullModel            The synthetic null model.
     * @param permutationSeed      The permutations' master seed; std::nullopt for unseeded.
     * @param sequentialParameters The matching tolerance and the stopping rule.
     * @return Unique pointer to ValidationInterface
     */
    static std::unique_ptr<ValidationInterface> createUnadjustedMatchedValidation(
        unsigned long permutations,
        bool sameDayExits,
        const mkc_timeseries::StrategyOptions& strategyOptions,
        mkc_timeseries::SyntheticNullModel nullModel,
        std::optional<std::uint64_t> permutationSeed,
        const mkc_timeseries::SequentialTestParameters& sequentialParameters);
    
    /**
     * @brief Register a policy for Masters validation
     *
     * @tparam PolicyType The policy class type
     * @param policyName The name of the policy
     */
    template<template<typename> class PolicyType>
    static void registerMastersPolicy(const std::string& policyName) {
        mastersFactories_[policyName] = [](unsigned long permutations) -> std::unique_ptr<ValidationInterface> {
            return createMastersValidationWrapper<PolicyType>(permutations);
        };
    }
    
    /**
     * @brief Register a policy for Romano-Wolf validation
     *
     * @tparam PolicyType The policy class type
     * @param policyName The name of the policy
     */
    template<template<typename> class PolicyType>
    static void registerRomanoWolfPolicy(const std::string& policyName) {
        romanoWolfFactories_[policyName] = [](unsigned long permutations) -> std::unique_ptr<ValidationInterface> {
            return createRomanoWolfValidationWrapper<PolicyType>(permutations);
        };
    }
    
    /**
     * @brief Register a policy for Benjamini-Hochberg validation
     *
     * @tparam PolicyType The policy class type
     * @param policyName The name of the policy
     */
    template<template<typename> class PolicyType>
    static void registerBenjaminiHochbergPolicy(const std::string& policyName) {
        benjaminiHochbergFactories_[policyName] = [](unsigned long permutations, double fdr) -> std::unique_ptr<ValidationInterface> {
            return createBenjaminiHochbergValidationWrapper<PolicyType>(permutations, fdr);
        };
    }
    
    /**
     * @brief Register a policy for Unadjusted validation
     *
     * The lambda signature carries the StrategyOptions reference so callers of
     * createUnadjustedValidation can flow asymmetric long/short max-holding-period
     * configuration all the way down to PALMonteCarloValidation, which forwards it
     * to every PalStrategy construction site.
     *
     * @tparam PolicyType The policy class type
     * @param policyName The name of the policy
     */
    template<template<typename> class PolicyType>
    static void registerUnadjustedPolicy(const std::string& policyName) {
        unadjustedFactories_[policyName] = [](unsigned long permutations,
                                              bool sameDayExits,
                                              const mkc_timeseries::StrategyOptions& strategyOptions,
                                              mkc_timeseries::SyntheticNullModel nullModel,
                                              std::optional<std::uint64_t> permutationSeed,
                                              const mkc_timeseries::SequentialTestParameters& sequentialParameters)
            -> std::unique_ptr<ValidationInterface> {
            return createUnadjustedValidationWrapper<PolicyType>(permutations, sameDayExits, strategyOptions,
                                                                 nullModel, permutationSeed, sequentialParameters);
        };
    }
    
    /**
     * @brief Register a policy for all validation methods
     *
     * @tparam PolicyType The policy class type
     * @param policyName The name of the policy
     */
    template<template<typename> class PolicyType>
    static void registerPolicy(const std::string& policyName) {
        registerMastersPolicy<PolicyType>(policyName);
        registerRomanoWolfPolicy<PolicyType>(policyName);
        registerBenjaminiHochbergPolicy<PolicyType>(policyName);
        registerUnadjustedPolicy<PolicyType>(policyName);
    }
    
    /**
     * @brief Check if a policy is registered for Masters validation
     */
    static bool isMastersPolicyRegistered(const std::string& policyName) {
        return mastersFactories_.find(policyName) != mastersFactories_.end();
    }
    
    /**
     * @brief Check if a policy is registered for Romano-Wolf validation
     */
    static bool isRomanoWolfPolicyRegistered(const std::string& policyName) {
        return romanoWolfFactories_.find(policyName) != romanoWolfFactories_.end();
    }
    
    /**
     * @brief Check if a policy is registered for Benjamini-Hochberg validation
     */
    static bool isBenjaminiHochbergPolicyRegistered(const std::string& policyName) {
        return benjaminiHochbergFactories_.find(policyName) != benjaminiHochbergFactories_.end();
    }
    
    /**
     * @brief Check if a policy is registered for Unadjusted validation
     */
    static bool isUnadjustedPolicyRegistered(const std::string& policyName) {
        return unadjustedFactories_.find(policyName) != unadjustedFactories_.end();
    }
    
    /**
     * @brief Clear all registered policies (mainly for testing)
     */
    static void clear() {
        mastersFactories_.clear();
        romanoWolfFactories_.clear();
        benjaminiHochbergFactories_.clear();
        unadjustedFactories_.clear();
    }

private:
    // Factory function types for each validation method
    //
    // The Unadjusted alias now carries StrategyOptions so the factory map
    // dispatch can forward asymmetric long/short max-holding-period
    // configuration. Masters, Romano-Wolf, and Benjamini-Hochberg are
    // unchanged.
    using MastersFactoryFunction = std::function<std::unique_ptr<ValidationInterface>(unsigned long)>;
    using RomanoWolfFactoryFunction = std::function<std::unique_ptr<ValidationInterface>(unsigned long)>;
    using BenjaminiHochbergFactoryFunction = std::function<std::unique_ptr<ValidationInterface>(unsigned long, double)>;
    using UnadjustedFactoryFunction = std::function<
        std::unique_ptr<ValidationInterface>(unsigned long,
                                             bool,
                                             const mkc_timeseries::StrategyOptions&,
                                             mkc_timeseries::SyntheticNullModel,
                                             std::optional<std::uint64_t>,
                                             const mkc_timeseries::SequentialTestParameters&)>;
    
    // Static factory registries for each validation method
    static std::unordered_map<std::string, MastersFactoryFunction> mastersFactories_;
    static std::unordered_map<std::string, RomanoWolfFactoryFunction> romanoWolfFactories_;
    static std::unordered_map<std::string, BenjaminiHochbergFactoryFunction> benjaminiHochbergFactories_;
    static std::unordered_map<std::string, UnadjustedFactoryFunction> unadjustedFactories_;
    
    // Template wrapper creation functions (to be implemented in .cpp)
    template<template<typename> class PolicyType>
    static std::unique_ptr<ValidationInterface> createMastersValidationWrapper(unsigned long permutations);
    
    template<template<typename> class PolicyType>
    static std::unique_ptr<ValidationInterface> createRomanoWolfValidationWrapper(unsigned long permutations);
    
    template<template<typename> class PolicyType>
    static std::unique_ptr<ValidationInterface> createBenjaminiHochbergValidationWrapper(
        unsigned long permutations, double falseDiscoveryRate);
    
    template<template<typename> class PolicyType>
    static std::unique_ptr<ValidationInterface> createUnadjustedValidationWrapper(
        unsigned long permutations,
        bool sameDayExits,
        const mkc_timeseries::StrategyOptions& strategyOptions,
        mkc_timeseries::SyntheticNullModel nullModel,
        std::optional<std::uint64_t> permutationSeed,
        const mkc_timeseries::SequentialTestParameters& sequentialParameters);
};

/**
 * @brief Helper class for automatic policy factory registration
 *
 * This class is used by the REGISTER_POLICY_FACTORY macro to automatically
 * register policies with the factory when the program starts.
 */
template<template<typename> class PolicyType>
struct PolicyFactoryRegistrar {
    PolicyFactoryRegistrar(const std::string& name) {
        PolicyFactory::registerPolicy<PolicyType>(name);
    }
};

/**
 * @brief Macro for registering a policy with the factory
 *
 * Usage:
 * REGISTER_POLICY_FACTORY(RobustProfitFactorPolicy, "RobustProfitFactorPolicy");
 */
#define REGISTER_POLICY_FACTORY(PolicyType, name) \
    static ::statistics::PolicyFactoryRegistrar<PolicyType> g_##PolicyType##_factory_registrar(name);

} // namespace statistics
