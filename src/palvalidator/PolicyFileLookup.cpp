#include "PolicyFileLookup.h"

namespace palvalidator
{
  mkc_palsetup::ResourceSearch locatePolicyFile(const std::optional<std::string>& policiesOption,
                                                const std::filesystem::path& executableDir)
  {
    auto place = [](const char* source, const std::filesystem::path& dir) {
      return mkc_palsetup::ResourcePlace{source, dir / kPermutationPoliciesFileName,
                                         dir / kOldPermutationPoliciesFileName};
    };
    mkc_palsetup::ResourceRequest request;
    request.what = "permutation-test policy configuration";
    request.optionName = kPermutationPoliciesOption;
    request.optionValue = policiesOption;
    request.environmentVariable = kPermutationPoliciesEnvironmentVariable;
    request.places = {place("working directory", std::filesystem::current_path())};
    if (!executableDir.empty())
      {
        request.places.push_back(place("installed", mkc_palsetup::installedDataDirectory(executableDir)));
        request.places.push_back(place("next to the executable", executableDir));
      }
    return mkc_palsetup::locateResource(request);
  }

  PolicyConfiguration loadPolicyConfiguration(const std::optional<std::string>& policiesOption,
                                              const std::filesystem::path& executableDir, std::ostream& log)
  {
    const auto search = locatePolicyFile(policiesOption, executableDir);
    if (!search.found)
      {
        log << "No permutation-test policy configuration found (looked at: " << search.lookedText()
            << "), using defaults." << std::endl;
        return PolicyConfiguration::createDefault();
      }
    PolicyConfiguration config;
    const std::string file = search.found->file.string();
    if (!config.loadFromFile(file))
      throw PolicyFileError("cannot load the permutation-test policy configuration " + file + " (" +
                            search.found->source + "): " + config.getLastError());
    if (search.found->oldName)
      log << "Warning: " << file << " uses the old name " << kOldPermutationPoliciesFileName
          << "; rename it to " << kPermutationPoliciesFileName
          << ". The old name is accepted only until the end of step 11." << std::endl;
    log << "Permutation-test policy configuration: " << file << " (" << search.found->source << ")"
        << std::endl;
    return config;
  }
}
