// SearchCommandLine.cpp

#include "SearchCommandLine.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <sstream>
#include <thread>

#include <boost/filesystem.hpp>

#include "AcceptanceFilter.h"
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
  } // namespace

  std::string searchUsage()
  {
    return
      "Usage: palsearch --data FILE --catalog FILE (--long T,S | --short T,S | both) [options]\n"
      "\n"
      "Searches in-sample data for PAL price-action patterns (DESIGN.md) and writes them in PAL's\n"
      "export format, which palvalidator reads.\n"
      "\n"
      "Data:\n"
      "  --data FILE               in-sample data, e.g. palsetup's <SYM>_IS.txt\n"
      "  --format NAME             pal (default), tradestation, csi, csi-extended, pinnacle, wealth-lab\n"
      "  --timeframe NAME          Daily (default) or Intraday. palsetup's intraday <SYM>_IS.txt numbers\n"
      "                            its bars instead of giving times; for real intraday Index Dates read\n"
      "                            the source data and give the in-sample period with --from/--to\n"
      "  --from WHEN, --to WHEN    in-sample period, inclusive: YYYYMMDD or YYYYMMDDTHHMMSS\n"
      "  --symbol SYM              round prices as palsetup does for SYM (not needed for <SYM>_IS.txt)\n"
      "  --name NAME               the File: name in the export (default: the data file's name)\n"
      "\n"
      "Sides (at least one), from palsetup:\n"
      "  --long T,S                long base profit target and stop, percent\n"
      "  --short T,S               short base profit target and stop, percent\n"
      "  --long-min-profitability P, --short-min-profitability P\n"
      "                            minimum win %, as palsetup prints it\n"
      "                            (default: 100*2/(2 + T/S), computed from T and S)\n"
      "\n"
      "Search:\n"
      "  --catalog FILE            template catalog (template_catalog.json)\n"
      "  --window N                candidate window in bars; 0 = the entire in-sample history\n"
      "                            (default 0)\n"
      "  --pal-compatible          PAL's settings: --window 500 (PAL's tie handling is not yet\n"
      "                            implemented; ties are skipped)\n"
      "  --max-delay N             delays 0..N (default 5; 0 = no delay; at most 25)\n"
      "  --min-trades N            default 9\n"
      "  --max-consecutive-losers N  default 4\n"
      "  --min-profit-factor X     default 0 = off\n"
      "  --modes LIST              comma-separated: Close,HighLow,Mixed,OpenClose (default all)\n"
      "  --single-threaded         run on one thread (default: all hardware threads)\n"
      "\n"
      "Output:\n"
      "  --out FILE                export with both sides, long first\n"
      "  --out-long FILE, --out-short FILE  one side per file\n"
      "  --summary FILE            run summary (default: standard output)\n"
      "  --help\n";
  }

  SearchCommand parseSearchCommandLine(const std::vector<std::string>& args)
  {
    SearchCommand c;
    std::optional<double> longMin, shortMin;
    std::optional<std::uint32_t> window;
    bool palCompatible = false;
    std::string name;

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
        else
          throw CommandLineError("unknown option '" + a + "'");
      }

    if (c.data.path.empty())
      throw CommandLineError("--data is required");
    if (c.catalogFile.empty())
      throw CommandLineError("--catalog is required");
    if (!c.config.longSide && !c.config.shortSide)
      throw CommandLineError("give --long T,S, --short T,S or both");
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
    if (!c.outLongFile.empty() && !c.config.longSide)
      throw CommandLineError("--out-long needs --long");
    if (!c.outShortFile.empty() && !c.config.shortSide)
      throw CommandLineError("--out-short needs --short");

    c.config.candidateWindowBars = window ? *window : (palCompatible ? 500 : 0);
    c.config.sourceFile = name.empty() ? boost::filesystem::path(c.data.path).filename().string() : name;
    if (!pal_export::isParsableFileName(c.config.sourceFile))
      throw CommandLineError("the File: name '" + c.config.sourceFile +
                             "' contains white space; give another with --name");
    return c;
  }

  PriceMatrix loadPrices(const DataSource& source)
  {
    using namespace mkc_timeseries;
    if (!boost::filesystem::exists(source.path))
      throw std::runtime_error("data file " + source.path + " does not exist");

    const num::DefaultNumber tick("0.01");   // used only by readers that need one; no rounding
    std::shared_ptr<OHLCTimeSeries<num::DefaultNumber>> series =
      source.symbol ? loadOhlcTimeSeriesForSymbol<num::DefaultNumber>(source.format, source.path, source.timeFrame,
                                                                      TradingVolume::SHARES, tick, *source.symbol)
                    : loadOhlcTimeSeries<num::DefaultNumber>(source.format, source.path, source.timeFrame,
                                                             TradingVolume::SHARES, tick);

    PriceMatrix prices = PriceMatrix::fromTimeSeries(*series);
    if (source.first || source.last)
      prices = prices.between(source.first.value_or(boost::posix_time::ptime(boost::posix_time::min_date_time)),
                              source.last.value_or(boost::posix_time::ptime(boost::posix_time::max_date_time)));
    if (prices.size() == 0)
      throw std::runtime_error("no bars in " + source.path + (source.first || source.last ? " in the period given" : ""));
    return prices;
  }

  SearchSummary runSearchCommand(const SearchCommand& command, std::ostream& log)
  {
    const PriceMatrix prices = loadPrices(command.data);
    const TemplateCatalog catalog =
      TemplateCatalog::loadFromFile(command.catalogFile).restrictedTo(command.config.searchModes);

    SearchSummary summary;
    summary.config = command.config;
    summary.dataFile = command.data.path;
    summary.catalogFile = command.catalogFile;
    summary.numTemplates = catalog.size();
    summary.numBars = prices.size();
    summary.firstBar = timeText(prices.timestamp(0), prices.isIntraday());
    summary.lastBar = timeText(prices.timestamp(prices.size() - 1), prices.isIntraday());

    const PatternSearchEngine engine(prices, catalog, command.config);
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

    if (command.summaryFile.empty())
      writeSearchSummary(log, summary);
    else
      {
        std::ofstream out(command.summaryFile);
        if (!out)
          throw std::runtime_error("cannot write " + command.summaryFile);
        writeSearchSummary(out, summary);
      }
    return summary;
  }
} // namespace mkc_palsearch
