#pragma once

// SettingsMode.h - palvalidator's settings-file mode (DESIGN.md 9.2, step 9f-3).
//
// palvalidator --settings <SYM>_settings.json [--target-multiple 0.5|1.0|2.0] [--ir FILE]
//
// The settings file (written by palsetup or palsearch --setup) gives what the config CSV gives in
// the legacy mode: symbol, data file and format, split dates, timeframe; the IR file comes from
// --ir or from the file's validationFiles section. Those nine fields are built exactly as the
// config CSV holds them and go through the same buildValidatorConfiguration. On top, it checks:
//   - the settings version, and that the file has a validationFiles section;
//   - the data file's FNV-1a 64 hash against the one recorded;
//   - Pf = 2 on both sides (palvalidator's thresholds and policies assume it);
//   - every pattern's target and stop against the settings' values for the target multiple.
// The file's exits section (the search's exit rules) is read only to be shown: palvalidator asks for
// the validation exit rules in both modes (ExitRulesPrompt.h; DESIGN.md 9.2, decision 2 reversed).

#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "PalAst.h"
#include "TradeExitSettings.h"
#include "ValidatorConfiguration.h"
#include "number.h"

namespace palvalidator
{
  /// Any settings-mode error: the message says what is wrong and with which file.
  class SettingsModeError : public std::runtime_error
  {
  public:
    explicit SettingsModeError(const std::string& msg) : std::runtime_error(msg) {}
  };

  /// What the command line gave.
  struct SettingsModeRequest
  {
    std::string settingsFile;
    std::optional<std::string> targetMultiple;   ///< --target-multiple
    std::optional<std::string> irFile;           ///< --ir
  };

  /// The target and stop of one side for the chosen target multiple, as decimal<8>.
  struct SideTargetStop
  {
    num::DefaultNumber target, stop;
  };

  /// Everything read from the settings file, checked except against the patterns.
  struct SettingsModeSetup
  {
    std::string settingsFile;
    std::string targetMultiple;          ///< "0.5", "1.0" or "2.0"
    std::string targetMultipleSource;    ///< "settings file (search)", "--target-multiple" or "default"
    std::string irFileSource;            ///< "--ir" or "settings file (validationFiles)"
    std::string dataContentHash;
    mkc_timeseries::ValidatorConfigurationFields fields;   ///< as the config CSV would hold them
    SideTargetStop longSide, shortSide;
    std::optional<mkc_palsetup::TradeExitSettings> exits;   ///< the search's; shown, not used (none: palsetup alone)
    /// The reserved period's first and last bar (split.reserved), as the file writes them; both
    /// empty when the file has no reserve. Read only with --holdout.
    std::string reservedStartDate, reservedEndDate;
    std::vector<std::string> warnings;
  };

  /// Reads and checks the settings file (all but the patterns).
  /// @throws SettingsModeError
  SettingsModeSetup readSettingsModeSetup(const SettingsModeRequest& request);

  /// Every long pattern's target and stop equal longSide's, every short pattern's shortSide's.
  /// @throws SettingsModeError naming the count and the first few mismatching patterns
  void checkPatternTargetsAndStops(const PriceActionLabSystem& patterns, const SettingsModeSetup& setup);

  /// buildValidatorConfiguration on the setup's fields, then checkPatternTargetsAndStops.
  std::shared_ptr<mkc_timeseries::ValidatorConfiguration<num::DefaultNumber>>
  loadSettingsModeConfiguration(const SettingsModeSetup& setup);
}
