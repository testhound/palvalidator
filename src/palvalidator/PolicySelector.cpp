#include "PolicySelector.h"
#include "PolicyRenames.h"
#include <iostream>
#include <algorithm>
#include <iomanip>
#include <sstream>
#include <limits>
#include <cctype>

namespace statistics {

std::vector<std::string> PolicySelector::menuPolicies(const std::vector<std::string>& availablePolicies,
                                                      const palvalidator::PolicyConfiguration* config)
{
    std::vector<std::string> filteredPolicies = availablePolicies;
    if (config) {
        // The enabled policies that are registered, in the order of the enabled list, so that a
        // rename or a new registered policy never renumbers the menu (DESIGN.md 8.13).
        std::vector<std::string> enabledPolicies;
        for (const std::string& policy : config->getEnabledPolicies()) {
            if (std::find(availablePolicies.begin(), availablePolicies.end(), policy) != availablePolicies.end() &&
                std::find(enabledPolicies.begin(), enabledPolicies.end(), policy) == enabledPolicies.end()) {
                enabledPolicies.push_back(policy);
            }
        }
        if (!enabledPolicies.empty()) {
            filteredPolicies = enabledPolicies;
        }

        // Apply configuration settings
        const auto& settings = config->getPolicySettings();
        if (settings.filterExperimental) {
            filteredPolicies = filterExperimentalPolicies(filteredPolicies);
        }
    }

    if (filteredPolicies.empty()) {
        filteredPolicies = availablePolicies;
    }
    return filteredPolicies;
}

namespace {
    std::string joined(const std::vector<std::string>& names)
    {
        std::string out;
        for (const auto& n : names) {
            out += (out.empty() ? "" : ", ") + n;
        }
        return out;
    }
}

std::string PolicySelector::defaultPolicy(const palvalidator::PolicyConfiguration& config,
                                          const std::vector<std::string>& menu)
{
    const std::string& name = config.getDefaultPolicy();
    if (name.empty()) {
        throw PolicySelectionError("the permutation-test policy configuration has no \"default\" policy");
    }
    if (!palvalidator::PolicyRegistry::isPolicyAvailable(name)) {
        throw PolicySelectionError("the permutation-test policy configuration's default " + name +
                                   " is not a registered policy");
    }
    if (std::find(menu.begin(), menu.end(), name) == menu.end()) {
        throw PolicySelectionError("the permutation-test policy configuration's default " + name +
                                   " is not among the policies offered (" + joined(menu) +
                                   "): add it to \"enabled\"");
    }
    return name;
}

std::string PolicySelector::resolveChoice(const std::string& input, const std::vector<std::string>& menu)
{
    const auto first = input.find_first_not_of(" \t\r");
    const auto last = input.find_last_not_of(" \t\r");
    const std::string text = first == std::string::npos ? "" : input.substr(first, last - first + 1);
    if (text.empty()) {
        throw PolicySelectionError("no choice given");
    }

    // A number from the menu.
    if (std::all_of(text.begin(), text.end(), [](unsigned char ch) { return std::isdigit(ch); })) {
        const int choice = validateChoice(text, static_cast<int>(menu.size()));
        if (choice < 1) {
            throw PolicySelectionError("enter a number between 1 and " + std::to_string(menu.size()) +
                                       ", or a policy's class name");
        }
        return menu[choice - 1];
    }

    // A class name, exactly, or a unique case-insensitive prefix of one.
    if (std::find(menu.begin(), menu.end(), text) != menu.end()) {
        return text;
    }
    // A renamed policy's old name, exactly (PolicyRenames.h).
    if (const auto renamed = palvalidator::renamedPolicy(text)) {
        if (std::find(menu.begin(), menu.end(), *renamed) != menu.end()) {
            std::cout << palvalidator::renamedPolicyWarning(text, *renamed) << std::endl;
            return *renamed;
        }
    }
    auto lower = [](std::string v) {
        std::transform(v.begin(), v.end(), v.begin(), [](unsigned char ch) { return std::tolower(ch); });
        return v;
    };
    const std::string prefix = lower(text);
    std::vector<std::string> matches;
    for (const auto& policy : menu) {
        if (lower(policy).rfind(prefix, 0) == 0) {
            matches.push_back(policy);
        }
    }
    if (matches.size() == 1) {
        return matches.front();
    }
    if (matches.empty()) {
        throw PolicySelectionError("no policy offered is named " + text + " (offered: " + joined(menu) + ")");
    }
    throw PolicySelectionError(text + " matches more than one policy: " + joined(matches));
}

std::string PolicySelector::resolvePolicyName(const std::string& givenName, const std::vector<std::string>& menu)
{
    // A renamed policy's old name is accepted, with a warning (PolicyRenames.h).
    std::string name = givenName;
    if (const auto renamed = palvalidator::renamedPolicy(givenName)) {
        std::cout << palvalidator::renamedPolicyWarning(givenName, *renamed) << std::endl;
        name = *renamed;
    }
    if (std::find(menu.begin(), menu.end(), name) != menu.end()) {
        return name;
    }
    if (palvalidator::PolicyRegistry::isPolicyAvailable(name)) {
        throw PolicySelectionError("policy " + name + " is registered but not enabled in the permutation-test "
                                   "policy configuration (offered: " + joined(menu) + ")");
    }
    throw PolicySelectionError("unknown policy " + name + " (offered: " + joined(menu) + ")");
}

std::string PolicySelector::describe(const std::string& policyName)
{
    const std::string display = getPolicyDisplayName(policyName);
    return display == policyName ? policyName : display + " [" + policyName + "]";
}

std::string PolicySelector::selectPolicy(const std::vector<std::string>& availablePolicies,
                                         const palvalidator::PolicyConfiguration* config,
                                         std::istream& in)
{
    if (availablePolicies.empty()) {
        throw std::runtime_error("No policies available for selection");
    }

    std::cout << "\n=== Policy Selection ===" << std::endl;

    const std::vector<std::string> menu = menuPolicies(availablePolicies, config);
    const std::string defaultName = config ? defaultPolicy(*config, menu) : menu.front();
    const auto defaultNumber = std::find(menu.begin(), menu.end(), defaultName) - menu.begin() + 1;
    const std::string defaultText = std::to_string(defaultNumber) + " = " + describe(defaultName);

    displayPolicyRecommendations(menu, defaultName);

    bool showDescriptions = config ? config->getPolicySettings().showDescriptions : true;
    std::cout << "\nAvailable Policies:" << std::endl;
    displayNumberedPolicyList(menu, showDescriptions, 1, defaultName);

    std::string selectedPolicy;
    while (selectedPolicy.empty()) {
        std::cout << "\nSelect a policy by number or class name (default: " << defaultText << "): ";
        std::string input;
        if (!std::getline(in, input) ||
            input.find_first_not_of(" \t\r") == std::string::npos) {
            selectedPolicy = defaultName;   // Enter (or end of input): the configured default
            break;
        }
        try {
            selectedPolicy = resolveChoice(input, menu);
        } catch (const PolicySelectionError& e) {
            std::cout << "Invalid choice: " << e.what() << "." << std::endl;
        }
    }

    std::cout << "\nSelected policy: " << describe(selectedPolicy) << std::endl;
    displayPolicyInfo(selectedPolicy);
    return selectedPolicy;
}

std::string PolicySelector::selectPolicyFromCategory(const std::string& category)
{
    auto availablePolicies = palvalidator::PolicyRegistry::getAvailablePolicies();
    auto categoryPolicies = filterPoliciesByCategory(availablePolicies, category);
    
    if (categoryPolicies.empty()) {
        throw std::runtime_error("No policies available in category: " + category);
    }
    
    std::cout << "\n=== Policies in Category: " << category << " ===" << std::endl;
    return selectPolicy(categoryPolicies);
}

std::string PolicySelector::selectPolicyFromGroup(const palvalidator::PolicyConfiguration& config,
                                                  const std::string& groupName)
{
    auto groupPolicies = config.getPoliciesInGroup(groupName);
    
    if (groupPolicies.empty()) {
        throw std::runtime_error("No policies available in group: " + groupName);
    }
    
    std::cout << "\n=== Policies in Group: " << groupName << " ===" << std::endl;
    return selectPolicy(groupPolicies, &config);
}

void PolicySelector::displayPolicyInfo(const std::string& policyName)
{
    if (!palvalidator::PolicyRegistry::isPolicyAvailable(policyName)) {
        std::cout << "Policy not found: " << policyName << std::endl;
        return;
    }
    
    try {
        const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policyName);
        
        std::cout << "\n--- Policy Information ---" << std::endl;
        std::cout << "Name: " << metadata.name << std::endl;
        std::cout << "Display Name: " << metadata.displayName << std::endl;
        std::cout << "Description: " << metadata.description << std::endl;
        std::cout << "Category: " << metadata.category << std::endl;
        std::cout << "Version: " << metadata.version << std::endl;
        
        if (!metadata.author.empty()) {
            std::cout << "Author: " << metadata.author << std::endl;
        }
        
        if (metadata.isExperimental) {
            std::cout << "Status: EXPERIMENTAL" << std::endl;
        }
        
        if (!metadata.tags.empty()) {
            std::cout << "Tags: ";
            for (size_t i = 0; i < metadata.tags.size(); ++i) {
                std::cout << metadata.tags[i];
                if (i < metadata.tags.size() - 1) std::cout << ", ";
            }
            std::cout << std::endl;
        }
        
        if (!metadata.requirements.empty()) {
            std::cout << "Requirements: ";
            for (size_t i = 0; i < metadata.requirements.size(); ++i) {
                std::cout << metadata.requirements[i];
                if (i < metadata.requirements.size() - 1) std::cout << ", ";
            }
            std::cout << std::endl;
        }
        
        std::cout << "-------------------------" << std::endl;
        
    } catch (const std::exception& e) {
        std::cout << "Error retrieving policy information: " << e.what() << std::endl;
    }
}

void PolicySelector::displayPolicyMenu(const std::vector<std::string>& policies,
                                       bool showDescriptions)
{
    std::cout << "\nAvailable Policies:" << std::endl;
    displayNumberedPolicyList(policies, showDescriptions);
}

void PolicySelector::displayPolicyGroups(const palvalidator::PolicyConfiguration& config)
{
    const auto& groups = config.getPolicyGroups();
    
    if (groups.empty()) {
        std::cout << "No policy groups defined in configuration." << std::endl;
        return;
    }
    
    std::cout << "\n=== Policy Groups ===" << std::endl;
    int groupIndex = 1;
    for (const auto& [groupName, group] : groups) {
        std::cout << groupIndex << ". " << groupName;
        if (!group.description.empty()) {
            std::cout << " - " << group.description;
        }
        std::cout << " (" << group.policies.size() << " policies)" << std::endl;
        groupIndex++;
    }
    std::cout << "=====================" << std::endl;
}

std::vector<std::string> PolicySelector::filterPoliciesByCategory(
    const std::vector<std::string>& policies,
    const std::string& category)
{
    std::vector<std::string> filtered;
    for (const std::string& policy : policies) {
        if (palvalidator::PolicyRegistry::isPolicyAvailable(policy)) {
            try {
                const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policy);
                if (metadata.category == category) {
                    filtered.push_back(policy);
                }
            } catch (const std::exception&) {
                // Skip policies with missing metadata
            }
        }
    }
    return filtered;
}

std::vector<std::string> PolicySelector::filterPoliciesByTag(
    const std::vector<std::string>& policies,
    const std::string& tag)
{
    std::vector<std::string> filtered;
    for (const std::string& policy : policies) {
        if (palvalidator::PolicyRegistry::isPolicyAvailable(policy)) {
            try {
                const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policy);
                if (metadata.hasTag(tag)) {
                    filtered.push_back(policy);
                }
            } catch (const std::exception&) {
                // Skip policies with missing metadata
            }
        }
    }
    return filtered;
}

std::vector<std::string> PolicySelector::filterExperimentalPolicies(
    const std::vector<std::string>& policies)
{
    std::vector<std::string> filtered;
    for (const std::string& policy : policies) {
        if (palvalidator::PolicyRegistry::isPolicyAvailable(policy)) {
            try {
                const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policy);
                if (!metadata.isExperimental) {
                    filtered.push_back(policy);
                }
            } catch (const std::exception&) {
                // Include policies with missing metadata (assume non-experimental)
                filtered.push_back(policy);
            }
        }
    }
    return filtered;
}

std::vector<std::string> PolicySelector::sortPolicies(
    const std::vector<std::string>& policies,
    const std::string& sortBy)
{
    std::vector<std::string> sorted = policies;
    
    if (sortBy == "name") {
        std::sort(sorted.begin(), sorted.end());
    } else if (sortBy == "category") {
        std::sort(sorted.begin(), sorted.end(), [](const std::string& a, const std::string& b) {
            try {
                const auto& metaA = palvalidator::PolicyRegistry::getPolicyMetadata(a);
                const auto& metaB = palvalidator::PolicyRegistry::getPolicyMetadata(b);
                if (metaA.category != metaB.category) {
                    return metaA.category < metaB.category;
                }
                return a < b; // Secondary sort by name
            } catch (const std::exception&) {
                return a < b; // Fallback to name sort
            }
        });
    } else if (sortBy == "version") {
        std::sort(sorted.begin(), sorted.end(), [](const std::string& a, const std::string& b) {
            try {
                const auto& metaA = palvalidator::PolicyRegistry::getPolicyMetadata(a);
                const auto& metaB = palvalidator::PolicyRegistry::getPolicyMetadata(b);
                if (metaA.version != metaB.version) {
                    return metaA.version < metaB.version;
                }
                return a < b; // Secondary sort by name
            } catch (const std::exception&) {
                return a < b; // Fallback to name sort
            }
        });
    }
    
    return sorted;
}

std::string PolicySelector::getUserInput(const std::string& prompt,
                                         const std::string& defaultValue)
{
    std::string input;
    std::cout << prompt;
    if (!defaultValue.empty()) {
        std::cout << " (default: " << defaultValue << ")";
    }
    std::cout << ": ";
    
    std::getline(std::cin, input);
    
    if (input.empty() && !defaultValue.empty()) {
        return defaultValue;
    }
    
    return input;
}

int PolicySelector::getUserChoice(const std::string& prompt,
                                 const std::vector<std::string>& options,
                                 int defaultChoice)
{
    std::string input;
    int choice = -1;
    
    while (choice < 0) {
        std::cout << "\n" << prompt;
        if (defaultChoice > 0 && defaultChoice <= static_cast<int>(options.size())) {
            std::cout << " (default: " << defaultChoice << ")";
        }
        std::cout << ": ";
        
        std::getline(std::cin, input);
        
        if (input.empty() && defaultChoice > 0 && defaultChoice <= static_cast<int>(options.size())) {
            choice = defaultChoice - 1; // Convert to 0-based
        } else {
            choice = validateChoice(input, static_cast<int>(options.size()));
            if (choice >= 0) {
                choice--; // Convert to 0-based
            }
        }
        
        if (choice < 0) {
            std::cout << "Invalid choice. Please enter a number between 1 and " 
                      << options.size() << "." << std::endl;
        }
    }
    
    return choice;
}

void PolicySelector::displayPolicyRecommendations(const std::vector<std::string>& menu,
                                                  const std::string& defaultPolicyName)
{
    // The configured default (permutation_test_policies.json "default"), not a hard-coded list.
    if (std::find(menu.begin(), menu.end(), defaultPolicyName) == menu.end()) {
        return;
    }
    std::cout << "\n--- Policy Recommendations ---" << std::endl;
    std::cout << "Default (permutation_test_policies.json): " << describe(defaultPolicyName) << std::endl;
    std::cout << "------------------------------" << std::endl;
}

void PolicySelector::displayNumberedPolicyList(const std::vector<std::string>& policies,
                                               bool showDescriptions,
                                               int startIndex,
                                               const std::string& defaultPolicyName)
{
    for (size_t i = 0; i < policies.size(); ++i) {
        const std::string& policy = policies[i];
        // Explicit fill and alignment: earlier output can leave std::cout with '0' fill or left
        // alignment (menus then read "001." or "2  .").
        std::ostringstream number;
        number << std::right << std::setfill(' ') << std::setw(3) << (startIndex + i);
        std::cout << number.str() << ". " << describe(policy);
        if (policy == defaultPolicyName) {
            std::cout << " (default)";
        }
        
        if (showDescriptions && palvalidator::PolicyRegistry::isPolicyAvailable(policy)) {
            try {
                const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policy);
                if (!metadata.description.empty()) {
                    std::cout << " - " << metadata.description;
                }
                if (metadata.isExperimental) {
                    std::cout << " [EXPERIMENTAL]";
                }
            } catch (const std::exception&) {
                // Skip description if metadata not available
            }
        }
        
        std::cout << std::endl;
    }
}

std::string PolicySelector::getPolicyDisplayName(const std::string& policyName)
{
    if (palvalidator::PolicyRegistry::isPolicyAvailable(policyName)) {
        try {
            const auto& metadata = palvalidator::PolicyRegistry::getPolicyMetadata(policyName);
            if (!metadata.displayName.empty()) {
                return metadata.displayName;
            }
        } catch (const std::exception&) {
            // Fall through to return policy name
        }
    }
    return policyName;
}

int PolicySelector::validateChoice(const std::string& input, int maxChoice)
{
    try {
        int choice = std::stoi(input);
        if (choice >= 1 && choice <= maxChoice) {
            return choice;
        }
    } catch (const std::exception&) {
        // Invalid input
    }
    return -1;
}

} // namespace statistics
