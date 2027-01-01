#pragma once

#include "number.h"
#include "SyntheticNullModel.h"
#include "SequentialStoppingPolicy.h"
#include "holdout/HoldoutRequest.h"
#include <cstdint>
#include <optional>
#include <string>

namespace palvalidator
{
namespace utils
{

/**
 * @brief Enumeration of available validation methods for Monte Carlo testing
 */
enum class ValidationMethod
{
    Masters,           ///< Masters multiple testing correction
    RomanoWolf,        ///< Romano-Wolf stepdown procedure
    BenjaminiHochberg, ///< Benjamini-Hochberg FDR control
    Unadjusted         ///< No multiple testing correction
};

/**
 * @brief Enumeration of pipeline execution modes
 */
enum class PipelineMode
{
    PermutationAndBootstrap,  ///< Full pipeline: permutation + bootstrap + write survivors
    PermutationOnly,          ///< Permutation testing only + write survivors
    BootstrapOnly            ///< Bootstrap only using survivors from previous run
};

/**
 * @brief Parameters for validation configuration
 */
struct ValidationParameters
{
    unsigned long permutations;                  ///< Number of Monte Carlo permutations
    num::DefaultNumber pValueThreshold;          ///< P-value threshold for significance
    num::DefaultNumber falseDiscoveryRate;       ///< False Discovery Rate for Benjamini-Hochberg
    PipelineMode pipelineMode;                   ///< Pipeline execution mode
    std::string survivorInputFile;               ///< Input file for bootstrap-only mode
    /// The Unadjusted method's synthetic null model (--null-model); the other methods always use
    /// N1_MaxDestruction.
    mkc_timeseries::SyntheticNullModel nullModel = mkc_timeseries::SyntheticNullModel::N1_MaxDestruction;
    /// The Unadjusted method's permutation master seed (--permutation-seed; DESIGN.md 8.9); none for
    /// the other methods, whose permutations are not seeded.
    std::optional<std::uint64_t> permutationSeed;
    /// The Unadjusted method's permutation design: true for the matched design (TotalLogReturnPolicy,
    /// trade-count-matched permutations), false for the valid-only design (the chosen policy).
    bool matchedPermutationDesign = true;
    /// The Unadjusted method's sequential test: matching tolerance and stopping rule (the cap is
    /// `maxPermutations`).
    mkc_timeseries::SequentialTestParameters sequentialParameters;
    /// The Unadjusted method's cap on permutation draws (palvalidator::sequentialPermutationCap);
    /// the other methods use `permutations`.
    unsigned long maxPermutations = 20000;
    /// The run's settings as reported (DESIGN.md 9.6): the profile line and every setting with its
    /// source (SettingsReport). Written at the head of the detailed surviving-patterns report and the
    /// bootstrap log; empty when the caller does not give it (the reports then keep their old lines).
    std::string settingsReport;
    /// --holdout: the settings file's reserved period, read once at the end if the level-0
    /// meta-strategy passes (pal-validation-pipeline-assessment.md, section 3.1); none without it.
    std::optional<palvalidator::holdout::HoldoutRequest> holdout;
};

/**
 * @brief Risk parameters for performance evaluation
 */
struct RiskParameters
{
    num::DefaultNumber riskFreeRate;  ///< Risk-free rate of return
    num::DefaultNumber riskPremium;   ///< Risk premium over risk-free rate
};

/**
 * @brief Convert ValidationMethod enum to string representation
 * @param method The validation method to convert
 * @return String representation of the validation method
 * @throws std::invalid_argument if method is unknown
 */
std::string getValidationMethodString(ValidationMethod method);

/**
 * @brief The synthetic null model a validation method uses, for the configuration summary and the
 *        report: "N1_MaxDestruction (gaps and day shapes shuffled independently (Masters))".
 *        The Unadjusted method uses `unadjustedModel` (--null-model); the others always use
 *        N1_MaxDestruction, and say so.
 */
std::string describeNullModel(ValidationMethod method, mkc_timeseries::SyntheticNullModel unadjustedModel);

/**
 * @brief Get validation method directory name with sameDayExits status
 * @param method The validation method to convert
 * @param sameDayExits Whether same day exits are enabled
 * @param nullModel The Unadjusted method's synthetic null model: N0 and N2 add "_N0" or "_N2"
 *                  (Unadjusted_SameDayExit_True_N0); N1, the default, adds nothing
 * @return Directory name with SameDayExit status for applicable methods
 */
std::string getValidationMethodDirectoryName(ValidationMethod method, bool sameDayExits = false,
                                             mkc_timeseries::SyntheticNullModel nullModel =
                                                 mkc_timeseries::SyntheticNullModel::N1_MaxDestruction);

/**
 * @brief Convert PipelineMode enum to string representation
 * @param mode The pipeline mode to convert
 * @return String representation of the pipeline mode
 * @throws std::invalid_argument if mode is unknown
 */
std::string getPipelineModeString(PipelineMode mode);

} // namespace utils
} // namespace palvalidator