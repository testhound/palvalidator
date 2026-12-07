// SetupModeTest.cpp - DESIGN.md 9.1 step 9d: palsearch --setup, which does palsetup's computation
// through libs/palsetup and searches the in-sample bars.
//
// - The command line takes both split methods (percentages or dates) and never prompts.
// - The setup matches palsetup exactly: the settings file's data, clean start, split, target, stop,
//   threshold and bootstrap seed equal palsetup's golden settings file for the same request.
// - The search on the computed setup gives byte-identical exports to the classic palsearch run given
//   the same target/stop text, threshold and in-sample period by hand (daily and intraday).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <streambuf>
#include <string>
#include <vector>

#include <rapidjson/document.h>

#include "SearchCommandLine.h"
#include "SettingsFile.h"
#include "TradeExitSettings.h"

using namespace mkc_palsearch;
using Catch::Matchers::ContainsSubstring;

namespace
{
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;
  const std::string kDatasetDir = PALSEARCH_DATASET_DIR;
  const std::string kPalsetupGoldenDir = PALSEARCH_PALSETUP_GOLDEN_DIR;

  std::string readText(const std::filesystem::path& path)
  {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
  }

  rapidjson::Document readJson(const std::filesystem::path& path)
  {
    rapidjson::Document d;
    d.Parse(readText(path).c_str());
    REQUIRE_FALSE(d.HasParseError());
    return d;
  }

  std::filesystem::path freshDir(const std::string& name)
  {
    auto dir = std::filesystem::temp_directory_path() / ("palsearch_setup_test_" + name);
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    return dir;
  }

  void requireError(const std::vector<std::string>& args, const std::string& text)
  {
    INFO("expected an error containing: " << text);
    try
      {
        parseSearchCommandLine(args);
        FAIL("no error");
      }
    catch (const CommandLineError& e)
      {
        REQUIRE_THAT(std::string(e.what()), ContainsSubstring(text));
      }
  }

  std::vector<std::string> qqq(std::vector<std::string> more)
  {
    std::vector<std::string> a = {"--setup", "--data", kDatasetDir + "/QQQ.txt", "--catalog", kCatalogFile};
    a.insert(a.end(), more.begin(), more.end());
    return a;
  }

  /// Counts every attempt to read from the stream it replaces.
  class ReadCounter : public std::streambuf
  {
  public:
    int reads = 0;
  protected:
    int_type underflow() override { ++reads; return traits_type::eof(); }
  };

  std::string text(const rapidjson::Value& v) { return v.GetString(); }
}

TEST_CASE("palsearch --setup: options for both split methods", "[cli][setup]")
{
  const SearchCommand d = parseSearchCommandLine(qqq({}));
  REQUIRE(d.setup);
  CHECK_FALSE(d.setup->split.byDate());
  CHECK(d.setup->split.inSamplePercent == 60);
  CHECK(d.setup->split.outOfSamplePercent == 40);
  CHECK(d.setup->split.reservedPercent == 0);
  CHECK(d.setup->holdingPeriod == 1);
  CHECK(d.setup->targetMultiple == "1.0");
  CHECK(d.setup->searchLong);
  CHECK(d.setup->searchShort);
  CHECK_FALSE(d.config.longSide);   // computed when the command runs

  const SearchCommand p = parseSearchCommandLine(qqq({"--split", "70,20,10", "--is-start", "20211001",
                                                      "--holding-period", "2", "--side", "short",
                                                      "--target-multiple", "0.5", "--min-is-bars", "400",
                                                      "--settings", "x.json"}));
  CHECK(p.setup->split.inSamplePercent == 70);
  CHECK(p.setup->split.reservedPercent == 10);
  CHECK(p.setup->split.inSampleStart->text == "20211001");
  CHECK(p.setup->split.minInSampleBars == 400);
  CHECK(p.setup->holdingPeriod == 2);
  CHECK_FALSE(p.setup->searchLong);
  CHECK(p.setup->targetMultiple == "0.5");
  CHECK(p.setup->settingsFile == "x.json");

  const SearchCommand t = parseSearchCommandLine(qqq({"--is-end", "20231231", "--reserve", "5"}));
  CHECK(t.setup->split.byDate());
  CHECK(t.setup->split.reservedPercent == 5);
  const SearchCommand o = parseSearchCommandLine(qqq({"--is-end", "20231231", "--oos-end", "20241231"}));
  CHECK(o.setup->split.outOfSampleEnd->text == "20241231");
}

TEST_CASE("palsearch --setup: errors", "[cli][setup]")
{
  requireError(qqq({"--long", "1,1"}), "--setup computes the target");
  requireError(qqq({"--short-min-profitability", "60"}), "--setup computes the target");
  requireError(qqq({"--from", "20220101"}), "give --is-start/--is-end instead of --from/--to");
  requireError(qqq({"--split", "60,30"}), "expected IS,OOS,RES");
  requireError(qqq({"--split", "60,30,20"}), "add up to 100");
  requireError(qqq({"--split", "60,30,10", "--is-end", "20231231"}), "--split is a percentage split");
  requireError(qqq({"--reserve", "10"}), "--reserve is for a date split");
  requireError(qqq({"--oos-end", "20241231"}), "--oos-end needs --is-end");
  requireError(qqq({"--is-end", "20231231", "--oos-end", "20241231", "--reserve", "5"}), "--oos-end sets the reserve");
  requireError(qqq({"--is-end", "2023-12-31"}), "expected YYYYMMDD or YYYYMMDDTHHMMSS");
  requireError(qqq({"--side", "up"}), "--side: expected long, short or both");
  requireError(qqq({"--target-multiple", "3"}), "--target-multiple: expected 0.5, 1.0 or 2.0");
  requireError(qqq({"--side", "long", "--out-short", "s.txt"}), "--out-short needs the short side");
  requireError({"--setup", "--data", kDatasetDir + "/SSO_Hourly.txt", "--format", "tradestation",
                "--timeframe", "Intraday", "--catalog", kCatalogFile}, "--intraday-minutes is required");
  // setup options without --setup
  requireError({"--data", "x", "--catalog", "y", "--long", "1,1", "--is-end", "20231231"}, "--is-end needs --setup");
  requireError({"--data", "x", "--catalog", "y", "--long", "1,1", "--split", "60,40,0"}, "--split needs --setup");
}

TEST_CASE("palsearch --setup matches palsetup and never prompts", "[cli][setup]")
{
  const auto dir = freshDir("palsetup_parity");
  std::ostringstream log;
  ReadCounter counter;
  std::streambuf* saved = std::cin.rdbuf(&counter);
  // the request of palsetup's golden case QQQ: 60/30/10, holding period 1
  const SearchSummary s = runSearchCommand(
    parseSearchCommandLine(qqq({"--split", "60,30,10", "--out", (dir / "qqq.txt").string(),
                                "--output-dir", dir.string()})), log);
  std::cin.rdbuf(saved);
  CHECK(counter.reads == 0);

  // palsetup's validation tree, without PAL_Files; the IR file is the export of both sides.
  const auto valDir = dir / "QQQ_Validation" / "Daily" / "Roc1" / "Validation_Files";
  CHECK_FALSE(std::filesystem::exists(dir / "QQQ_Validation" / "Daily" / "Roc1" / "PAL_Files"));
  for (const char* rr : {"Risk_Reward_0_5", "Risk_Reward_1_1", "Risk_Reward_2_1"})
    {
      CHECK(std::filesystem::exists(valDir / rr / "QQQ_ALL.txt"));
      CHECK(readText(valDir / rr / "QQQ_config.csv") ==
            "QQQ,./QQQ_IR.txt,./QQQ_ALL.txt,PAL,20210827,20231019,20231020,20241115,Daily\n");
    }
  CHECK(readText(valDir / "Risk_Reward_1_1" / "QQQ_IR.txt") == readText(dir / "qqq.txt"));
  CHECK_FALSE(std::filesystem::exists(valDir / "Risk_Reward_0_5" / "QQQ_IR.txt"));
  for (const char* f : {"QQQ_OOS.txt", "QQQ_reserved.txt", "QQQ_Palsetup_Details.txt"})
    CHECK(std::filesystem::exists(valDir / f));

  const rapidjson::Document mine = readJson(valDir / "QQQ_settings.json");
  const rapidjson::Document golden = readJson(kPalsetupGoldenDir + "/QQQ.settings.json");
  CHECK(text(mine["program"]["name"]) == "palsearch");
  for (const char* section : {"cleanStart", "split", "holdingPeriod", "long", "short"})
    {
      INFO(section);
      CHECK(mine[section] == golden[section]);
    }
  for (const char* field : {"contentHashFnv1a64", "fileType", "format", "timeFrame", "symbol", "securityTick",
                            "bars", "first", "last"})
    {
      INFO(field);
      CHECK(mine["data"][field] == golden["data"][field]);
    }

  // The search used those values, and its in-sample bars are the split's.
  CHECK(num::toString(s.config.longSide->targetPercent) == text(golden["long"]["target"]));
  CHECK(num::toString(s.config.shortSide->stopPercent) == text(golden["short"]["stop"]));
  CHECK(s.numBars == golden["split"]["inSample"]["bars"].GetUint64());
  CHECK(s.firstBar == text(golden["split"]["inSample"]["first"]));
  CHECK(s.lastBar == text(golden["split"]["inSample"]["last"]));

  // The search section.
  const auto& search = mine["search"];
  CHECK(text(search["catalog"]["contentHashFnv1a64"]) == "fb34fbc0421a3684");   // catalog_fingerprint.txt
  CHECK(search["sides"].Size() == 2);
  CHECK(text(search["outputs"]["out"]) == (dir / "qqq.txt").string());
  CHECK(text(search["outputs"]["irFile"]) == (valDir / "Risk_Reward_1_1" / "QQQ_IR.txt").string());
  CHECK(search["candidateWindowBars"].GetUint() == 0);

  // validationFiles (step 9f-2): palsetup's section, plus the IR file in the 1.0 directory.
  REQUIRE(mine.HasMember("validationFiles"));
  const auto& files = mine["validationFiles"]["targetMultiples"];
  const auto& goldenFiles = golden["validationFiles"]["targetMultiples"];
  REQUIRE(files.Size() == 3);
  REQUIRE(goldenFiles.Size() == 3);
  for (rapidjson::SizeType i = 0; i < files.Size(); ++i)
    {
      INFO(text(files[i]["multiple"]));
      for (const char* field : {"multiple", "directory", "configFile", "dataFile", "dataContentHashFnv1a64"})
        CHECK(files[i][field] == goldenFiles[i][field]);
      CHECK_FALSE(goldenFiles[i].HasMember("irFile"));
      CHECK(files[i].HasMember("irFile") == (text(files[i]["multiple"]) == "1.0"));
    }
  CHECK(text(files[1]["irFile"]) == "QQQ_IR.txt");

  const std::string summary = log.str();
  CHECK_THAT(summary, ContainsSubstring("split: 60% / 30% / 10%"));
  CHECK_THAT(summary, ContainsSubstring("  in-sample: 20210827 to 20231019 (540 bars)"));
  CHECK_THAT(summary, ContainsSubstring("warning: In-sample period has 540 bars"));
  CHECK_THAT(summary, ContainsSubstring("    mode          rankings"));   // no zero fill from the decimals logged
  std::filesystem::remove_all(dir);
}

TEST_CASE("palsearch --setup: target multiple and one side", "[cli][setup]")
{
  const auto dir = freshDir("multiple");
  std::ostringstream log;
  const SearchSummary s = runSearchCommand(
    parseSearchCommandLine(qqq({"--split", "60,30,10", "--side", "long", "--target-multiple", "2.0",
                                "--modes", "Close", "--settings", (dir / "s.json").string(),
                                "--same-day-exits", "yes", "--max-hold-short", "12",
                                "--output-dir", dir.string()})), log);
  // palsetup's QQQ_2_0_LONG.TRS (golden settings: long.targetMultiples[2])
  const rapidjson::Document golden = readJson(kPalsetupGoldenDir + "/QQQ.settings.json");
  const auto& two = golden["long"]["targetMultiples"][2];
  REQUIRE(text(two["multiple"]) == "2.0");
  CHECK(num::toString(s.config.longSide->targetPercent) == text(two["target"]));
  CHECK(num::toString(s.config.longSide->stopPercent) == text(two["stop"]));
  CHECK(s.config.longSide->minProfitabilityPercent == std::stod(text(two["threshold"])));
  CHECK_FALSE(s.config.shortSide);
  CHECK_FALSE(s.result.shortResult);
  const rapidjson::Document mine = readJson(dir / "s.json");
  CHECK(text(mine["search"]["targetMultiple"]) == "2.0");
  // the exit rules the search used (palvalidator shows them for reference)
  const auto exits = mkc_palsetup::TradeExitSettings::fromSettings(mine);
  REQUIRE(exits);
  CHECK(*exits == mkc_palsetup::TradeExitSettings{true, 0, 12});   // long: the default, none (PAL's)
  // the IR file goes where palsetup's 2:1 config CSV expects it
  const auto valDir = dir / "QQQ_Validation" / "Daily" / "Roc1" / "Validation_Files";
  CHECK(std::filesystem::exists(valDir / "Risk_Reward_2_1" / "QQQ_IR.txt"));
  // validationFiles: relative to the settings file, which is not in Validation_Files here; every
  // file it names exists, with the recorded hash; the IR file is recorded for 2.0 only.
  const auto& files = mine["validationFiles"]["targetMultiples"];
  REQUIRE(files.Size() == 3);
  for (const auto& f : files.GetArray())
    {
      INFO(text(f["multiple"]));
      CHECK(text(f["directory"]).rfind("QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_", 0) == 0);
      const auto rr = dir / text(f["directory"]);
      CHECK(std::filesystem::exists(rr / text(f["configFile"])));
      CHECK(mkc_palsetup::fileContentHash(rr / text(f["dataFile"])) == text(f["dataContentHashFnv1a64"]));
      CHECK(f.HasMember("irFile") == (text(f["multiple"]) == "2.0"));
      if (f.HasMember("irFile"))
        CHECK(std::filesystem::exists(rr / text(f["irFile"])));
    }
  CHECK(text(files[2]["directory"]) == "QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_2_1");
  CHECK_FALSE(std::filesystem::exists(valDir / "Risk_Reward_1_1" / "QQQ_IR.txt"));
  std::filesystem::remove_all(dir);
}

namespace
{
  // Runs --setup, then the classic command with the setup's target/stop text, threshold text and
  // in-sample period given by hand, and requires byte-identical exports.
  void requireSameAsClassic(const std::string& name, std::vector<std::string> setupArgs,
                            std::vector<std::string> classicData)
  {
    const auto dir = freshDir(name);
    std::ostringstream log;
    for (const std::string& o : std::vector<std::string>{
           "--out-long", (dir / "setup_long.txt").string(), "--out-short", (dir / "setup_short.txt").string(),
           "--settings", (dir / "settings.json").string(), "--output-dir", dir.string(), "--single-threaded"})
      setupArgs.push_back(o);
    const SearchSummary s = runSearchCommand(parseSearchCommandLine(setupArgs), log);
    REQUIRE(s.result.longResult->patterns.size() + s.result.shortResult->patterns.size() > 0);

    const rapidjson::Document settings = readJson(dir / "settings.json");
    const auto& in = settings["split"]["inSample"];
    std::vector<std::string> classic = classicData;
    for (const std::string& o : std::vector<std::string>{
           "--catalog", kCatalogFile, "--name", s.config.sourceFile,
           "--from", text(in["first"]), "--to", text(in["last"]),
           "--long", text(settings["long"]["target"]) + "," + text(settings["long"]["stop"]),
           "--long-min-profitability", text(settings["long"]["threshold"]),
           "--short", text(settings["short"]["target"]) + "," + text(settings["short"]["stop"]),
           "--short-min-profitability", text(settings["short"]["threshold"]),
           "--out-long", (dir / "classic_long.txt").string(), "--out-short", (dir / "classic_short.txt").string(),
           "--single-threaded"})
      classic.push_back(o);
    const SearchSummary c = runSearchCommand(parseSearchCommandLine(classic), log);

    CHECK(c.numBars == s.numBars);
    CHECK(c.firstBar == s.firstBar);
    CHECK(c.lastBar == s.lastBar);
    CHECK(c.config.longSide->minProfitabilityPercent == s.config.longSide->minProfitabilityPercent);
    CHECK(readText(dir / "setup_long.txt") == readText(dir / "classic_long.txt"));
    CHECK(readText(dir / "setup_short.txt") == readText(dir / "classic_short.txt"));
    std::filesystem::remove_all(dir);
  }
}

TEST_CASE("palsearch --setup searches exactly what the classic command searches (daily, date split)",
          "[cli][setup]")
{
  requireSameAsClassic("daily",
                       {"--setup", "--data", kDatasetDir + "/QQQ.txt", "--catalog", kCatalogFile,
                        "--is-start", "20211001", "--is-end", "20231231", "--oos-end", "20241231"},
                       {"--data", kDatasetDir + "/QQQ.txt", "--symbol", "QQQ"});
}

TEST_CASE("palsearch --setup searches exactly what the classic command searches (intraday, real bar times)",
          "[cli][setup]")
{
  requireSameAsClassic("intraday",
                       {"--setup", "--data", kDatasetDir + "/SSO_Hourly.txt", "--catalog", kCatalogFile,
                        "--format", "tradestation", "--timeframe", "Intraday", "--intraday-minutes", "60", "--is-end", "20120507T150000",
                        "--reserve", "20", "--holding-period", "2", "--min-trades", "3",
                        "--max-consecutive-losers", "100"},
                       {"--data", kDatasetDir + "/SSO_Hourly.txt", "--format", "tradestation",
                        "--timeframe", "Intraday", "--symbol", "SSO", "--min-trades", "3",
                        "--max-consecutive-losers", "100"});
}

// Where the run summary goes with --output-dir (DESIGN.md 9.5).
namespace
{
  /// A small --setup run on QQQ in `dir`, plus `more` options; returns the settings file's
  /// search.outputs.summary.
  std::string runSmallSetup(const std::filesystem::path& dir, std::vector<std::string> more, std::ostream& log)
  {
    std::vector<std::string> args = {"--split", "60,30,10", "--side", "long", "--modes", "Close",
                                      "--settings", (dir / "settings.json").string()};
    args.insert(args.end(), more.begin(), more.end());
    runSearchCommand(parseSearchCommandLine(qqq(args)), log);
    return text(readJson(dir / "settings.json")["search"]["outputs"]["summary"]);
  }
}

TEST_CASE("palsearch --setup: a relative --summary is under --output-dir", "[cli][setup][summary]")
{
  const auto dir = freshDir("summary_relative");
  std::ostringstream log;
  const std::string recorded = runSmallSetup(dir, {"--output-dir", dir.string(), "--summary", "summary.txt"}, log);
  const auto expected = dir / "summary.txt";
  CHECK(recorded == expected.string());
  REQUIRE(std::filesystem::exists(expected));
  CHECK_FALSE(std::filesystem::exists("summary.txt"));
  CHECK_THAT(readText(expected), ContainsSubstring("summary file: " + expected.string() + "\n"));
  CHECK_THAT(readText(expected), ContainsSubstring("total patterns: "));
  CHECK_THAT(log.str(), !ContainsSubstring("PAL pattern search summary"));   // not printed
  CHECK_FALSE(std::filesystem::exists(dir / "QQQ_search_summary.txt"));     // --summary replaces the default
  std::filesystem::remove_all(dir);
}

TEST_CASE("palsearch --setup: an absolute --summary is used as given", "[cli][setup][summary]")
{
  const auto dir = freshDir("summary_absolute");
  const auto elsewhere = freshDir("summary_absolute_elsewhere");
  const auto file = elsewhere / "summary.txt";
  REQUIRE(file.is_absolute());
  std::ostringstream log;
  const std::string recorded = runSmallSetup(dir, {"--output-dir", dir.string(), "--summary", file.string()}, log);
  CHECK(recorded == file.string());
  REQUIRE(std::filesystem::exists(file));
  CHECK_THAT(readText(file), ContainsSubstring("summary file: " + file.string() + "\n"));
  CHECK_FALSE(std::filesystem::exists(dir / "summary.txt"));
  std::filesystem::remove_all(dir);
  std::filesystem::remove_all(elsewhere);
}

TEST_CASE("palsearch: without --output-dir a relative --summary stays relative to the working directory",
          "[cli][setup][summary]")
{
  CHECK(parseSearchCommandLine(qqq({"--summary", "summary.txt"})).summaryFile == "summary.txt");
  CHECK(parseSearchCommandLine({"--data", kDatasetDir + "/QQQ.txt", "--long", "1,1", "--summary", "s/summary.txt"})
          .summaryFile == "s/summary.txt");
  // the option order does not matter
  CHECK(parseSearchCommandLine(qqq({"--summary", "summary.txt", "--output-dir", "out"})).summaryFile ==
        (std::filesystem::path("out") / "summary.txt").string());
  CHECK_FALSE(parseSearchCommandLine(qqq({})).setup->outputDirGiven);
}

TEST_CASE("palsearch --setup --output-dir without --summary: printed and written to <SYM>_search_summary.txt",
          "[cli][setup][summary]")
{
  const auto dir = freshDir("summary_default");
  std::ostringstream log;
  const std::string recorded = runSmallSetup(dir, {"--output-dir", dir.string()}, log);
  const auto expected = dir / "QQQ_search_summary.txt";
  CHECK(recorded == expected.string());
  REQUIRE(std::filesystem::exists(expected));
  const std::string file = readText(expected);
  CHECK(file.rfind("PAL pattern search summary\n", 0) == 0);
  CHECK_THAT(file, ContainsSubstring("summary file: " + expected.string() + "\n"));
  CHECK_THAT(file, ContainsSubstring("total patterns: "));
  // still printed, as without --output-dir, with the same header line
  CHECK_THAT(log.str(), ContainsSubstring("PAL pattern search summary"));
  CHECK_THAT(log.str(), ContainsSubstring("summary file: " + expected.string() + "\n"));
  std::filesystem::remove_all(dir);
}
