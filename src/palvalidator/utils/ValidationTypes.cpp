#include "ValidationTypes.h"
#include <stdexcept>

namespace palvalidator
{
namespace utils
{

std::string getValidationMethodString(ValidationMethod method)
{
    switch (method)
    {
        case ValidationMethod::Masters:
            return "Masters";
        case ValidationMethod::RomanoWolf:
            return "RomanoWolf";
        case ValidationMethod::BenjaminiHochberg:
            return "BenjaminiHochberg";
        case ValidationMethod::Unadjusted:
            return "Unadjusted";
        default:
            throw std::invalid_argument("Unknown validation method");
    }
}

std::string describeNullModel(ValidationMethod method, mkc_timeseries::SyntheticNullModel unadjustedModel)
{
    using mkc_timeseries::SyntheticNullModel;
    const SyntheticNullModel model =
        method == ValidationMethod::Unadjusted ? unadjustedModel : SyntheticNullModel::N1_MaxDestruction;
    std::string text = mkc_timeseries::syntheticNullModelName(model) + " (" +
                       mkc_timeseries::syntheticNullModelDescription(model) + ")";
    if (method != ValidationMethod::Unadjusted)
        text += ", fixed for this method";
    return text;
}

std::string getValidationMethodDirectoryName(ValidationMethod method, bool sameDayExits,
                                             mkc_timeseries::SyntheticNullModel nullModel)
{
    std::string baseName = getValidationMethodString(method);
    
    // Apply sameDayExits suffix for all validation methods so that runs with
    // different exit modes are always written to distinct directories, preventing
    // silent overwrites regardless of which validation method was chosen.
    baseName += "_SameDayExit_";
    baseName += sameDayExits ? "True" : "False";

    // A null model other than the default N1 is part of the name, so runs with N0 or N2 never
    // mix with N1 runs (DESIGN.md 8.17): Unadjusted_SameDayExit_True_N0.
    if (nullModel == mkc_timeseries::SyntheticNullModel::N0_PairedDay)
        baseName += "_N0";
    else if (nullModel == mkc_timeseries::SyntheticNullModel::N2_BlockDays)
        baseName += "_N2";
    
    return baseName;
}

std::string getPipelineModeString(PipelineMode mode)
{
    switch (mode)
    {
        case PipelineMode::PermutationAndBootstrap:
            return "PermutationAndBootstrap";
        case PipelineMode::PermutationOnly:
            return "PermutationOnly";
        case PipelineMode::BootstrapOnly:
            return "BootstrapOnly";
        default:
            throw std::invalid_argument("Unknown pipeline mode");
    }
}

} // namespace utils
} // namespace palvalidator