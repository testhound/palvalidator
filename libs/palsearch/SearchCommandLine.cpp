// SearchCommandLine.cpp

#include "SearchCommandLine.h"
#include "ExitPriceRounding.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>

#include <boost/filesystem.hpp>
#include <rapidjson/document.h>

#include "AcceptanceFilter.h"
#include "DecimalConstants.h"
#include "ProfitabilityThreshold.h"
#include "SettingsFile.h"
#include "SetupPipeline.h"
#include "DirectoryManager.h"
#include "IndexDate.h"
#include "ParallelExecutors.h"
#include "PalExportFormat.h"
#include "PalExportWriter.h"
#include "PatternSearchEngine.h"
#include "TemplateCatalog.h"
#include "TimeFrameUtility.h"

namespace mkc_palsearch
{
  namespace
  {
    using boost::posix_time::ptime;

    std::uint32_t parseCount(const std::string& option, const std::string& text, std::uint32_t max)
    {
      std::size_t used = 0;
      unsigned long v = 0;
      try
        {
          v = std::stoul(text, &used);
        }
      catch (const std::exception&)
        {
          used = 0;
        }
      if (used != text.size() || text.empty() || text[0] == '-' || v > max)
        throw CommandLineError(option + ": expected a whole number from 0 to " + std::to_string(max) +
                               ", got '" + text + "'");
      return static_cast<std::uint32_t>(v);
    }

    double parseReal(const std::string& option, const std::string& text)
    {
      std::size_t used = 0;
      double v = 0;
      try
        {
          v = std::stod(text, &used);
        }
      catch (const std::exception&)
        {
          used = 0;
        }
      if (used != text.size() || text.empty())
        throw CommandLineError(option + ": expected a number, got '" + text + "'");
      return v;
    }

    /// A positive percentage, kept exactly as written (it is printed in the export).
    num::DefaultNumber parsePercent(const std::string& option, const std::string& text)
    {
      const double v = parseReal(option, text);
      if (!(v > 0.0))
        throw CommandLineError(option + ": the target and stop must be positive, got '" + text + "'");
      try
        {
          return num::DefaultNumber(text);
        }
      catch (const std::exception&)
        {
          throw CommandLineError(option + ": cannot read '" + text + "' as a percentage");
        }
    }

    /// "T,S": the base target and stop of one side.
    SideParameters parseSide(const std::string& option, const std::string& text)
    {
      const auto comma = text.find(',');
      if (comma == std::string::npos || text.find(',', comma + 1) != std::string::npos)
        throw CommandLineError(option + ": expected TARGET,STOP (percent), got '" + text + "'");
      SideParameters p;
      p.targetPercent = parsePercent(option, text.substr(0, comma));
      p.stopPercent = parsePercent(option, text.substr(comma + 1));
      p.minProfitabilityPercent =
        profitabilityThreshold(num::to_double(p.targetPercent), num::to_double(p.stopPercent));
      return p;
    }

    /// YYYYMMDD (the whole day) or YYYYMMDDTHHMMSS (that instant).
    ptime parseTime(const std::string& option, const std::string& text, bool endOfDay)
    {
      try
        {
          if (text.size() == 8 && std::all_of(text.begin(), text.end(), ::isdigit))
            {
              const auto d = boost::gregorian::from_undelimited_string(text);
              return endOfDay ? ptime(d + boost::gregorian::days(1)) - boost::posix_time::microseconds(1)
                              : ptime(d);
            }
          if (text.size() == 15 && text[8] == 'T')
            return boost::posix_time::from_iso_string(text);
        }
      catch (const std::exception&)
        {
        }
      throw CommandLineError(option + ": expected YYYYMMDD or YYYYMMDDTHHMMSS, got '" + text + "'");
    }

    std::string timeText(const ptime& t, bool intraday)
    {
      return intraday ? IndexDate::fromTimestamp(t).toString() : IndexDate::fromDate(t.date()).toString();
    }

    void writeExport(const std::string& path, const std::vector<DiscoveredPattern>& patterns)
    {
      if (!path.empty())
        PalExportWriter::writeFile(path, patterns);
    }

    using mkc_palsetup::Num;

    /// The palsetup configuration a --setup run asks the library for.
    mkc_palsetup::SetupConfiguration setupConfiguration(const SearchCommand& command, std::ostream& log)
    {
      const SetupSource& setup = *command.setup;
      const std::string symbol = command.data.symbol.value_or(mkc_palsetup::defaultTickerForFile(command.data.path));
      std::optional<Num> tick = mkc_palsetup::securityTickFor(symbol);
      if (!tick)
        {
          tick = mkc_timeseries::DecimalConstants<Num>::EquityTick;
          log << "[Warning] Security '" << symbol << "' not found in SecurityAttributes. Using default EquityTick: "
              << *tick << std::endl;
        }
      const bool intraday = command.data.timeFrame == mkc_timeseries::TimeFrame::INTRADAY;
      mkc_palsetup::SetupConfiguration config(symbol, intraday ? "Intraday" : "Daily", command.data.timeFrame,
                                              static_cast<int>(command.data.format), command.data.path, *tick,
                                              setup.intradayMinutes, false, "",
                                              setup.split.inSamplePercent, setup.split.outOfSamplePercent,
                                              setup.split.reservedPercent, setup.holdingPeriod, false);
      config.setSplitSpecification(setup.split);
      return config;
    }

    /// The side palsetup's .TRS file of this multiple holds (same products as palsetup writes).
    SideParameters setupSide(const Num& baseTarget, const Num& stop, const std::string& multiple)
    {
      using mkc_timeseries::DecimalConstants;
      const Num target = multiple == "0.5" ? baseTarget * DecimalConstants<Num>::createDecimal("0.5")
                       : multiple == "2.0" ? baseTarget * DecimalConstants<Num>::DecimalTwo
                                           : baseTarget;
      SideParameters p;
      p.targetPercent = target;
      p.stopPercent = stop;
      p.minProfitabilityPercent = num::to_double(mkc_palsetup::profitabilityThreshold(target, stop));
      return p;
    }

    /// The "search" section of the settings file.
    rapidjson::Document searchSettings(const SearchCommand& command, const SearchConfiguration& config,
                                       const std::string& irFile, const SearchSummary& summary)
    {
      rapidjson::Document d;
      d.SetObject();
      auto& alloc = d.GetAllocator();
      auto str = [&](const std::string& v) { return rapidjson::Value(v.c_str(), alloc); };
      const SetupSource& setup = *command.setup;

      rapidjson::Value catalog(rapidjson::kObjectType);
      catalog.AddMember("file", str(summary.catalogFile), alloc);
      catalog.AddMember("source", str(summary.catalogSource), alloc);
      catalog.AddMember("contentHashFnv1a64", str(summary.catalogHash), alloc);
      d.AddMember("catalog", catalog, alloc);

      rapidjson::Value sides(rapidjson::kArrayType);
      if (setup.searchLong) sides.PushBack(str("long"), alloc);
      if (setup.searchShort) sides.PushBack(str("short"), alloc);
      d.AddMember("sides", sides, alloc);
      d.AddMember("targetMultiple", str(setup.targetMultiple), alloc);
      d.AddMember("fileNameInExport", str(config.sourceFile), alloc);
      d.AddMember("candidateWindowBars", config.candidateWindowBars, alloc);
      d.AddMember("maxDelay", config.maxDelay, alloc);
      d.AddMember("delayBlockingRule", str(mkc_palsearch::delayBlockingRuleName(config.delayBlockingRule)), alloc);
      d.AddMember("exitPrices", str(config.exitTickSymbol ? "tick" : "unrounded"), alloc);
      if (config.exitTickSymbol)
        d.AddMember("exitTickSymbol", str(*config.exitTickSymbol), alloc);
      d.AddMember("minTrades", config.minTrades, alloc);
      d.AddMember("maxConsecutiveLosers", config.maxConsecutiveLosers, alloc);
      d.AddMember("minProfitFactor", config.minProfitFactor, alloc);
      rapidjson::Value modes(rapidjson::kArrayType);
      for (SearchMode m : config.searchModes)
        modes.PushBack(str(searchModeName(m)), alloc);
      d.AddMember("searchModes", modes, alloc);
      d.AddMember("ties", str("skipped"), alloc);
      d.AddMember("delayPolicy", str("PAL-compatible"), alloc);

      rapidjson::Value outputs(rapidjson::kObjectType);
      outputs.AddMember("out", str(command.outFile), alloc);
      outputs.AddMember("outLong", str(command.outLongFile), alloc);
      outputs.AddMember("outShort", str(command.outShortFile), alloc);
      outputs.AddMember("summary", str(summary.summaryFile), alloc);
      outputs.AddMember("irFile", str(irFile), alloc);
      d.AddMember("outputs", outputs, alloc);
      return d;
    }
  } // namespace

  std::string searchUsage()
  {
    return
      "Usage: palsearch --data FILE [--catalog FILE] (--long T,S | --short T,S | both) [options]\n"
      "       palsearch --setup --data FILE [--catalog FILE] [split and setup options] [options]\n"
      "\n"
      "Searches in-sample data for PAL price-action patterns (DESIGN.md) and writes them in PAL's\n"
      "export format, which palvalidator reads. palsearch never prompts.\n"
      "\n"
      "Data:\n"
      "  --data FILE               in-sample data, e.g. palsetup's <SYM>_IS.txt\n"
      "  --format NAME             pal (default), tradestation, csi, csi-extended, pinnacle, wealth-lab\n"
      "  --timeframe NAME          Daily (default) or Intraday. palsetup's intraday <SYM>_IS.txt numbers\n"
      "                            its bars instead of giving times; for real intraday Index Dates read\n"
      "                            the source data and give the in-sample period with --from/--to\n"
      "  --from WHEN, --to WHEN    in-sample period, inclusive: YYYYMMDD or YYYYMMDDTHHMMSS\n"
      "  --symbol SYM              the security, for its attributes only: the tick of --exit-prices\n"
      "                            tick and of the OHLC repair (default: the file name's leading\n"
      "                            letters; an unknown symbol uses the 0.01 equity tick). Prices are\n"
      "                            always used as given; a bar whose OHLC order is broken by less than\n"
      "                            a hundredth of the tick is repaired (high and low widened)\n"
      "  --name NAME               the File: name in the export (default: the data file's name)\n"
      "\n"
      "Setup (--setup: do what palsetup does, from the whole data file, through libs/palsetup):\n"
      "  --setup                   compute the in-sample period, target, stop and threshold from --data\n"
      "                            (prices as given, clean start, split, bootstrap); not with\n"
      "                            --long/--short, their minimum profitability, --from or --to\n"
      "  --symbol SYM              with --setup: as above, and the setup's symbol\n"
      "  --intraday-minutes N      bar length; required for intraday data\n"
      "  --split IS,OOS,RES        percentage split of the bars after the clean start (default 60,40,0)\n"
      "  --is-end D                split by date: in-sample ends at the last bar on or before D\n"
      "  --oos-end D               out-of-sample ends at the last bar on or before D; the rest is reserved\n"
      "  --reserve P               date split without --oos-end: reserve P% at the end (default 0)\n"
      "  --is-start D              in-sample starts at the first bar on or after D (default: clean start)\n"
      "                            D is YYYYMMDD (a whole day) or, intraday, YYYYMMDDTHHMMSS\n"
      "  --min-is-bars N, --min-oos-bars N  warn below N bars (default 1000, 250)\n"
      "  --holding-period N        ROC period of the target/stop bootstrap (default 1)\n"
      "  --side long|short|both    sides to search (default both)\n"
      "  --target-multiple M       0.5, 1.0 (default) or 2.0 x the base target, as palsetup's .TRS files\n"
      "  --output-dir DIR          where to write palsetup's <SYM>_Validation/... tree (default .):\n"
      "                            the validation files palsetup writes (config CSV, <SYM>_ALL.txt,\n"
      "                            out-of-sample, reserved, details, settings) and the export of the\n"
      "                            searched sides as <SYM>_IR.txt in the target multiple's Risk_Reward_*\n"
      "                            directory, ready for palvalidator. The run summary goes in DIR too:\n"
      "                            a relative --summary is under DIR; without --summary it is printed\n"
      "                            and also written to DIR/<SYM>_search_summary.txt\n"
      "  --settings FILE           settings file (default <SYM>_settings.json in Validation_Files)\n"
      "\n"
      "Sides (at least one, without --setup), from palsetup:\n"
      "  --long T,S                long base profit target and stop, percent\n"
      "  --short T,S               short base profit target and stop, percent\n"
      "  --long-min-profitability P, --short-min-profitability P\n"
      "                            minimum win %, as palsetup prints it\n"
      "                            (default: 100*2/(2 + T/S), computed from T and S)\n"
      "\n"
      "Search:\n"
      "  --catalog FILE            template catalog (default: PALSEARCH_CATALOG, else the installed\n"
      "                            <prefix>/share/palvalidator/pal_template_catalog.json, else the\n"
      "                            copy next to the palsearch executable)\n"
      "  --window N                candidate window in bars; 0 = the entire in-sample history\n"
      "                            (default 0)\n"
      "  --pal-compatible          PAL's settings: --window 500, --delay-blocking PalFormationBar,\n"
      "                            --exit-prices unrounded (the exit rules are PAL's by default)\n"
      "                            (PAL's tie handling is not yet implemented; ties are skipped)\n"
      "  --max-delay N             delays 0..N (default 5; 0 = no delay; at most 25)\n"
      "  --exit-prices MODE        tick: round each trade's target and stop to the security's\n"
      "                            tick exactly as the backtester does (default; the symbol is\n"
      "                            --symbol or the file name's leading letters); unrounded:\n"
      "                            PAL's prices (default with --pal-compatible)\n"
      "  --delay-blocking RULE     when a delayed signal may be taken after the previous exit:\n"
      "                            SignalBar (flat on the signal bar, as the backtester and the\n"
      "                            generated code trade it; default) or PalFormationBar (PAL's\n"
      "                            rule: the pattern's formation bar is on or after the exit bar)\n"
      "  --same-day-exits yes|no   stop and target active on the entry bar (default yes, as PAL;\n"
      "                            palvalidator asks for its own exit rules at validation time)\n"
      "  --max-hold N              maximum holding period in bars, both sides: a trade still open\n"
      "                            N bars after its entry bar exits at the next open (default 0 =\n"
      "                            none, as PAL)\n"
      "  --max-hold-long N, --max-hold-short N  the same for one side\n"
      "  --min-trades N            default 9\n"
      "  --max-consecutive-losers N  default 4\n"
      "  --min-profit-factor X     default 0 = off\n"
      "  --modes LIST              comma-separated: Close,HighLow,Mixed,OpenClose (default all)\n"
      "  --single-threaded         run on one thread (default: all hardware threads)\n"
      "\n"
      "Output:\n"
      "  --out FILE                export with both sides, long first\n"
      "  --out-long FILE, --out-short FILE  one side per file\n"
      "  --summary FILE            run summary (default: standard output). A relative FILE is under\n"
      "                            --output-dir when that is given; the settings file and the\n"
      "                            summary's header record the path\n"
      "  --help\n";
  }

  SearchCommand parseSearchCommandLine(const std::vector<std::string>& args)
  {
    SearchCommand c;
    std::optional<double> longMin, shortMin;
    std::optional<std::uint32_t> window;
    std::optional<mkc_palsearch::DelayBlockingRule> delayBlocking;
    std::optional<std::string> exitPrices;   // "tick" or "unrounded"
    std::optional<bool> sameDayExits;
    std::optional<std::uint32_t> maxHoldLong, maxHoldShort;
    bool palCompatible = false;
    std::string name;

    // --setup and the options that need it
    bool setupMode = false;
    SetupSource setup;
    std::vector<std::string> setupOptions;   // given, for "needs --setup"
    bool percentSplitGiven = false, reserveGiven = false;
    auto bound = [](const std::string& option, const std::string& text) {
      try
        {
          return mkc_palsetup::parseSplitBound(text, option);
        }
      catch (const std::invalid_argument& e)
        {
          throw CommandLineError(e.what());
        }
    };

    for (std::size_t i = 0; i < args.size(); ++i)
      {
        const std::string& a = args[i];
        if (a == "--help" || a == "-h")
          {
            c.help = true;
            return c;
          }
        if (a == "--pal-compatible")
          {
            palCompatible = true;
            continue;
          }
        if (a == "--single-threaded")
          {
            c.singleThreaded = true;
            continue;
          }
        if (a == "--setup")
          {
            setupMode = true;
            continue;
          }
        if (a.rfind("--", 0) != 0)
          throw CommandLineError("unexpected argument '" + a + "'");
        if (i + 1 >= args.size())
          throw CommandLineError(a + ": missing value");
        const std::string& v = args[++i];

        if (a == "--data")
          c.data.path = v;
        else if (a == "--format")
          {
            try
              {
                c.data.format = mkc_timeseries::csvFileFormatFromString(v);
              }
            catch (const std::exception& e)
              {
                throw CommandLineError(std::string("--format: ") + e.what());
              }
          }
        else if (a == "--timeframe")
          {
            try
              {
                c.data.timeFrame = mkc_timeseries::getTimeFrameFromString(v);
              }
            catch (const std::exception&)
              {
                throw CommandLineError("--timeframe: expected Daily or Intraday, got '" + v + "'");
              }
            if (c.data.timeFrame != mkc_timeseries::TimeFrame::DAILY &&
                c.data.timeFrame != mkc_timeseries::TimeFrame::INTRADAY)
              throw CommandLineError("--timeframe: expected Daily or Intraday, got '" + v + "'");
          }
        else if (a == "--from")
          c.data.first = parseTime(a, v, false);
        else if (a == "--to")
          c.data.last = parseTime(a, v, true);
        else if (a == "--symbol")
          c.data.symbol = v;
        else if (a == "--name")
          name = v;
        else if (a == "--catalog")
          c.catalogFile = v;
        else if (a == "--long")
          c.config.longSide = parseSide(a, v);
        else if (a == "--short")
          c.config.shortSide = parseSide(a, v);
        else if (a == "--long-min-profitability")
          longMin = parseReal(a, v);
        else if (a == "--short-min-profitability")
          shortMin = parseReal(a, v);
        else if (a == "--window")
          window = parseCount(a, v, 100000000);
        else if (a == "--max-delay")
          c.config.maxDelay = parseCount(a, v, 25);
        else if (a == "--exit-prices")
          {
            if (v != "tick" && v != "unrounded")
              throw CommandLineError("--exit-prices: expected tick or unrounded, got '" + v + "'");
            exitPrices = v;
          }
        else if (a == "--delay-blocking")
          {
            try
              {
                delayBlocking = mkc_palsearch::parseDelayBlockingRule(v);
              }
            catch (const std::invalid_argument& e)
              {
                throw CommandLineError("--delay-blocking: " + std::string(e.what()));
              }
          }
        else if (a == "--same-day-exits")
          {
            if (v != "yes" && v != "no")
              throw CommandLineError("--same-day-exits: expected yes or no, got '" + v + "'");
            sameDayExits = (v == "yes");
          }
        else if (a == "--max-hold")
          maxHoldLong = maxHoldShort = parseCount(a, v, 100000);
        else if (a == "--max-hold-long")
          maxHoldLong = parseCount(a, v, 100000);
        else if (a == "--max-hold-short")
          maxHoldShort = parseCount(a, v, 100000);
        else if (a == "--min-trades")
          c.config.minTrades = parseCount(a, v, 1000000);
        else if (a == "--max-consecutive-losers")
          c.config.maxConsecutiveLosers = parseCount(a, v, 1000000);
        else if (a == "--min-profit-factor")
          {
            c.config.minProfitFactor = parseReal(a, v);
            if (c.config.minProfitFactor < 0)
              throw CommandLineError("--min-profit-factor: must not be negative");
          }
        else if (a == "--modes")
          {
            c.config.searchModes.clear();
            std::stringstream ss(v);
            std::string m;
            while (std::getline(ss, m, ','))
              {
                try
                  {
                    c.config.searchModes.insert(searchModeFromName(m));
                  }
                catch (const std::exception&)
                  {
                    throw CommandLineError("--modes: unknown search mode '" + m +
                                           "' (Close, HighLow, Mixed, OpenClose)");
                  }
              }
            if (c.config.searchModes.empty())
              throw CommandLineError("--modes: no search mode given");
          }
        else if (a == "--out")
          c.outFile = v;
        else if (a == "--out-long")
          c.outLongFile = v;
        else if (a == "--out-short")
          c.outShortFile = v;
        else if (a == "--summary")
          c.summaryFile = v;
        else if (a == "--split")
          {
            std::vector<double> p;
            std::stringstream ss(v);
            std::string part;
            while (std::getline(ss, part, ','))
              p.push_back(parseReal(a, part));
            if (p.size() != 3)
              throw CommandLineError("--split: expected IS,OOS,RES percentages, got '" + v + "'");
            setup.split.inSamplePercent = p[0];
            setup.split.outOfSamplePercent = p[1];
            setup.split.reservedPercent = p[2];
            percentSplitGiven = true;
            setupOptions.push_back(a);
          }
        else if (a == "--is-start" || a == "--is-end" || a == "--oos-end")
          {
            auto& target = a == "--is-start" ? setup.split.inSampleStart
                         : a == "--is-end"   ? setup.split.inSampleEnd : setup.split.outOfSampleEnd;
            target = bound(a, v);
            setupOptions.push_back(a);
          }
        else if (a == "--reserve")
          {
            setup.split.reservedPercent = parseReal(a, v);
            reserveGiven = true;
            setupOptions.push_back(a);
          }
        else if (a == "--min-is-bars")
          {
            setup.split.minInSampleBars = parseCount(a, v, 100000000);
            setupOptions.push_back(a);
          }
        else if (a == "--min-oos-bars")
          {
            setup.split.minOutOfSampleBars = parseCount(a, v, 100000000);
            setupOptions.push_back(a);
          }
        else if (a == "--holding-period")
          {
            setup.holdingPeriod = static_cast<int>(parseCount(a, v, 1000));
            if (setup.holdingPeriod < 1)
              throw CommandLineError("--holding-period: must be at least 1");
            setupOptions.push_back(a);
          }
        else if (a == "--intraday-minutes")
          {
            setup.intradayMinutes = static_cast<int>(parseCount(a, v, 1440));
            if (setup.intradayMinutes < 1)
              throw CommandLineError("--intraday-minutes: expected 1 to 1440");
            setupOptions.push_back(a);
          }
        else if (a == "--side")
          {
            if (v != "long" && v != "short" && v != "both")
              throw CommandLineError("--side: expected long, short or both, got '" + v + "'");
            setup.searchLong = v != "short";
            setup.searchShort = v != "long";
            setupOptions.push_back(a);
          }
        else if (a == "--target-multiple")
          {
            if (v == "0.5")
              setup.targetMultiple = "0.5";
            else if (v == "1" || v == "1.0")
              setup.targetMultiple = "1.0";
            else if (v == "2" || v == "2.0")
              setup.targetMultiple = "2.0";
            else
              throw CommandLineError("--target-multiple: expected 0.5, 1.0 or 2.0, got '" + v + "'");
            setupOptions.push_back(a);
          }
        else if (a == "--settings")
          {
            setup.settingsFile = v;
            setupOptions.push_back(a);
          }
        else if (a == "--output-dir")
          {
            setup.outputDir = v;
            setup.outputDirGiven = true;
            setupOptions.push_back(a);
          }
        else
          throw CommandLineError("unknown option '" + a + "'");
      }

    if (c.data.path.empty())
      throw CommandLineError("--data is required");
    if (!setupMode && !setupOptions.empty())
      throw CommandLineError(setupOptions.front() + " needs --setup");
    if (setupMode)
      {
        if (c.config.longSide || c.config.shortSide || longMin || shortMin)
          throw CommandLineError("--setup computes the target, stop and threshold; do not give --long, --short "
                                 "or a minimum profitability");
        if (c.data.first || c.data.last)
          throw CommandLineError("--setup takes the in-sample period from the split; give --is-start/--is-end "
                                 "instead of --from/--to");
        if (percentSplitGiven && setup.split.byDate())
          throw CommandLineError("--split is a percentage split; with --is-end give --oos-end or --reserve instead");
        if (reserveGiven && !setup.split.byDate())
          throw CommandLineError("--reserve is for a date split (--is-end); for a percentage split give "
                                 "--split IS,OOS,RES");
        try
          {
            setup.split.validate();
          }
        catch (const std::invalid_argument& e)
          {
            throw CommandLineError(e.what());
          }
        if (c.data.timeFrame == mkc_timeseries::TimeFrame::INTRADAY && setup.intradayMinutes == 0)
          throw CommandLineError("--intraday-minutes is required with --setup on intraday data");
        if (!c.outLongFile.empty() && !setup.searchLong)
          throw CommandLineError("--out-long needs the long side (--side long or both)");
        if (!c.outShortFile.empty() && !setup.searchShort)
          throw CommandLineError("--out-short needs the short side (--side short or both)");
        // A relative --summary goes under --output-dir; an absolute one is used as given.
        if (setup.outputDirGiven && !c.summaryFile.empty() && std::filesystem::path(c.summaryFile).is_relative())
          c.summaryFile = (std::filesystem::path(setup.outputDir) / c.summaryFile).string();
        c.setup = setup;
      }
    else if (!c.config.longSide && !c.config.shortSide)
      throw CommandLineError("give --long T,S, --short T,S or both (or --setup)");
    if (longMin && !c.config.longSide)
      throw CommandLineError("--long-min-profitability needs --long");
    if (shortMin && !c.config.shortSide)
      throw CommandLineError("--short-min-profitability needs --short");
    for (const auto& [m, side] : {std::make_pair(longMin, &c.config.longSide),
                                  std::make_pair(shortMin, &c.config.shortSide)})
      {
        if (m)
          {
            if (!(*m > 0 && *m < 100))
              throw CommandLineError("minimum profitability must be between 0 and 100 percent");
            (*side)->minProfitabilityPercent = *m;
          }
      }
    if (c.data.first && c.data.last && *c.data.last < *c.data.first)
      throw CommandLineError("--to is before --from");
    if (c.data.timeFrame == mkc_timeseries::TimeFrame::INTRADAY &&
        c.data.format == mkc_timeseries::CsvFileFormatType::PAL)
      throw CommandLineError("--format pal is daily only; for intraday data read the source file "
                             "(e.g. --format tradestation --timeframe Intraday --from ... --to ...)");
    if (!c.outFile.empty() && (c.outFile == c.outLongFile || c.outFile == c.outShortFile))
      throw CommandLineError("--out names the same file as --out-long or --out-short");
    if (!setupMode && !c.outLongFile.empty() && !c.config.longSide)
      throw CommandLineError("--out-long needs --long");
    if (!setupMode && !c.outShortFile.empty() && !c.config.shortSide)
      throw CommandLineError("--out-short needs --short");

    c.config.candidateWindowBars = window ? *window : (palCompatible ? 500 : 0);
    c.config.delayBlockingRule =
      delayBlocking ? *delayBlocking
                    : (palCompatible ? mkc_palsearch::DelayBlockingRule::PalFormationBar
                                     : mkc_palsearch::defaultDelayBlockingRule);
    // The search's exit rules default to PAL's (same-day exits, no holding period), with or without
    // --pal-compatible: the validation exit rules are chosen at validation time (DESIGN.md 8.6).
    c.config.sameDayExits = sameDayExits.value_or(true);
    c.config.maxHoldingPeriodLong = maxHoldLong.value_or(0);
    c.config.maxHoldingPeriodShort = maxHoldShort.value_or(0);
    if (exitPrices.value_or(palCompatible ? "unrounded" : "tick") == "tick")
      {
        const std::string symbol =
          c.data.symbol.value_or(mkc_palsetup::defaultTickerForFile(c.data.path));
        try
          {
            ExitPriceRounding check(symbol);
          }
        catch (const std::invalid_argument&)
          {
            throw CommandLineError("targets and stops are rounded to the security's tick, as the "
                                   "backtester does, but '" + symbol + "' has no security attributes; "
                                   "give --symbol, or --exit-prices unrounded");
          }
        c.config.exitTickSymbol = symbol;
      }
    c.config.sourceFile = name.empty() ? boost::filesystem::path(c.data.path).filename().string() : name;
    if (!pal_export::isParsableFileName(c.config.sourceFile))
      throw CommandLineError("the File: name '" + c.config.sourceFile +
                             "' contains white space; give another with --name");
    return c;
  }

  LoadedPrices loadPricesAsGiven(const DataSource& source)
  {
    using namespace mkc_timeseries;
    if (!boost::filesystem::exists(source.path))
      throw std::runtime_error("data file " + source.path + " does not exist");

    // The security's tick sets only the OHLC repair tolerance; prices are not rounded.
    const std::string symbol = source.symbol.value_or(mkc_palsetup::defaultTickerForFile(source.path));
    const num::DefaultNumber tick =
      mkc_palsetup::securityTickFor(symbol).value_or(DecimalConstants<num::DefaultNumber>::EquityTick);
    const num::DefaultNumber tolerance = ohlcRepairTolerance(tick);
    const LoadedOhlcTimeSeries<num::DefaultNumber> loaded =
      loadOhlcTimeSeriesAsGiven<num::DefaultNumber>(source.format, source.path, source.timeFrame,
                                                    TradingVolume::SHARES, tick, tolerance);

    PriceMatrix prices = PriceMatrix::fromTimeSeries(*loaded.series);
    if (source.first || source.last)
      prices = prices.between(source.first.value_or(boost::posix_time::ptime(boost::posix_time::min_date_time)),
                              source.last.value_or(boost::posix_time::ptime(boost::posix_time::max_date_time)));
    if (prices.size() == 0)
      throw std::runtime_error("no bars in " + source.path + (source.first || source.last ? " in the period given" : ""));
    return LoadedPrices{std::move(prices), loaded.repairedBars, tolerance};
  }

  PriceMatrix loadPrices(const DataSource& source)
  {
    return loadPricesAsGiven(source).prices;
  }

  mkc_palsetup::LocatedResource locateCatalog(const SearchCommand& command)
  {
    mkc_palsetup::ResourceRequest request;
    request.what = "template catalog";
    request.optionName = "--catalog";
    if (!command.catalogFile.empty())
      request.optionValue = command.catalogFile;
    request.environmentVariable = kCatalogEnvironmentVariable;
    if (!command.executableDir.empty())
      {
        const std::filesystem::path dir(command.executableDir);
        request.places = {{"installed", mkc_palsetup::installedDataDirectory(dir) / "pal_template_catalog.json"},
                          {"next to the executable", dir / "pal_template_catalog.json"}};
      }
    const auto search = mkc_palsetup::locateResource(request);
    if (!search.found)
      throw std::runtime_error("no template catalog found; looked at: " + search.lookedText() +
                               ". Give --catalog FILE or set " + kCatalogEnvironmentVariable + ".");
    return *search.found;
  }

  SearchSummary runSearchCommand(const SearchCommand& command, std::ostream& log)
  {
    // The catalog first: a missing catalog is reported before the (possibly long) setup.
    const mkc_palsetup::LocatedResource catalogFile = locateCatalog(command);

    SearchConfiguration config = command.config;
    std::vector<std::string> setupLines;
    std::optional<mkc_palsetup::PreparedSetup> prepared;
    std::optional<mkc_palsetup::CombinedStatisticsResults> stats;

    std::string pricesLine;
    auto describePrices = [](std::size_t repaired, const num::DefaultNumber& tolerance) {
      std::ostringstream line;
      line << "prices: as given (not rounded); OHLC order repaired on " << repaired
           << " bars (tolerance " << tolerance << ")";
      return line.str();
    };
    auto inSamplePrices = [&]() -> PriceMatrix {
      if (!command.setup)
        {
          LoadedPrices loaded = loadPricesAsGiven(command.data);
          pricesLine = describePrices(loaded.repairedBars, loaded.repairTolerance);
          return std::move(loaded.prices);
        }

      // --setup: palsetup's computation through the library, then search the in-sample bars.
      const SetupSource& setup = *command.setup;
      prepared = mkc_palsetup::prepareSetup(setupConfiguration(command, log), log);
      stats = mkc_palsetup::computeTargetsAndStops(*prepared);
      const auto& longStats = stats->getLongResults();
      const auto& shortStats = stats->getShortResults();
      if (setup.searchLong)
        config.longSide = setupSide(longStats.getProfitTargetValue(), longStats.getStopValue(), setup.targetMultiple);
      if (setup.searchShort)
        config.shortSide = setupSide(shortStats.getProfitTargetValue(), shortStats.getStopValue(), setup.targetMultiple);

      const auto& p = *prepared;
      pricesLine = describePrices(p.repairedBars, mkc_timeseries::ohlcRepairTolerance(p.config.getSecurityTick()));
      const bool intraday = p.dates.intraday;
      auto period = [&](const char* name, const mkc_palsetup::PeriodRange& r) {
        return std::string(name) + " " + (r.empty() ? std::string("none")
          : mkc_palsetup::formatSplitDate(r.first, intraday) + " to " +
            mkc_palsetup::formatSplitDate(r.last, intraday) + " (" + std::to_string(r.bars) + " bars)");
      };
      setupLines.push_back("setup: symbol " + p.config.getTickerSymbol() + ", clean start bar " +
                           std::to_string(p.plan.inSampleFirst) + ", ROC holding period " +
                           std::to_string(p.config.getHoldingPeriod()) + ", target multiple " + setup.targetMultiple);
      setupLines.push_back("split: " + mkc_palsetup::describeSplitMethod(p.config));
      setupLines.push_back(period("  in-sample:", p.dates.inSample));
      setupLines.push_back(period("  out-of-sample:", p.dates.outOfSample));
      setupLines.push_back(period("  reserved:", p.dates.reserved));
      for (const auto& warning : p.plan.warnings)
        {
          setupLines.push_back("warning: " + warning);
          if (!command.summaryFile.empty())
            log << "[Warning] " << warning << std::endl;
        }
      return PriceMatrix::fromTimeSeries(p.split.getInSample());
    };

    const PriceMatrix prices = inSamplePrices();
    const TemplateCatalog fullCatalog = TemplateCatalog::loadFromFile(catalogFile.file.string());
    const TemplateCatalog catalog = fullCatalog.restrictedTo(config.searchModes);

    // --setup: palsetup's tree (validation part); the IR file goes in the target multiple's directory.
    std::optional<mkc_palsetup::DirectoryPaths> paths;
    std::string settingsFile, irFile;
    if (prepared)
      {
        paths = mkc_palsetup::createOutputDirectories(*prepared, command.setup->outputDir, false);
        const std::string symbol = prepared->config.getTickerSymbol();
        settingsFile = command.setup->settingsFile.empty()
          ? (paths->getValDir() / (symbol + "_settings.json")).string() : command.setup->settingsFile;
        irFile = (paths->getValDir() /
                  mkc_palsetup::DirectoryManager::riskRewardDirectoryName(command.setup->targetMultiple) /
                  (symbol + "_IR.txt")).string();
        setupLines.push_back("validation files: " + paths->getValDir().string());
        setupLines.push_back("IR file: " + irFile);
        setupLines.push_back("settings file: " + settingsFile);
      }

    // The summary file: --summary (already resolved against --output-dir), else with --setup
    // --output-dir <outputDir>/<SYM>_search_summary.txt in addition to standard output.
    std::string summaryFile = command.summaryFile;
    if (summaryFile.empty() && prepared && command.setup->outputDirGiven)
      summaryFile = (std::filesystem::path(command.setup->outputDir) /
                     (prepared->config.getTickerSymbol() + "_search_summary.txt")).string();

    SearchSummary summary;
    summary.config = config;
    summary.setupLines = setupLines;
    summary.summaryFile = summaryFile;
    summary.dataFile = command.data.path;
    summary.pricesLine = pricesLine;
    summary.catalogFile = catalogFile.file.string();
    summary.catalogSource = catalogFile.source;
    summary.catalogHash = mkc_palsetup::fileContentHash(catalogFile.file);
    summary.catalogTemplates = fullCatalog.size();
    summary.numTemplates = catalog.size();
    summary.numBars = prices.size();
    summary.firstBar = timeText(prices.timestamp(0), prices.isIntraday());
    summary.lastBar = timeText(prices.timestamp(prices.size() - 1), prices.isIntraday());

    const PatternSearchEngine engine(prices, catalog, config);
    const auto start = std::chrono::steady_clock::now();
    if (command.singleThreaded)
      {
        summary.threads = "1 (calling thread)";
        summary.result = engine.search();
      }
    else
      {
        concurrency::ThreadPoolExecutor<> pool;
        summary.threads = std::to_string(std::max(1u, std::thread::hardware_concurrency()));
        summary.result = engine.search(&pool);
      }
    summary.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    writeExport(command.outFile, summary.result.allPatterns());
    if (summary.result.longResult)
      writeExport(command.outLongFile, summary.result.longResult->patterns);
    if (summary.result.shortResult)
      writeExport(command.outShortFile, summary.result.shortResult->patterns);

    if (prepared)
      {
        writeExport(irFile, summary.result.allPatterns());
        const rapidjson::Document search = searchSettings(command, config, irFile, summary);
        const mkc_palsetup::TradeExitSettings exits{config.sameDayExits, config.maxHoldingPeriodLong,
                                                    config.maxHoldingPeriodShort};
        mkc_palsetup::writeValidationOutputs(*prepared, *stats, *paths, log, "palsearch", &search,
                                             std::filesystem::path(settingsFile), &exits,
                                             std::filesystem::path(irFile));
      }

    if (command.summaryFile.empty())
      writeSearchSummary(log, summary);
    if (!summaryFile.empty())
      {
        std::ofstream out(summaryFile);
        if (!out)
          throw std::runtime_error("cannot write " + summaryFile);
        writeSearchSummary(out, summary);
      }
    return summary;
  }
} // namespace mkc_palsearch
