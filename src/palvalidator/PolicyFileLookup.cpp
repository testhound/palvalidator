#include "PolicyFileLookup.h"

namespace palvalidator
{
  mkc_palsetup::ResourceSearch locatePolicyFile(const std::optional<std::string>& policiesOption,
                                                const std::filesystem::path& executableDir)
  {
    mkc_palsetup::ResourceRequest request;
    request.what = "policy configuration";
    request.optionName = "--policies";
    request.optionValue = policiesOption;
    request.environmentVariable = kPoliciesEnvironmentVariable;
    request.places = {{"working directory", std::filesystem::current_path() / "policies.json"}};
    if (!executableDir.empty())
      {
        request.places.push_back(
          {"installed", mkc_palsetup::installedDataDirectory(executableDir) / "policies.json"});
        request.places.push_back({"next to the executable", executableDir / "policies.json"});
      }
    return mkc_palsetup::locateResource(request);
  }

  PolicyConfiguration loadPolicyConfiguration(const std::optional<std::string>& policiesOption,
                                              const std::filesystem::path& executableDir, std::ostream& log)
  {
    const auto search = locatePolicyFile(policiesOption, executableDir);
    if (!search.found)
      {
        log << "No policy configuration file found (looked at: " << search.lookedText()
            << "), using defaults." << std::endl;
        return PolicyConfiguration::createDefault();
      }
    PolicyConfiguration config;
    const std::string file = search.found->file.string();
    if (!config.loadFromFile(file))
      throw PolicyFileError("cannot load the policy configuration " + file + " (" + search.found->source +
                            "): " + config.getLastError());
    log << "Policy configuration: " << file << " (" << search.found->source << ")" << std::endl;
    return config;
  }
}
