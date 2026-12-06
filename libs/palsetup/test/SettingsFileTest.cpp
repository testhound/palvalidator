// libs/palsetup: the shared threshold, the split record, and the settings file against the config CSV
// (DESIGN.md 9.1, step 9b).

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include <rapidjson/document.h>

#include "CleanStartSelection.h"
#include "DecimalConstants.h"
#include "FileOperations.h"
#include "ProfitabilityThreshold.h"
#include "SettingsFile.h"
#include "SetupPipeline.h"
#include "SplitDates.h"
#include "StatisticsCalculator.h"
#include "TimeSeriesProcessor.h"

using namespace mkc_palsetup;
using mkc_timeseries::DecimalConstants;
namespace fs = std::filesystem;

namespace
{
  Num decimalOf(const char* text) { return DecimalConstants<Num>::createDecimal(text); }

  std::vector<std::string> splitCsv(const std::string& line)
  {
    std::vector<std::string> fields;
    std::stringstream in(line);
    std::string field;
    while (std::getline(in, field, ','))
      fields.push_back(field);
    return fields;
  }

  std::string readFile(const fs::path& file)
  {
    std::ifstream in(file, std::ios::binary);
    std::ostringstream out;
    out << in.rdbuf();
    return out.str();
  }

  struct Run
  {
    SetupConfiguration config;
    std::shared_ptr<mkc_timeseries::OHLCTimeSeries<Num>> series;
    CleanStartSelection selection;
    SplitPlan plan;
    SplitTimeSeriesData split;
    SplitDates dates;
    CombinedStatisticsResults stats;
  };

  // palsetup's computation on a dataset file, without the interactive questions.
  Run runSetup(const SetupConfiguration& config)
  {
    TimeSeriesProcessor processor;
    auto series = processor.loadTimeSeries(config.getFileType(), config.getHistoricDataFileName(),
                                           config.getSecurityTick(), config.getTimeFrame(),
                                           config.getTickerSymbol());
    CleanStartSelection selection = selectCleanStart(config, *series);
    SplitPlan plan = planSplit(*series, selection.cleanStart.getStartIndex(), config);
    SplitTimeSeriesData split = processor.splitTimeSeries(*series, plan, config);
    SplitDates dates = describeSplit(split, config.getTimeFrameStr() == "Intraday");
    StatisticsCalculator calculator;
    CombinedStatisticsResults stats =
      calculator.calculateSeparateStopAndTarget(split.getInSample(), config.getHoldingPeriod());
    return Run{config, series, selection, plan, split, dates, stats};
  }

  // The settings file and the config CSV must hold the same dates.
  void checkSettingsAgainstConfigCsv(const Run& run, const fs::path& dir)
  {
    const fs::path settingsFile =
      writeSetupSettingsFile(dir, SetupRunRecord{"palsetup", run.config, *run.series, run.selection,
                                                 run.dates, run.stats, run.plan});
    rapidjson::Document doc;
    doc.Parse(readFile(settingsFile).c_str());
    REQUIRE_FALSE(doc.HasParseError());

    FileOperations files;
    files.writeConfigFile(dir.string(), run.config.getTickerSymbol(), run.dates, run.config.getTimeFrameStr());
    std::string line;
    std::ifstream csv(dir / (run.config.getTickerSymbol() + "_config.csv"));
    std::getline(csv, line);
    const auto fields = splitCsv(line);
    REQUIRE(fields.size() == 9);

    const auto& split = doc["split"];
    CHECK(fields[4] == split["inSample"]["first"].GetString());
    CHECK(fields[5] == split["inSample"]["last"].GetString());
    CHECK(fields[6] == split["outOfSample"]["first"].GetString());
    CHECK(fields[7] == split["outOfSample"]["last"].GetString());
    CHECK(split["inSample"]["bars"].GetUint64() == run.split.getInSample().getNumEntries());
    CHECK(split["outOfSample"]["bars"].GetUint64() == run.split.getOutOfSample().getNumEntries());
    CHECK(split["reserved"]["bars"].GetUint64() == run.split.getReserved().getNumEntries());

    // Target, stop and threshold are the exact text of the values palsetup writes.
    const auto& longStats = run.stats.getLongResults();
    CHECK(std::string(doc["long"]["target"].GetString()) == decimalText(longStats.getProfitTargetValue()));
    CHECK(std::string(doc["long"]["stop"].GetString()) == decimalText(longStats.getStopValue()));
    CHECK(std::string(doc["long"]["threshold"].GetString()) ==
          decimalText(profitabilityThreshold(longStats.getProfitTargetValue(), longStats.getStopValue())));
    CHECK(std::string(doc["long"]["bootstrap"]["masterSeed"].GetString()) ==
          std::to_string(longStats.getBootstrap().masterSeed));
    CHECK(longStats.getBootstrap().blockLength > 0);
  }

  fs::path freshDirectory(const std::string& name)
  {
    const fs::path dir = fs::temp_directory_path() / ("palsetup_test_" + name);
    fs::remove_all(dir);
    fs::create_directories(dir);
    return dir;
  }
}

TEST_CASE("profitabilityThreshold reproduces palsetup's printed thresholds", "[palsetup]")
{
  // docs/pal-replacement/fixtures/*_palsetup.txt (DESIGN.md 3.7)
  CHECK(decimalText(profitabilityThreshold(decimalOf("1.08202"), decimalOf("1.394308"))) == "72.04542098");
  CHECK(decimalText(profitabilityThreshold(decimalOf("1.197429"), decimalOf("1.211169"))) == "66.91972159");
  CHECK(decimalText(profitabilityThreshold(decimalOf("2.9257312"), decimalOf("3.323406"))) == "69.43621842");
  CHECK(decimalText(profitabilityThreshold(decimalOf("2.9244484"), decimalOf("3.4026765"))) == "69.94339072");
  // base target/stop: target == stop gives 2/3
  CHECK(decimalText(profitabilityThreshold(decimalOf("1"), decimalOf("1"))) == "66.66666667");
}

TEST_CASE("formatSplitDate: YYYYMMDD daily, YYYYMMDDTHHMMSS intraday", "[palsetup]")
{
  const boost::posix_time::ptime t(boost::gregorian::date(2012, 5, 10), boost::posix_time::hours(14));
  CHECK(formatSplitDate(t, false) == "20120510");
  CHECK(formatSplitDate(t, true) == "20120510T140000");
}

TEST_CASE("fileContentHash is FNV-1a 64", "[palsetup]")
{
  const fs::path dir = freshDirectory("hash");
  { std::ofstream(dir / "empty", std::ios::binary); }
  { std::ofstream(dir / "a", std::ios::binary) << "a"; }
  CHECK(fileContentHash(dir / "empty") == "cbf29ce484222325");
  CHECK(fileContentHash(dir / "a") == "af63dc4c8601ec8c");
  CHECK_THROWS(fileContentHash(dir / "missing"));
  fs::remove_all(dir);
}

TEST_CASE("Settings file and config CSV hold the same split (daily, with a reserve)", "[palsetup]")
{
  const SetupConfiguration config("QQQ", "Daily", mkc_timeseries::TimeFrame::DAILY, 5,
                                  PALSETUP_DATASET_DIR "/QQQ.txt", decimalOf("0.01"), 0, false, "",
                                  60.0, 30.0, 10.0, 1);
  const Run run = runSetup(config);
  const fs::path dir = freshDirectory("daily");
  checkSettingsAgainstConfigCsv(run, dir);

  rapidjson::Document doc;
  doc.Parse(readFile(dir / "QQQ_settings.json").c_str());
  CHECK(doc["settingsVersion"].GetInt() == kSettingsFileVersion);
  CHECK(std::string(doc["data"]["format"].GetString()) == "pal");
  CHECK(doc["data"]["bars"].GetUint64() == run.series->getNumEntries());
  CHECK(doc["split"]["reserved"]["bars"].GetUint64() > 0);
  CHECK(std::string(doc["split"]["reserved"]["first"].GetString()) > doc["split"]["outOfSample"]["last"].GetString());
  CHECK(doc["holdingPeriod"].GetInt() == 1);
  CHECK_FALSE(doc.HasMember("exits"));   // written only by a search, with the exits it used
  CHECK_FALSE(doc.HasMember("validationFiles"));   // only when writeValidationOutputs gives the files
  REQUIRE(doc["long"]["targetMultiples"].Size() == 3);
  CHECK(std::string(doc["long"]["targetMultiples"][1]["target"].GetString()) == doc["long"]["target"].GetString());
  CHECK(std::string(doc["short"]["targetMultiples"][2]["file"].GetString()) == "QQQ_2_0_SHORT.TRS");
  fs::remove_all(dir);
}

TEST_CASE("Settings file and config CSV hold the same split (intraday, no reserve)", "[palsetup]")
{
  const SetupConfiguration config("SSO", "Intraday", mkc_timeseries::TimeFrame::INTRADAY, 3,
                                  PALSETUP_DATASET_DIR "/SSO_Hourly.txt", decimalOf("0.01"), 60, false, "",
                                  70.0, 30.0, 0.0, 2);
  const Run run = runSetup(config);
  const fs::path dir = freshDirectory("intraday");
  checkSettingsAgainstConfigCsv(run, dir);

  rapidjson::Document doc;
  doc.Parse(readFile(dir / "SSO_settings.json").c_str());
  CHECK(doc["data"]["intradayMinutes"].GetInt() == 60);
  CHECK(doc["split"]["reserved"]["bars"].GetUint64() == 0);
  CHECK(doc["split"]["reserved"]["first"].IsNull());
  // intraday dates keep their time of day, so the periods cannot overlap
  CHECK(std::string(doc["split"]["inSample"]["last"].GetString()).size() == 15);
  fs::remove_all(dir);
}

TEST_CASE("The exits section: written and read back; malformed sections rejected", "[palsetup]")
{
  const TradeExitSettings exits{true, 5, 0};
  rapidjson::Document doc;
  doc.SetObject();
  doc.AddMember("exits", exits.toJson(doc.GetAllocator()), doc.GetAllocator());
  REQUIRE(TradeExitSettings::fromSettings(doc));
  CHECK(*TradeExitSettings::fromSettings(doc) == exits);
  CHECK(doc["exits"]["maxHoldingBarsLong"].GetUint() == 5);

  rapidjson::Document none;
  none.Parse("{\"holdingPeriod\": 1}");
  CHECK_FALSE(TradeExitSettings::fromSettings(none));

  for (const char* bad : {"{\"exits\": 8}",
                          "{\"exits\": {\"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8}}",
                          "{\"exits\": {\"sameDayExits\": 0, \"maxHoldingBarsLong\": 8, \"maxHoldingBarsShort\": 8}}",
                          "{\"exits\": {\"sameDayExits\": false, \"maxHoldingBarsLong\": -1, \"maxHoldingBarsShort\": 8}}",
                          "{\"exits\": {\"sameDayExits\": false, \"maxHoldingBarsLong\": 8}}"})
    {
      rapidjson::Document d;
      d.Parse(bad);
      INFO(bad);
      CHECK_THROWS_AS(TradeExitSettings::fromSettings(d), std::runtime_error);
    }
}

TEST_CASE("validationFiles: each Risk_Reward directory, relative to the settings file", "[palsetup]")
{
  const SetupConfiguration config("QQQ", "Daily", mkc_timeseries::TimeFrame::DAILY, 5,
                                  PALSETUP_DATASET_DIR "/QQQ.txt", decimalOf("0.01"), 0, false, "",
                                  60.0, 30.0, 10.0, 1);
  std::ostringstream log;
  const PreparedSetup setup = prepareSetup(config, log);
  const CombinedStatisticsResults stats = computeTargetsAndStops(setup);
  const fs::path root = freshDirectory("validation_files");
  const DirectoryPaths paths = createOutputDirectories(setup, root, false);
  const fs::path valDir = paths.getValDir();

  SECTION("default settings file (in Validation_Files), no IR file")
  {
    const ValidationOutputs out = writeValidationOutputs(setup, stats, paths, log, "palsetup");
    CHECK(out.settingsFile == valDir / "QQQ_settings.json");
    rapidjson::Document doc;
    doc.Parse(readFile(out.settingsFile).c_str());
    REQUIRE_FALSE(doc.HasParseError());
    const auto& files = doc["validationFiles"]["targetMultiples"];
    REQUIRE(files.Size() == 3);
    const char* multiples[] = {"0.5", "1.0", "2.0"};
    const char* dirs[] = {"Risk_Reward_0_5", "Risk_Reward_1_1", "Risk_Reward_2_1"};
    for (rapidjson::SizeType i = 0; i < 3; ++i)
      {
        const auto& f = files[i];
        CHECK(std::string(f["multiple"].GetString()) == multiples[i]);
        CHECK(std::string(f["directory"].GetString()) == dirs[i]);
        CHECK(std::string(f["configFile"].GetString()) == "QQQ_config.csv");
        CHECK(std::string(f["dataFile"].GetString()) == "QQQ_ALL.txt");
        CHECK(std::string(f["dataContentHashFnv1a64"].GetString()) == fileContentHash(valDir / dirs[i] / "QQQ_ALL.txt"));
        CHECK_FALSE(f.HasMember("irFile"));
      }
  }
  SECTION("settings file elsewhere; an IR file in the 2:1 directory")
  {
    fs::create_directories(root / "elsewhere");
    const fs::path ir = valDir / "Risk_Reward_2_1" / "QQQ_IR.txt";
    { std::ofstream(ir) << "patterns"; }
    writeValidationOutputs(setup, stats, paths, log, "palsearch", nullptr, root / "elsewhere" / "s.json", nullptr, ir);
    rapidjson::Document doc;
    doc.Parse(readFile(root / "elsewhere" / "s.json").c_str());
    const auto& files = doc["validationFiles"]["targetMultiples"];
    REQUIRE(files.Size() == 3);
    const fs::path relVal = valDir.lexically_relative(root);
    CHECK(std::string(files[2]["directory"].GetString()) == ("../" / relVal / "Risk_Reward_2_1").generic_string());
    CHECK(fs::exists(root / "elsewhere" / files[2]["directory"].GetString() / files[2]["dataFile"].GetString()));
    CHECK(std::string(files[2]["irFile"].GetString()) == "QQQ_IR.txt");
    CHECK_FALSE(files[0].HasMember("irFile"));
    CHECK_FALSE(files[1].HasMember("irFile"));
  }
  SECTION("an IR file outside the Risk_Reward directories is an error")
  {
    CHECK_THROWS_AS(writeValidationOutputs(setup, stats, paths, log, "palsearch", nullptr, std::nullopt, nullptr,
                                           valDir / "QQQ_IR.txt"),
                    std::invalid_argument);
  }
  fs::remove_all(root);
}
