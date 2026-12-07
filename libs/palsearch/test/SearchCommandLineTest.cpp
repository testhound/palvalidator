// SearchCommandLineTest.cpp - DESIGN.md 9 step 7: the palsearch command and the hand-off to
// palvalidator (the export file it reads, and the AST list built directly from the search).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "AstBuilder.h"
#include "IndexDate.h"
#include "PalAst.h"
#include "PalExportWriter.h"
#include "PalTestSupport.h"
#include "SearchCommandLine.h"

using namespace mkc_palsearch;
using Catch::Matchers::ContainsSubstring;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;
  const std::string kDatasetDir = PALSEARCH_DATASET_DIR;

  std::vector<std::string> diaArgs()
  {
    return {"--data", kFixtureDir + "/DIA_IS.txt", "--catalog", kCatalogFile,
            "--long", "1.08202,1.394308", "--short", "1.197429,1.211169"};
  }

  std::vector<std::string> with(std::vector<std::string> a, const std::vector<std::string>& more)
  {
    a.insert(a.end(), more.begin(), more.end());
    return a;
  }

  std::string readFile(const std::string& path)
  {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
  }

  /// A fresh scratch directory under the system temp directory.
  std::filesystem::path scratchDir(const std::string& name)
  {
    auto dir = std::filesystem::temp_directory_path() / ("palsearch_cli_test_" + name);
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
}

TEST_CASE("Command line: defaults and settings", "[cli]")
{
  SECTION("defaults")
  {
    const SearchCommand c = parseSearchCommandLine(diaArgs());
    REQUIRE(c.config.sourceFile == "DIA_IS.txt");
    REQUIRE(c.config.candidateWindowBars == 0);   // production default: the whole history
    REQUIRE(c.config.maxDelay == 5);
    REQUIRE(c.config.minTrades == 9);
    REQUIRE(c.config.maxConsecutiveLosers == 4);
    REQUIRE(c.config.minProfitFactor == 0.0);
    REQUIRE(c.config.searchModes == allSearchModes());
    REQUIRE(c.config.longSide->targetPercent == num::DefaultNumber(std::string("1.08202")));
    REQUIRE(c.config.longSide->minProfitabilityPercent == profitabilityThreshold(1.08202, 1.394308));
    REQUIRE_FALSE(c.singleThreaded);
    REQUIRE_FALSE(c.data.symbol.has_value());
  }
  SECTION("PAL-compatible, explicit window and thresholds")
  {
    REQUIRE(parseSearchCommandLine(with(diaArgs(), {"--pal-compatible"})).config.candidateWindowBars == 500);
    REQUIRE(parseSearchCommandLine(with(diaArgs(), {"--pal-compatible", "--window", "250"})).config.candidateWindowBars == 250);
    const SearchCommand c = parseSearchCommandLine(with(diaArgs(), {
      "--long-min-profitability", "72.04542098", "--short-min-profitability", "66.91972159",
      "--max-delay", "3", "--min-trades", "10", "--max-consecutive-losers", "5", "--min-profit-factor", "2.5",
      "--modes", "Close,Mixed", "--single-threaded", "--name", "DIA_X.txt"}));
    REQUIRE(c.config.longSide->minProfitabilityPercent == 72.04542098);
    REQUIRE(c.config.shortSide->minProfitabilityPercent == 66.91972159);
    REQUIRE(c.config.maxDelay == 3);
    REQUIRE(c.config.minTrades == 10);
    REQUIRE(c.config.maxConsecutiveLosers == 5);
    REQUIRE(c.config.minProfitFactor == 2.5);
    REQUIRE(c.config.searchModes == std::set<SearchMode>{SearchMode::Close, SearchMode::Mixed});
    REQUIRE(c.singleThreaded);
    REQUIRE(c.config.sourceFile == "DIA_X.txt");
  }
  SECTION("one side only, dates and data formats")
  {
    const SearchCommand c = parseSearchCommandLine({
      "--data", "x/SSO.txt", "--catalog", "c.json", "--short", "2,3", "--format", "tradestation",
      "--timeframe", "Intraday", "--from", "20120402", "--to", "20120430T120000"});
    REQUIRE_FALSE(c.config.longSide.has_value());
    REQUIRE(c.config.shortSide.has_value());
    REQUIRE(c.data.format == mkc_timeseries::CsvFileFormatType::TRADESTATION);
    REQUIRE(c.data.timeFrame == mkc_timeseries::TimeFrame::INTRADAY);
    REQUIRE(*c.data.first == boost::posix_time::time_from_string("2012-04-02 00:00:00"));
    REQUIRE(*c.data.last == boost::posix_time::time_from_string("2012-04-30 12:00:00"));
    // A date-only --to includes the whole day.
    const SearchCommand d = parseSearchCommandLine(with(diaArgs(), {"--to", "20170215"}));
    REQUIRE(d.data.last->date() == boost::gregorian::date(2017, 2, 15));
    REQUIRE(d.data.last->time_of_day() > boost::posix_time::hours(23));
  }
  SECTION("delay blocking and exit prices (DESIGN.md 8.6)")
  {
    // Production: SignalBar, and targets/stops rounded to the tick of the file's symbol.
    const SearchCommand c = parseSearchCommandLine(diaArgs());
    REQUIRE(c.config.delayBlockingRule == DelayBlockingRule::SignalBar);
    REQUIRE(c.config.exitTickSymbol == std::optional<std::string>("DIA"));
    // --symbol names the security.
    REQUIRE(parseSearchCommandLine(with(diaArgs(), {"--symbol", "SPY"})).config.exitTickSymbol ==
            std::optional<std::string>("SPY"));
    // PAL-compatible: PAL's rule and unrounded prices, unless overridden.
    const SearchCommand pal = parseSearchCommandLine(with(diaArgs(), {"--pal-compatible"}));
    REQUIRE(pal.config.delayBlockingRule == DelayBlockingRule::PalFormationBar);
    REQUIRE_FALSE(pal.config.exitTickSymbol.has_value());
    const SearchCommand mixed = parseSearchCommandLine(
      with(diaArgs(), {"--pal-compatible", "--delay-blocking", "SignalBar", "--exit-prices", "tick"}));
    REQUIRE(mixed.config.delayBlockingRule == DelayBlockingRule::SignalBar);
    REQUIRE(mixed.config.exitTickSymbol == std::optional<std::string>("DIA"));
    const SearchCommand unrounded = parseSearchCommandLine(
      with(diaArgs(), {"--delay-blocking", "PalFormationBar", "--exit-prices", "unrounded"}));
    REQUIRE(unrounded.config.delayBlockingRule == DelayBlockingRule::PalFormationBar);
    REQUIRE_FALSE(unrounded.config.exitTickSymbol.has_value());
    // A symbol without security attributes needs unrounded prices.
    REQUIRE_FALSE(parseSearchCommandLine({"--data", "d/NOSUCH_IS.txt", "--catalog", "c.json", "--long", "1,1",
                                          "--exit-prices", "unrounded"}).config.exitTickSymbol);
  }
  SECTION("exit rules (DESIGN.md 8.6)")
  {
    // The default: PAL's exit rules (same-day exits, no holding period); palvalidator chooses the
    // validation exit rules at validation time. The other production settings stay.
    const SearchCommand c = parseSearchCommandLine(diaArgs());
    REQUIRE(c.config.sameDayExits);
    REQUIRE(c.config.maxHoldingPeriodLong == 0);
    REQUIRE(c.config.maxHoldingPeriodShort == 0);
    REQUIRE(c.config.exitRules(Side::Long) == ExitRules::pal());
    REQUIRE(c.config.exitRules(Side::Short) == ExitRules::pal());
    REQUIRE(c.config.delayBlockingRule == DelayBlockingRule::SignalBar);
    REQUIRE(c.config.exitTickSymbol == std::optional<std::string>("DIA"));
    REQUIRE(c.config.candidateWindowBars == 0);
    // palvalidator's former defaults, given explicitly.
    const SearchCommand old = parseSearchCommandLine(
      with(diaArgs(), {"--same-day-exits", "no", "--max-hold", "8"}));
    REQUIRE(old.config.exitRules(Side::Long) == ExitRules{false, 8});
    REQUIRE(old.config.exitRules(Side::Short) == ExitRules{false, 8});
    // PAL-compatible: same-day exits, no holding period, unless given.
    const SearchCommand pal = parseSearchCommandLine(with(diaArgs(), {"--pal-compatible"}));
    REQUIRE(pal.config.sameDayExits);
    REQUIRE(pal.config.exitRules(Side::Long) == ExitRules::pal());
    REQUIRE(pal.config.exitRules(Side::Short) == ExitRules::pal());
    const SearchCommand palHold = parseSearchCommandLine(
      with(diaArgs(), {"--pal-compatible", "--same-day-exits", "no", "--max-hold-short", "6"}));
    REQUIRE(palHold.config.exitRules(Side::Long) == ExitRules{false, 0});
    REQUIRE(palHold.config.exitRules(Side::Short) == ExitRules{false, 6});
    // Both sides, then one side overridden (later options win).
    const SearchCommand both = parseSearchCommandLine(
      with(diaArgs(), {"--same-day-exits", "yes", "--max-hold", "10", "--max-hold-long", "0"}));
    REQUIRE(both.config.exitRules(Side::Long) == ExitRules{true, 0});
    REQUIRE(both.config.exitRules(Side::Short) == ExitRules{true, 10});
  }
  SECTION("help")
  {
    REQUIRE(parseSearchCommandLine({"--help"}).help);
    REQUIRE_THAT(searchUsage(), ContainsSubstring("--pal-compatible"));
  }
}

TEST_CASE("Command line: errors", "[cli]")
{
  requireError({"--catalog", "c.json", "--long", "1,1"}, "--data is required");
  requireError({"--data", "d.txt", "--catalog", "c.json"}, "--long T,S, --short T,S or both");
  requireError(with(diaArgs(), {"--long", "1.2"}), "TARGET,STOP");
  requireError(with(diaArgs(), {"--long", "1,2,3"}), "TARGET,STOP");
  requireError(with(diaArgs(), {"--long", "0,1"}), "positive");
  requireError(with(diaArgs(), {"--short", "1,abc"}), "expected a number");
  requireError(with(diaArgs(), {"--max-delay", "26"}), "0 to 25");
  requireError(with(diaArgs(), {"--min-trades", "-1"}), "whole number");
  requireError(with(diaArgs(), {"--window", "1.5"}), "whole number");
  requireError(with(diaArgs(), {"--modes", "Close,Deep"}), "unknown search mode 'Deep'");
  requireError(with(diaArgs(), {"--format", "excel"}), "--format");
  requireError(with(diaArgs(), {"--timeframe", "Weekly"}), "Daily or Intraday");
  requireError(with(diaArgs(), {"--timeframe", "Intraday"}), "--format pal is daily only");
  requireError(with(diaArgs(), {"--from", "2017-02-15"}), "YYYYMMDD");
  requireError(with(diaArgs(), {"--from", "20170215", "--to", "20170101"}), "--to is before --from");
  requireError(with(diaArgs(), {"--long-min-profitability", "120"}), "between 0 and 100");
  requireError({"--data", "d.txt", "--catalog", "c.json", "--short", "1,1", "--long-min-profitability", "70"},
               "needs --long");
  requireError({"--data", "d.txt", "--catalog", "c.json", "--short", "1,1", "--out-long", "x"}, "needs --long");
  requireError(with(diaArgs(), {"--out", "x", "--out-long", "x"}), "same file");
  requireError(with(diaArgs(), {"--name", "DIA IS.txt"}), "white space");
  requireError(with(diaArgs(), {"--bogus", "1"}), "unknown option '--bogus'");
  requireError(with(diaArgs(), {"--delay-blocking", "Formation"}), "expected SignalBar or PalFormationBar");
  requireError(with(diaArgs(), {"--same-day-exits", "true"}), "--same-day-exits: expected yes or no");
  requireError(with(diaArgs(), {"--max-hold", "-1"}), "whole number");
  requireError(with(diaArgs(), {"--max-hold-long", "x"}), "whole number");
  requireError(with(diaArgs(), {"--exit-prices", "round"}), "expected tick or unrounded");
  requireError({"--data", "d/NOSUCH_IS.txt", "--catalog", "c.json", "--long", "1,1"},
               "'NOSUCH' has no security attributes; give --symbol, or --exit-prices unrounded");
  requireError(with(diaArgs(), {"stray"}), "unexpected argument 'stray'");
  requireError(with(diaArgs(), {"--out"}), "--out: missing value");
}

TEST_CASE("palsearch writes exactly the reference outputs, on any thread count", "[cli][fixture]")
{
  const auto dir = scratchDir("dia");
  for (bool single : {false, true})
    {
      DYNAMIC_SECTION((single ? "single-threaded" : "all threads"))
      {
        auto args = with(diaArgs(), {"--pal-compatible", "--out", (dir / "both.txt").string(),
                                     "--out-long", (dir / "long.txt").string(),
                                     "--out-short", (dir / "short.txt").string(),
                                     "--summary", (dir / "summary.txt").string()});
        if (single)
          args.push_back("--single-threaded");
        std::ostringstream log;
        const SearchSummary s = runSearchCommand(parseSearchCommandLine(args), log);
        REQUIRE(log.str().empty());   // the summary went to its file

        const std::string longRef = palsearch_test::readGzipFile(kFixtureDir + "/reference_output/DIA_All_L_w500.txt.gz");
        const std::string shortRef = palsearch_test::readGzipFile(kFixtureDir + "/reference_output/DIA_All_S_w500.txt.gz");
        REQUIRE(readFile((dir / "long.txt").string()) == longRef);
        REQUIRE(readFile((dir / "short.txt").string()) == shortRef);

        // Both sides in one file: one header, then the long blocks, then the short blocks.
        const std::string header = PalExportWriter::formatFileHeader();
        REQUIRE(longRef.rfind(header, 0) == 0);
        REQUIRE(readFile((dir / "both.txt").string()) == longRef + shortRef.substr(header.size()));

        const std::string summary = readFile((dir / "summary.txt").string());
        REQUIRE_THAT(summary, ContainsSubstring("bars: 4303 (20000110 to 20170215)"));
        REQUIRE_THAT(summary, ContainsSubstring("candidate window: 500 bars"));
        REQUIRE_THAT(summary, ContainsSubstring("hypotheses tested: 944358"));
        REQUIRE_THAT(summary, ContainsSubstring("hypotheses eligible: 148219"));
        REQUIRE_THAT(summary, ContainsSubstring("total patterns: 12838"));
        REQUIRE_THAT(summary, ContainsSubstring("target 1.08202%, stop 1.394308%"));
        REQUIRE_THAT(summary, ContainsSubstring("same-day exits: yes\n"));
        REQUIRE_THAT(summary, ContainsSubstring("maximum holding period: long none, short none\n"));

        // One summary line per pattern (mode, Index, Index Date, delay, trades, win %, PF, CL, time
        // exits). PAL's threshold Pf/(Pf + T/S) with Pf = 2 means every pattern has a nominal profit
        // factor of at least 2; PAL's rules have no time exits.
        std::size_t patternLines = 0;
        std::istringstream lines(summary);
        for (std::string line; std::getline(lines, line);)
          {
            std::istringstream fields(line);
            std::vector<std::string> f{std::istream_iterator<std::string>(fields), {}};
            if (f.size() == 9 && (f[0] == "Close" || f[0] == "HighLow" || f[0] == "Mixed" || f[0] == "OpenClose"))
              {
                ++patternLines;
                INFO(line);
                REQUIRE((f[6] == "inf" || std::stod(f[6]) >= 2.0 - 1e-9));
                REQUIRE(f[8] == "0");
              }
          }
        REQUIRE(patternLines == 12838);
        for (const auto& p : s.result.allPatterns())
          REQUIRE(p.profitFactor >= 2.0 - 1e-9);
        REQUIRE(s.numTemplates == 521);
        REQUIRE(s.result.numPatterns() == 12838);
      }
    }
  std::filesystem::remove_all(dir);
}

TEST_CASE("The AST list handed to palvalidator equals the parse of the export", "[cli][fixture]")
{
  // DESIGN.md 4.1 F6: palvalidator can take the search's patterns directly (AstBuilder) or read the
  // export; both must give the same PriceActionLabSystem.
  const auto dir = scratchDir("ast");
  const auto file = (dir / "DIA.txt").string();
  std::ostringstream log;
  const SearchSummary s = runSearchCommand(
    parseSearchCommandLine(with(diaArgs(), {"--pal-compatible", "--out", file})), log);
  REQUIRE_THAT(log.str(), ContainsSubstring("total patterns: 12838"));
  REQUIRE_THAT(log.str(), ContainsSubstring(
    "prices: as given (not rounded); OHLC order repaired on 0 bars (tolerance 0.00010000)"));

  const auto built = AstBuilder().buildSystem(s.result.allPatterns());
  const auto parsed = palsearch_test::parsePalFile(file);
  REQUIRE(built->getNumPatterns() == 12838);
  REQUIRE(parsed->getNumPatterns() == built->getNumPatterns());
  REQUIRE(parsed->getNumLongPatterns() == built->getNumLongPatterns());
  REQUIRE(parsed->getNumShortPatterns() == built->getNumShortPatterns());

  std::size_t differences = 0;
  std::string first;
  auto b = built->allPatternsBegin();
  for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p, ++b)
    {
      const std::string d = palsearch_test::astDifference(**p, **b);
      if (!d.empty() && differences++ == 0)
        first = d;
    }
  INFO("first difference: " << first);
  REQUIRE(differences == 0);

  // The pattern hashes (which include target and stop) agree as a whole: the system's long and
  // short maps are keyed by them.
  auto keys = [](auto begin, auto end) {
    std::vector<unsigned long long> k;
    for (auto it = begin; it != end; ++it)
      k.push_back(it->first);
    std::sort(k.begin(), k.end());
    return k;
  };
  REQUIRE(keys(built->patternLongsBegin(), built->patternLongsEnd()) ==
          keys(parsed->patternLongsBegin(), parsed->patternLongsEnd()));
  REQUIRE(keys(built->patternShortsBegin(), built->patternShortsEnd()) ==
          keys(parsed->patternShortsBegin(), parsed->patternShortsEnd()));
  std::filesystem::remove_all(dir);
}

TEST_CASE("palsearch on intraday source data with an in-sample period", "[cli]")
{
  // dataset/SSO_Hourly.txt: TradeStation hourly bars from 2012-04-02 09:00.
  const auto dir = scratchDir("intraday");
  const auto file = (dir / "SSO.txt").string();
  std::ostringstream log;
  const SearchSummary s = runSearchCommand(parseSearchCommandLine({
    "--data", kDatasetDir + "/SSO_Hourly.txt", "--format", "tradestation", "--timeframe", "Intraday",
    "--from", "20120402", "--to", "20120420T120000", "--catalog", kCatalogFile, "--modes", "Close",
    "--long", "0.5,0.5", "--long-min-profitability", "50", "--min-trades", "3",
    "--max-consecutive-losers", "100", "--max-delay", "1", "--single-threaded", "--out", file}), log);

  REQUIRE(s.config.sourceFile == "SSO_Hourly.txt");
  REQUIRE(s.firstBar == "20120402T090000");
  REQUIRE(s.lastBar <= "20120420T120000");
  REQUIRE(s.numBars > 50);
  REQUIRE(s.result.longResult->patterns.size() > 0);

  // Index Dates carry the bar time and lie inside the period; the export parses.
  const auto parsed = palsearch_test::parsePalFile(file);
  REQUIRE(parsed->getNumPatterns() == s.result.longResult->patterns.size());
  for (const auto& p : s.result.longResult->patterns)
    {
      REQUIRE(p.indexDate.isIntraday());
      REQUIRE(p.indexDate.toString() >= s.firstBar);
      REQUIRE(p.indexDate.toString() <= s.lastBar);
    }
  std::filesystem::remove_all(dir);
}

TEST_CASE("loadPrices restricts the bars to the in-sample period", "[cli][fixture]")
{
  DataSource source;
  source.path = kFixtureDir + "/DIA_IS.txt";
  REQUIRE(loadPrices(source).size() == 4303);

  source.first = boost::posix_time::ptime(boost::gregorian::date(2016, 1, 1));
  source.last = boost::posix_time::ptime(boost::gregorian::date(2016, 12, 31), boost::posix_time::hours(23));
  const PriceMatrix y2016 = loadPrices(source);
  REQUIRE(y2016.size() == 252);
  REQUIRE(y2016.timestamp(0).date() == boost::gregorian::date(2016, 1, 4));
  REQUIRE(y2016.timestamp(y2016.size() - 1).date() == boost::gregorian::date(2016, 12, 30));

  source.first = boost::posix_time::ptime(boost::gregorian::date(2030, 1, 1));
  source.last.reset();
  REQUIRE_THROWS_WITH(loadPrices(source), ContainsSubstring("no bars"));

  source.path = kFixtureDir + "/missing.txt";
  REQUIRE_THROWS_WITH(loadPrices(source), ContainsSubstring("does not exist"));
}

TEST_CASE("Prices are loaded as given: --symbol does not round them", "[cli]")
{
  // DESIGN.md 5.11. SPY is an equity in SecurityAttributes; before December 2026 --symbol SPY
  // rounded these prices to 1/16 (before 2001-04-09) or cents.
  const auto dir = scratchDir("as_given");
  const auto file = (dir / "SPY_IS.txt").string();
  std::ofstream(file) << "20000103,147.8119202,147.8119202,143.4498596,145.0077362\n"
                         "20210104,371.7836914,371.9300842,361.4935303,364.3829346\n";
  DataSource source;
  source.path = file;
  source.symbol = "SPY";
  const LoadedPrices loaded = loadPricesAsGiven(source);
  REQUIRE(loaded.repairedBars == 0);
  REQUIRE(loaded.repairTolerance == num::DefaultNumber("0.0001"));
  REQUIRE(loaded.prices.open(0) == 147.8119202);
  REQUIRE(loaded.prices.low(0) == 143.4498596);
  REQUIRE(loaded.prices.close(1) == 364.3829346);
  std::filesystem::remove_all(dir);
}

TEST_CASE("Loading as given repairs EWZ's out-of-order bars and reports them", "[cli]")
{
  // dataset/EWZ_ohlc_repair.txt: the 261 bars of EWZ's WealthData file whose OHLC order adjustment
  // residue breaks (libs/timeseries OhlcRepairTest); 260 need repair at 8 decimals.
  DataSource source;
  source.path = kDatasetDir + "/EWZ_ohlc_repair.txt";
  source.format = mkc_timeseries::CsvFileFormatType::WEALTH_LAB;
  const LoadedPrices loaded = loadPricesAsGiven(source);
  REQUIRE(loaded.prices.size() == 261);
  REQUIRE(loaded.repairedBars == 260);
  for (std::size_t i = 0; i < loaded.prices.size(); ++i)
    {
      REQUIRE(loaded.prices.high(i) >= std::max(loaded.prices.open(i), loaded.prices.close(i)));
      REQUIRE(loaded.prices.low(i) <= std::min(loaded.prices.open(i), loaded.prices.close(i)));
    }

  // A bar broken by a tick is still an error.
  const auto dir = scratchDir("one_tick");
  const auto file = (dir / "SPY_IS.txt").string();
  std::ofstream(file) << "20240102,100.00,101.00,100.01,100.00\n";
  source.path = file;
  source.format = mkc_timeseries::CsvFileFormatType::PAL;
  REQUIRE_THROWS(loadPricesAsGiven(source));
  std::filesystem::remove_all(dir);
}
