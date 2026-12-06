// SettingsModeTest.cpp - palvalidator's settings-file mode (DESIGN.md 9.2, step 9f-3): the settings
// file gives the config CSV's fields, checked against the data and the patterns.
//
// The fixture is palsetup's own output (libs/palsetup: prepareSetup, writeValidationOutputs) for
// QQQ, with an IR file made from QQQ_IR_subset.txt carrying the settings' target and stop.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>

#include "DecimalConstants.h"
#include "SettingsFile.h"
#include "SettingsMode.h"
#include "SetupPipeline.h"
#include "ValidatorConfiguration.h"

using namespace palvalidator;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;
using Num = num::DefaultNumber;

namespace
{
  std::string readText(const fs::path& file)
  {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
  }

  void writeText(const fs::path& file, const std::string& text)
  {
    std::ofstream(file, std::ios::binary) << text;
  }

  /// palsetup's computation for QQQ, once.
  struct Prepared
  {
    mkc_palsetup::PreparedSetup setup;
    mkc_palsetup::CombinedStatisticsResults stats;
  };

  const Prepared& prepared()
  {
    static const Prepared p = [] {
      const mkc_palsetup::SetupConfiguration config(
        "QQQ", "Daily", mkc_timeseries::TimeFrame::DAILY, 5, fs::absolute("QQQ.txt").string(),
        mkc_timeseries::DecimalConstants<Num>::createDecimal("0.01"), 0, false, "", 60.0, 30.0, 10.0, 1);
      std::ostringstream log;
      auto setup = mkc_palsetup::prepareSetup(config, log);
      auto stats = mkc_palsetup::computeTargetsAndStops(setup);
      return Prepared{std::move(setup), std::move(stats)};
    }();
    return p;
  }

  std::string decimalText(const Num& v) { return mkc_palsetup::decimalText(v); }

  /// "0.57363650" -> "0.5736365": PAL prints fewer digits than the settings file.
  std::string palText(std::string s)
  {
    while (s.find('.') != std::string::npos && (s.back() == '0' || s.back() == '.'))
      {
        const bool dot = s.back() == '.';
        s.pop_back();
        if (dot)
          break;
      }
    return s;
  }

  /// QQQ_IR_subset.txt's 7 long patterns with the given target and stop; the last `numShort` of them
  /// turned into short patterns with the short target and stop.
  std::string makeIr(const std::string& longTarget, const std::string& longStop, const std::string& shortTarget,
                     const std::string& shortStop, int numShort)
  {
    std::istringstream in(readText("QQQ_IR_subset.txt"));
    std::vector<std::vector<std::string>> blocks(1);
    std::string line;
    while (std::getline(in, line))
      {
        blocks.back().push_back(line);
        if (line.rfind("-----", 0) == 0)
          blocks.emplace_back();
      }
    const int numPatterns = static_cast<int>(blocks.size()) - 2;   // a header block and a trailing one
    std::ostringstream out;
    for (int b = 0; b < static_cast<int>(blocks.size()); ++b)
      {
        const bool isShort = b > numPatterns - numShort && b <= numPatterns;
        for (const auto& l : blocks[b])
          {
            if (l.rfind("THEN BUY", 0) == 0 && isShort)
              out << "THEN SELL NEXT BAR ON THE OPEN WITH\n";
            else if (l.rfind("PROFIT TARGET", 0) == 0)
              out << "PROFIT TARGET AT ENTRY PRICE " << (isShort ? "- " + shortTarget : "+ " + longTarget) << " %\n";
            else if (l.rfind("AND STOP LOSS", 0) == 0)
              out << "AND STOP LOSS AT ENTRY PRICE " << (isShort ? "+ " + shortStop : "- " + longStop) << " %\n";
            else
              out << l << "\n";
          }
      }
    return out.str();
  }

  struct Tree
  {
    fs::path root, settingsFile, rr11;
  };

  struct TreeOptions
  {
    const mkc_palsetup::TradeExitSettings* exits = nullptr;
    const char* searchTargetMultiple = nullptr;   // a "search" section with this targetMultiple
    bool irFile = true;                          // write <SYM>_IR.txt in Risk_Reward_1_1
    int numShort = 2;
  };

  /// palsetup's validation tree in a fresh directory, and an IR file with the settings' 1.0 values.
  Tree makeTree(const std::string& name, const TreeOptions& options = {})
  {
    const Prepared& p = prepared();
    Tree t;
    t.root = fs::temp_directory_path() / ("palvalidator_settings_test_" + name);
    fs::remove_all(t.root);
    const auto paths = mkc_palsetup::createOutputDirectories(p.setup, t.root, false);
    t.rr11 = paths.getValDir() / "Risk_Reward_1_1";
    std::optional<fs::path> ir;
    if (options.irFile)
      {
        const auto& l = p.stats.getLongResults();
        const auto& s = p.stats.getShortResults();
        ir = t.rr11 / "QQQ_IR.txt";
        writeText(*ir, makeIr(palText(decimalText(l.getProfitTargetValue())), palText(decimalText(l.getStopValue())),
                              palText(decimalText(s.getProfitTargetValue())), palText(decimalText(s.getStopValue())),
                              options.numShort));
      }
    rapidjson::Document search;
    if (options.searchTargetMultiple)
      {
        search.SetObject();
        search.AddMember("targetMultiple", rapidjson::StringRef(options.searchTargetMultiple), search.GetAllocator());
      }
    std::ostringstream log;
    t.settingsFile = mkc_palsetup::writeValidationOutputs(p.setup, p.stats, paths, log, "palsetup",
                                                           options.searchTargetMultiple ? &search : nullptr,
                                                           std::nullopt, options.exits, ir)
                       .settingsFile;
    return t;
  }

  /// The settings file with one change made by `edit`.
  void editSettings(const fs::path& file, const std::function<void(rapidjson::Document&)>& edit)
  {
    rapidjson::Document d;
    d.Parse(readText(file).c_str());
    edit(d);
    rapidjson::StringBuffer buffer;
    rapidjson::Writer<rapidjson::StringBuffer> w(buffer);
    d.Accept(w);
    writeText(file, buffer.GetString());
  }

  std::vector<std::string> configCsvFields(const fs::path& file)
  {
    std::istringstream in(readText(file));
    std::string line, field;
    std::getline(in, line);
    std::vector<std::string> fields;
    std::stringstream row(line);
    while (std::getline(row, field, ','))
      fields.push_back(field);
    return fields;
  }

  SettingsModeRequest request(const Tree& t) { return SettingsModeRequest{t.settingsFile.string(), {}, {}}; }
}

TEST_CASE("Settings mode builds the config CSV's fields and the same configuration", "[SettingsMode]")
{
  const mkc_palsetup::TradeExitSettings exits{true, 5, 12};
  TreeOptions options;
  options.exits = &exits;
  const Tree t = makeTree("same", options);
  const SettingsModeSetup s = readSettingsModeSetup(request(t));

  CHECK(s.targetMultiple == "1.0");
  CHECK(s.targetMultipleSource == "default");
  CHECK(s.irFileSource == "settings file (validationFiles)");
  CHECK(s.warnings.empty());
  REQUIRE(s.exits);
  CHECK(*s.exits == exits);

  // The fields equal palsetup's config CSV in that directory; its "./" paths name the same files.
  const auto csv = configCsvFields(t.rr11 / "QQQ_config.csv");
  REQUIRE(csv.size() == 9);
  CHECK(s.fields.tickerSymbol == csv[0]);
  CHECK(fs::equivalent(s.fields.irFilePath, t.rr11 / csv[1]));
  CHECK(fs::equivalent(s.fields.historicDataFilePath, t.rr11 / csv[2]));
  CHECK(s.fields.historicDataFormat == csv[3]);
  CHECK(s.fields.inSampleStartDate == csv[4]);
  CHECK(s.fields.inSampleEndDate == csv[5]);
  CHECK(s.fields.oosStartDate == csv[6]);
  CHECK(s.fields.oosEndDate == csv[7]);
  CHECK(s.fields.timeFrame == csv[8]);

  // The configuration equals the legacy reader's, run from that directory as palvalidator is.
  const auto settingsConfig = loadSettingsModeConfiguration(s);
  const fs::path saved = fs::current_path();
  fs::current_path(t.rr11);
  std::shared_ptr<mkc_timeseries::ValidatorConfiguration<Num>> legacy;
  try
    {
      legacy = mkc_timeseries::ValidatorConfigurationFileReader("QQQ_config.csv").readConfigurationFile();
    }
  catch (...)
    {
      fs::current_path(saved);
      throw;
    }
  fs::current_path(saved);
  CHECK(settingsConfig->getInsampleDateRange() == legacy->getInsampleDateRange());
  CHECK(settingsConfig->getOosDateRange() == legacy->getOosDateRange());
  CHECK(settingsConfig->getSecurity()->getSymbol() == legacy->getSecurity()->getSymbol());
  CHECK(*settingsConfig->getSecurity()->getTimeSeries() == *legacy->getSecurity()->getTimeSeries());
  CHECK(settingsConfig->getPricePatterns()->getNumLongPatterns() == 5);
  CHECK(settingsConfig->getPricePatterns()->getNumShortPatterns() == 2);
  CHECK(legacy->getPricePatterns()->getNumPatterns() == 7);
  fs::remove_all(t.root);
}

TEST_CASE("Settings mode: target and stop must be the settings' values on both sides", "[SettingsMode]")
{
  const Tree t = makeTree("targets");
  const SettingsModeSetup s = readSettingsModeSetup(request(t));
  // the fixture's IR file prints PAL precision ("0.5736365"), equal as decimal<8>
  CHECK_NOTHROW(loadSettingsModeConfiguration(s));

  const auto& l = prepared().stats.getLongResults();
  const auto& sh = prepared().stats.getShortResults();
  const std::string lt = decimalText(l.getProfitTargetValue()), ls = decimalText(l.getStopValue());
  const std::string st = decimalText(sh.getProfitTargetValue()), ss = decimalText(sh.getStopValue());

  SECTION("a long pattern from another setup")
  {
    writeText(t.rr11 / "QQQ_IR.txt", makeIr("0.5736365", "1.147273", st, ss, 2));
    try
      {
        loadSettingsModeConfiguration(s);
        FAIL("no error");
      }
    catch (const SettingsModeError& e)
      {
        CHECK_THAT(e.what(), ContainsSubstring("5 of 7 patterns"));
        CHECK_THAT(e.what(), ContainsSubstring("long pattern QQQ_IS.txt Index 540"));
      }
  }
  SECTION("a short stop off by one unit in the last place")
  {
    const Num off = sh.getStopValue() + mkc_timeseries::DecimalConstants<Num>::createDecimal("0.00000001");
    writeText(t.rr11 / "QQQ_IR.txt", makeIr(lt, ls, st, decimalText(off), 2));
    try
      {
        loadSettingsModeConfiguration(s);
        FAIL("no error");
      }
    catch (const SettingsModeError& e)
      {
        CHECK_THAT(e.what(), ContainsSubstring("2 of 7 patterns"));
        CHECK_THAT(e.what(), ContainsSubstring("short pattern"));
      }
  }
  SECTION("another target multiple's patterns: given with --ir and --target-multiple 2.0, they pass")
  {
    const Num two = l.getProfitTargetValue() * mkc_timeseries::DecimalConstants<Num>::DecimalTwo;
    const Num twoShort = sh.getProfitTargetValue() * mkc_timeseries::DecimalConstants<Num>::DecimalTwo;
    const fs::path ir = t.root / "two.txt";
    writeText(ir, makeIr(decimalText(two), ls, decimalText(twoShort), ss, 2));
    SettingsModeRequest one = request(t);   // checked against 1.0, they fail
    one.irFile = ir.string();
    CHECK_THROWS_WITH(loadSettingsModeConfiguration(readSettingsModeSetup(one)), ContainsSubstring("7 of 7 patterns"));
    SettingsModeRequest r = request(t);
    r.targetMultiple = "2.0";
    r.irFile = ir.string();
    const SettingsModeSetup s2 = readSettingsModeSetup(r);
    CHECK(s2.targetMultipleSource == "--target-multiple");
    CHECK(s2.irFileSource == "--ir");
    CHECK(s2.fields.historicDataFilePath.find("Risk_Reward_2_1") != std::string::npos);
    CHECK_NOTHROW(loadSettingsModeConfiguration(s2));
  }
  fs::remove_all(t.root);
}

TEST_CASE("Settings mode: the target multiple and the IR file", "[SettingsMode]")
{
  SECTION("no search section: --target-multiple picks the directory; without an IR file there, --ir is needed")
  {
    const Tree t = makeTree("multiple");
    SettingsModeRequest r = request(t);
    r.targetMultiple = "0.5";
    CHECK_THROWS_WITH(readSettingsModeSetup(r), ContainsSubstring("give --ir FILE"));
    fs::remove_all(t.root);
  }
  SECTION("the search's target multiple is used; a different --target-multiple is an error")
  {
    TreeOptions options;
    options.searchTargetMultiple = "1.0";
    const Tree t = makeTree("search_multiple", options);
    const SettingsModeSetup s = readSettingsModeSetup(request(t));
    CHECK(s.targetMultiple == "1.0");
    CHECK(s.targetMultipleSource == "settings file (search)");
    SettingsModeRequest same = request(t);
    same.targetMultiple = "1.0";
    CHECK_NOTHROW(readSettingsModeSetup(same));
    SettingsModeRequest other = request(t);
    other.targetMultiple = "2.0";
    CHECK_THROWS_WITH(readSettingsModeSetup(other), ContainsSubstring("differs from the search's 1.0"));
    fs::remove_all(t.root);
  }
  SECTION("palsetup alone: no IR file recorded, no exits section")
  {
    TreeOptions options;
    options.irFile = false;
    const Tree t = makeTree("palsetup_alone", options);
    CHECK_THROWS_WITH(readSettingsModeSetup(request(t)), ContainsSubstring("palsetup alone writes none"));
    SettingsModeRequest r = request(t);
    r.irFile = "elsewhere_IR.txt";
    const SettingsModeSetup s = readSettingsModeSetup(r);
    CHECK_FALSE(s.exits);   // palvalidator asks the exit questions
    CHECK(s.fields.irFilePath == "elsewhere_IR.txt");
    fs::remove_all(t.root);
  }
}

TEST_CASE("Settings mode: errors in the settings file and the data", "[SettingsMode]")
{
  const Tree t = makeTree("errors");
  auto error = [&] {
    try
      {
        readSettingsModeSetup(request(t));
      }
    catch (const SettingsModeError& e)
      {
        return std::string(e.what());
      }
    return std::string("no error");
  };

  SECTION("the data file changed after the settings file was written")
  {
    std::ofstream(t.rr11 / "QQQ_ALL.txt", std::ios::app) << "\n";
    CHECK_THAT(error(), ContainsSubstring("has changed since the settings file was written"));
  }
  SECTION("Pf other than 2")
  {
    editSettings(t.settingsFile, [](rapidjson::Document& d) { d["short"]["profitFactor"].SetString("1.50000000"); });
    CHECK_THAT(error(), ContainsSubstring("short.profitFactor is 1.50000000"));
  }
  SECTION("an unknown settings version")
  {
    editSettings(t.settingsFile, [](rapidjson::Document& d) { d["settingsVersion"].SetInt(2); });
    CHECK_THAT(error(), ContainsSubstring("settingsVersion must be 1"));
  }
  SECTION("a settings file written before validationFiles existed")
  {
    editSettings(t.settingsFile, [](rapidjson::Document& d) { d.RemoveMember("validationFiles"); });
    CHECK_THAT(error(), ContainsSubstring("no validationFiles section"));
  }
  SECTION("no out-of-sample period")
  {
    editSettings(t.settingsFile, [](rapidjson::Document& d) { d["split"]["outOfSample"]["first"].SetNull(); });
    CHECK_THAT(error(), ContainsSubstring("split.outOfSample period is empty"));
  }
  SECTION("a threshold that does not match target, stop and Pf: a warning only")
  {
    editSettings(t.settingsFile,
                 [](rapidjson::Document& d) { d["long"]["targetMultiples"][1]["threshold"].SetString("50.00000000"); });
    const SettingsModeSetup s = readSettingsModeSetup(request(t));
    REQUIRE(s.warnings.size() == 1);
    CHECK_THAT(s.warnings[0], ContainsSubstring("long.targetMultiples[1.0].threshold is 50.00000000"));
  }
  SECTION("not JSON; missing file")
  {
    writeText(t.settingsFile, "{");
    CHECK_THAT(error(), ContainsSubstring("is not valid JSON"));
    fs::remove(t.settingsFile);
    CHECK_THAT(error(), ContainsSubstring("cannot read the settings file"));
  }
  fs::remove_all(t.root);
}
