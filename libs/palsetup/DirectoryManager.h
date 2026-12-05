#pragma once

#include "PalSetupTypes.h"
#include <filesystem>
#include <vector>

namespace mkc_palsetup
{

namespace fs = std::filesystem;

/**
 * @brief Manages creation and organization of output directory structures
 */
class DirectoryManager {
public:
    DirectoryManager();
    ~DirectoryManager() = default;
    
    /**
     * @brief Create complete directory structure for validation output
     */
    DirectoryPaths createDirectoryStructure(const SetupConfiguration& config);

    /// The same tree under `root`; without `palFiles` no PAL_Files directories (PAL's inputs).
    DirectoryPaths createDirectoryStructure(const SetupConfiguration& config, const fs::path& root,
                                            bool palFiles);

    /// The Risk_Reward_* directory of a target multiple "0.5", "1.0" or "2.0".
    static std::string riskRewardDirectoryName(const std::string& targetMultiple);
    
    /**
     * @brief Generate timeframe-specific directory name
     */
    std::string createTimeFrameDirectoryName(const std::string& timeFrameStr, 
                                           int intradayMinutes = 0);

private:
    /**
     * @brief Create PAL subdirectories for parallel processing (8 subdirs)
     */
    std::vector<fs::path> createPalSubdirectories(const fs::path& palDir);
    
    /**
     * @brief Create risk-reward subdirectories within validation directory
     */
    std::vector<fs::path> createRiskRewardDirectories(const fs::path& valDir);
    
    /**
     * @brief Ensure directory exists, creating it if necessary
     */
    void ensureDirectoryExists(const fs::path& path);
};

} // namespace mkc_palsetup
