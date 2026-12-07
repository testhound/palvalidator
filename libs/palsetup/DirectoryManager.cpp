#include "DirectoryManager.h"
#include <iostream>
#include <stdexcept>

namespace mkc_palsetup
{

DirectoryManager::DirectoryManager() = default;

DirectoryPaths DirectoryManager::createDirectoryStructure(const SetupConfiguration& config) {
    return createDirectoryStructure(config, fs::path(), true);
}

std::string DirectoryManager::riskRewardDirectoryName(const std::string& targetMultiple) {
    if (targetMultiple == "0.5") return "Risk_Reward_0_5";
    if (targetMultiple == "1.0") return "Risk_Reward_1_1";
    if (targetMultiple == "2.0") return "Risk_Reward_2_1";
    throw std::invalid_argument("No Risk_Reward directory for target multiple " + targetMultiple);
}

DirectoryPaths DirectoryManager::createDirectoryStructure(const SetupConfiguration& config,
                                                          const fs::path& root, bool palFiles) {
    // Create base directory structure
    fs::path baseDir = root / (config.getTickerSymbol() + "_Validation");
    
    // Create timeframe-specific subdirectory
    std::string timeFrameDirName = createTimeFrameDirectoryName(config.getTimeFrameStr(), config.getIntradayMinutes());
    fs::path timeFrameDir = baseDir / timeFrameDirName;
    
    // Create Roc<holdingPeriod> subdirectory
    fs::path rocDir = timeFrameDir / ("Roc" + std::to_string(config.getHoldingPeriod()));
    fs::path palDir = rocDir / "PAL_Files";
    fs::path valDir = rocDir / "Validation_Files";
    
    // Ensure all directories exist
    if (palFiles)
        ensureDirectoryExists(palDir);
    ensureDirectoryExists(valDir);
    
    // Create risk-reward subdirectories
    auto riskRewardDirs = createRiskRewardDirectories(valDir);
    
    // Create PAL subdirectories for parallel processing
    std::vector<fs::path> palSubDirs;
    if (palFiles)
        palSubDirs = createPalSubdirectories(palDir);
    
    return DirectoryPaths(
        baseDir,
        timeFrameDir,
        rocDir,
        palDir,
        valDir,
        riskRewardDirs,
        palSubDirs
    );
}

std::string DirectoryManager::createTimeFrameDirectoryName(const std::string& timeFrameStr, int intradayMinutes) {
    if (timeFrameStr == "Intraday") {
        return "Intraday_" + std::to_string(intradayMinutes);
    }
    return timeFrameStr;
}

std::vector<fs::path> DirectoryManager::createPalSubdirectories(const fs::path& palDir) {
    std::vector<fs::path> palSubDirs;
    
    // Create 8 subdirectories under palDir for parallel processing
    for (int i = 1; i <= 8; ++i) {
        fs::path subDir = palDir / ("pal_" + std::to_string(i));
        ensureDirectoryExists(subDir);
        palSubDirs.push_back(subDir);
    }
    
    return palSubDirs;
}

std::vector<fs::path> DirectoryManager::createRiskRewardDirectories(const fs::path& valDir) {
    std::vector<fs::path> riskRewardDirs;
    
    // Create risk-reward subdirectories within validation directory
    fs::path riskReward05Dir = valDir / "Risk_Reward_0_5";
    fs::path riskReward11Dir = valDir / "Risk_Reward_1_1";
    fs::path riskReward21Dir = valDir / "Risk_Reward_2_1";
    
    ensureDirectoryExists(riskReward05Dir);
    ensureDirectoryExists(riskReward11Dir);
    ensureDirectoryExists(riskReward21Dir);
    
    riskRewardDirs.push_back(riskReward05Dir);
    riskRewardDirs.push_back(riskReward11Dir);
    riskRewardDirs.push_back(riskReward21Dir);
    
    return riskRewardDirs;
}

void DirectoryManager::ensureDirectoryExists(const fs::path& path) {
    try {
        fs::create_directories(path);
    } catch (const fs::filesystem_error& e) {
        std::cerr << "Error creating directory " << path << ": " << e.what() << std::endl;
        throw;
    }
}

} // namespace mkc_palsetup
