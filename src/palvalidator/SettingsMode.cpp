// SettingsMode.cpp - palvalidator's settings-file mode (DESIGN.md 9.2, step 9f-3).

#include "SettingsMode.h"

#include <filesystem>
#include <fstream>
#include <sstream>

#include <rapidjson/document.h>
#include <rapidjson/error/en.h>

#include "DecimalConstants.h"
#include "FileOperations.h"
#include "ProfitabilityThreshold.h"
#include "SettingsFile.h"

namespace palvalidator
{
  namespace
  {
    using Num = num::DefaultNumber;
    namespace fs = std::filesystem;

    const rapidjson::Value& member(const rapidjson::Value& object, const char* name, const std::string& where)
    {
      if (!object.IsObject() || !object.HasMember(name))
        throw SettingsModeError("settings file: " + where + " has no \"" + name + "\"");
      return object[name];
    }

    std::string stringMember(const rapidjson::Value& object, const char* name, const std::string& where)
    {
      const rapidjson::Value& v = member(object, name, where);
      if (!v.IsString())
        throw SettingsModeError("settings file: " + where + "." + name + " must be a string");
      return v.GetString();
    }

    Num decimalMember(const rapidjson::Value& object, const char* name, const std::string& where)
    {
      const std::string text = stringMember(object, name, where);
      try
        {
          return mkc_timeseries::DecimalConstants<Num>::createDecimal(text);
        }
      catch (const std::exception&)
        {
          throw SettingsModeError("settings file: " + where + "." + name + " is not a number: " + text);
        }
    }

    std::string text(const Num& value)
    {
      std::ostringstream out;
      out << value;
      return out.str();
    }

    /// One side: Pf must be 2; the target multiple's target and stop; a warning if the recorded
    /// threshold is not the one they give.
    SideTargetStop readSide(const rapidjson::Value& root, const char* side, const std::string& multiple,
                            std::vector<std::string>& warnings)
    {
      const rapidjson::Value& s = member(root, side, "the file");
      const Num pf = decimalMember(s, "profitFactor", side);
      if (pf != mkc_palsetup::defaultThresholdProfitFactor())
        throw SettingsModeError(std::string("settings file: ") + side + ".profitFactor is " + text(pf) +
                                "; palvalidator's thresholds and Monte Carlo policies use Pf = 2 throughout");

      const rapidjson::Value& multiples = member(s, "targetMultiples", side);
      if (!multiples.IsArray())
        throw SettingsModeError(std::string("settings file: ") + side + ".targetMultiples must be an array");
      for (const auto& m : multiples.GetArray())
        {
          if (stringMember(m, "multiple", std::string(side) + ".targetMultiples[]") != multiple)
            continue;
          const std::string where = std::string(side) + ".targetMultiples[" + multiple + "]";
          SideTargetStop out{decimalMember(m, "target", where), decimalMember(m, "stop", where)};
          const Num threshold = decimalMember(m, "threshold", where);
          const Num expected = mkc_palsetup::profitabilityThreshold(out.target, out.stop, pf);
          if (threshold != expected)
            warnings.push_back(where + ".threshold is " + text(threshold) + "; target " + text(out.target) +
                               ", stop " + text(out.stop) + " and Pf 2 give " + text(expected));
          return out;
        }
      throw SettingsModeError(std::string("settings file: ") + side + ".targetMultiples has no entry for " +
                              multiple);
    }

    /// The split's first and last dates of a period; an empty period is an error.
    void periodDates(const rapidjson::Value& split, const char* period, std::string& first, std::string& last)
    {
      const rapidjson::Value& p = member(split, period, "split");
      const std::string where = std::string("split.") + period;
      if (member(p, "first", where).IsNull() || member(p, "last", where).IsNull())
        throw SettingsModeError("settings file: the " + where + " period is empty");
      first = stringMember(p, "first", where);
      last = stringMember(p, "last", where);
    }
  } // namespace

  SettingsModeSetup readSettingsModeSetup(const SettingsModeRequest& request)
  {
    SettingsModeSetup setup;
    setup.settingsFile = request.settingsFile;

    std::ifstream in(request.settingsFile, std::ios::binary);
    if (!in)
      throw SettingsModeError("cannot read the settings file " + request.settingsFile);
    std::ostringstream content;
    content << in.rdbuf();
    rapidjson::Document doc;
    doc.Parse(content.str().c_str());
    if (doc.HasParseError() || !doc.IsObject())
      throw SettingsModeError("the settings file " + request.settingsFile + " is not valid JSON (" +
                              rapidjson::GetParseError_En(doc.GetParseError()) + ")");

    const rapidjson::Value& version = member(doc, "settingsVersion", "the file");
    if (!version.IsInt() || version.GetInt() != mkc_palsetup::kSettingsFileVersion)
      throw SettingsModeError("settings file: settingsVersion must be " +
                              std::to_string(mkc_palsetup::kSettingsFileVersion));

    // The target multiple: the search's, else --target-multiple, else 1.0.
    std::optional<std::string> searchMultiple;
    if (doc.HasMember("search"))
      searchMultiple = stringMember(doc["search"], "targetMultiple", "search");
    if (searchMultiple && request.targetMultiple && *searchMultiple != *request.targetMultiple)
      throw SettingsModeError("--target-multiple " + *request.targetMultiple + " differs from the search's " +
                              *searchMultiple + " recorded in the settings file");
    if (searchMultiple)
      {
        setup.targetMultiple = *searchMultiple;
        setup.targetMultipleSource = "settings file (search)";
      }
    else if (request.targetMultiple)
      {
        setup.targetMultiple = *request.targetMultiple;
        setup.targetMultipleSource = "--target-multiple";
      }
    else
      {
        setup.targetMultiple = "1.0";
        setup.targetMultipleSource = "default";
      }

    // The validation files of that multiple.
    if (!doc.HasMember("validationFiles"))
      throw SettingsModeError("the settings file has no validationFiles section; it was written before "
                              "step 9f-2: run palsetup or palsearch --setup again");
    const rapidjson::Value& entries = member(doc["validationFiles"], "targetMultiples", "validationFiles");
    if (!entries.IsArray())
      throw SettingsModeError("settings file: validationFiles.targetMultiples must be an array");
    const rapidjson::Value* entry = nullptr;
    for (const auto& e : entries.GetArray())
      if (stringMember(e, "multiple", "validationFiles.targetMultiples[]") == setup.targetMultiple)
        entry = &e;
    if (!entry)
      throw SettingsModeError("settings file: validationFiles has no entry for target multiple " +
                              setup.targetMultiple);
    const std::string where = "validationFiles[" + setup.targetMultiple + "]";
    const fs::path settingsDir = fs::absolute(request.settingsFile).parent_path();
    const fs::path directory = (settingsDir / stringMember(*entry, "directory", where)).lexically_normal();

    const fs::path dataFile = directory / stringMember(*entry, "dataFile", where);
    const std::string recordedHash = stringMember(*entry, "dataContentHashFnv1a64", where);
    try
      {
        setup.dataContentHash = mkc_palsetup::fileContentHash(dataFile);
      }
    catch (const std::exception& e)
      {
        throw SettingsModeError(e.what());
      }
    if (setup.dataContentHash != recordedHash)
      throw SettingsModeError("the data file " + dataFile.string() + " has changed since the settings file was "
                              "written (FNV-1a 64 " + setup.dataContentHash + ", recorded " + recordedHash + ")");

    std::string irFile;
    if (request.irFile)
      {
        irFile = *request.irFile;
        setup.irFileSource = "--ir";
      }
    else if (entry->HasMember("irFile"))
      {
        irFile = (directory / stringMember(*entry, "irFile", where)).string();
        setup.irFileSource = "settings file (validationFiles)";
      }
    else
      throw SettingsModeError("no IR file: the settings file records none for target multiple " +
                              setup.targetMultiple + " (palsetup alone writes none); give --ir FILE");

    // The nine config CSV fields, as palsetup writes them (FileOperations::writeConfigFile).
    const rapidjson::Value& data = member(doc, "data", "the file");
    const rapidjson::Value& split = member(doc, "split", "the file");
    auto& f = setup.fields;
    f.tickerSymbol = stringMember(data, "symbol", "data");
    f.timeFrame = stringMember(data, "timeFrame", "data");
    f.irFilePath = irFile;
    f.historicDataFilePath = dataFile.string();
    f.historicDataFormat = mkc_palsetup::FileOperations::validatorFileFormat(f.timeFrame);
    periodDates(split, "inSample", f.inSampleStartDate, f.inSampleEndDate);
    periodDates(split, "outOfSample", f.oosStartDate, f.oosEndDate);
    // The reserve may be empty (no bars, null dates) or, in an older file, absent.
    if (split.IsObject() && split.HasMember("reserved"))
      {
        const rapidjson::Value& reserved = split["reserved"];
        if (reserved.IsObject() && reserved.HasMember("first") && reserved.HasMember("last") &&
            !reserved["first"].IsNull() && !reserved["last"].IsNull())
          {
            setup.reservedStartDate = stringMember(reserved, "first", "split.reserved");
            setup.reservedEndDate = stringMember(reserved, "last", "split.reserved");
          }
      }

    setup.longSide = readSide(doc, "long", setup.targetMultiple, setup.warnings);
    setup.shortSide = readSide(doc, "short", setup.targetMultiple, setup.warnings);

    try
      {
        setup.exits = mkc_palsetup::TradeExitSettings::fromSettings(doc);
      }
    catch (const std::exception& e)
      {
        throw SettingsModeError(e.what());
      }
    return setup;
  }

  void checkPatternTargetsAndStops(const PriceActionLabSystem& patterns, const SettingsModeSetup& setup)
  {
    constexpr std::size_t kShown = 5;
    std::size_t mismatches = 0;
    std::ostringstream shown;
    for (auto it = patterns.allPatternsBegin(); it != patterns.allPatternsEnd(); ++it)
      {
        const auto& p = *it;
        const bool isLong = p->isLongPattern();
        const SideTargetStop& expected = isLong ? setup.longSide : setup.shortSide;
        const Num target = p->getProfitTargetAsDecimal();
        const Num stop = p->getStopLossAsDecimal();
        if (target == expected.target && stop == expected.stop)
          continue;
        if (++mismatches <= kShown)
          shown << "\n  " << (isLong ? "long" : "short") << " pattern " << p->getFileName() << " Index "
                << p->getpatternIndex() << " Index Date " << p->getIndexDate() << ": target " << target
                << ", stop " << stop;
      }
    if (mismatches > 0)
      throw SettingsModeError(
        std::to_string(mismatches) + " of " + std::to_string(patterns.getNumPatterns()) +
        " patterns do not have the settings file's target and stop for target multiple " + setup.targetMultiple +
        " (long " + text(setup.longSide.target) + " / " + text(setup.longSide.stop) + ", short " +
        text(setup.shortSide.target) + " / " + text(setup.shortSide.stop) + "):" + shown.str() +
        (mismatches > kShown ? "\n  ..." : ""));
  }

  std::shared_ptr<mkc_timeseries::ValidatorConfiguration<num::DefaultNumber>>
  loadSettingsModeConfiguration(const SettingsModeSetup& setup)
  {
    auto config = mkc_timeseries::buildValidatorConfiguration(setup.fields);
    checkPatternTargetsAndStops(*config->getPricePatterns(), setup);
    return config;
  }
}
