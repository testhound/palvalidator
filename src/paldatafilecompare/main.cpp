// compare_timeseries.cpp
//
// Standalone executable that compares two OHLC time series CSV files for
// equality, intended for trading-strategy data validation.
//
// Equality is defined as:
//   1. The two series share the same TimeFrame::Duration.
//   2. For every timestamp present in BOTH files, the OHLC + volume + time
//      frame fields of the corresponding entries match exactly (using
//      dec::decimal comparison, which is precise -- no floating-point fuzz).
//   3. With --strict, the set of timestamps must be identical (no entries
//      unique to either file). Without --strict, unique timestamps are
//      reported but do NOT cause failure; only field mismatches on common
//      timestamps fail. This makes the tool useful for comparing a longer
//      reference series against a shorter run-segment.
//
// Build (assuming this is added to the trading-strategy project's CMake):
//   add_executable(compare_timeseries compare_timeseries.cpp)
//   target_link_libraries(compare_timeseries PRIVATE timeseries securityattributes)
//
// Usage:
//   compare_timeseries [options] <file1> <file2>
//   compare_timeseries --help
//
// Exit status:
//   0  the two series are equal under the chosen criteria
//   1  the two series differ
//   2  usage / I/O / parse error

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "TimeSeries.h"
#include "TimeSeriesEntry.h"
#include "TimeSeriesCsvReader.h"
#include "CsvReaderFactory.h"
#include "TimeSeriesException.h"
#include "TimeFrame.h"
#include "TradingVolume.h"
#include "DecimalConstants.h"
#include "SecurityAttributesFactory.h"
#include "number.h"

namespace {

using Num = num::DefaultNumber;

using mkc_timeseries::OHLCTimeSeries;
using mkc_timeseries::OHLCTimeSeriesEntry;
using mkc_timeseries::CsvFileFormatType;
using mkc_timeseries::csvFileFormatFromString;
using mkc_timeseries::loadOhlcTimeSeries;
using mkc_timeseries::TimeSeriesException;
using mkc_timeseries::TimeSeriesEntryException;
using mkc_timeseries::TimeFrame;
using mkc_timeseries::TradingVolume;
using mkc_timeseries::getSecurityAttributes;
using mkc_timeseries::SecurityAttributesFactoryException;
using boost::posix_time::ptime;

// ---------------------------------------------------------------------------
// CLI options
// ---------------------------------------------------------------------------
struct Options
{
    std::string file1;
    std::string file2;
    std::string format1            = "pal";
    std::string format2            = "pal";
    std::string timeframe          = "daily";
    std::string volumeUnits        = "shares";
    std::string tickerSymbol;                  // optional, used for tick lookup
    std::string tickStr;                       // optional explicit tick override
    std::size_t maxMismatchesShown = 50;
    bool        strict             = false;
    bool        verbose            = false;
    bool        showHelp           = false;
};

void printUsage(std::ostream& os, const char* progName)
{
    os <<
        "Usage: " << progName << " [options] <file1> <file2>\n"
        "\n"
        "Compare two OHLC time-series CSV files for equality.\n"
        "\n"
        "Options:\n"
        "  --format <fmt>          Reader format for BOTH files (default: pal)\n"
        "  --format1 <fmt>         Reader format for <file1> (overrides --format)\n"
        "  --format2 <fmt>         Reader format for <file2> (overrides --format)\n"
        "  --timeframe <tf>        daily | weekly | monthly | intraday  (default: daily)\n"
        "  --volume-units <u>      shares | contracts                   (default: shares)\n"
        "  --ticker <symbol>       Ticker for SecurityAttributes tick lookup\n"
        "  --tick <value>          Explicit minimum tick (overrides --ticker lookup)\n"
        "  --max-mismatches <N>    Max field-level mismatches to print  (default: 50)\n"
        "  --strict                Fail if any timestamp is unique to one file\n"
        "  --verbose, -v           Also list timestamps unique to each file\n"
        "  --help, -h              Show this help and exit\n"
        "\n"
        "Tick resolution order:\n"
        "  1. --tick if provided\n"
        "  2. SecurityAttributes lookup using --ticker if provided\n"
        "  3. EquityTick default from DecimalConstants\n"
        "\n"
        "Supported formats:\n"
        "  csi           CSI Futures (with error checking)\n"
        "  csi-extended  CSI Extended Futures (with error checking)\n"
        "  tradestation  TradeStation export (intraday: no error-checking variant)\n"
        "  pinnacle      Pinnacle (with error checking)\n"
        "  pal           Price Action Lab daily CSV\n"
        "  wealth-lab    Wealth-Lab CSV\n"
        "\n"
        "Exit status:\n"
        "  0  the two series are equal under the chosen criteria\n"
        "  1  the two series differ\n"
        "  2  usage / I/O / parse error\n";
}

bool parseArgs(int argc, char** argv, Options& opts, std::string& err)
{
    auto needValue = [&](int i, const std::string& name) -> std::string {
        if (i + 1 >= argc)
            throw std::runtime_error("Option " + name + " requires a value");
        return std::string(argv[i + 1]);
    };

    std::vector<std::string> positionals;

    try {
        for (int i = 1; i < argc; ++i) {
            std::string a = argv[i];
            if      (a == "-h" || a == "--help")    { opts.showHelp = true; return true; }
            else if (a == "-v" || a == "--verbose") { opts.verbose = true; }
            else if (a == "--strict")               { opts.strict = true; }
            else if (a == "--format")               { opts.format1 = opts.format2 = needValue(i, a); ++i; }
            else if (a == "--format1")              { opts.format1 = needValue(i, a); ++i; }
            else if (a == "--format2")              { opts.format2 = needValue(i, a); ++i; }
            else if (a == "--timeframe")            { opts.timeframe = needValue(i, a); ++i; }
            else if (a == "--volume-units")         { opts.volumeUnits = needValue(i, a); ++i; }
            else if (a == "--ticker")               { opts.tickerSymbol = needValue(i, a); ++i; }
            else if (a == "--tick")                 { opts.tickStr = needValue(i, a); ++i; }
            else if (a == "--max-mismatches")       { opts.maxMismatchesShown = std::stoul(needValue(i, a)); ++i; }
            else if (!a.empty() && a[0] == '-')     { err = "Unknown option: " + a; return false; }
            else                                    { positionals.push_back(a); }
        }
    } catch (const std::exception& e) {
        err = e.what();
        return false;
    }

    if (positionals.size() != 2) {
        err = "Expected exactly two positional file arguments, got "
            + std::to_string(positionals.size());
        return false;
    }
    opts.file1 = positionals[0];
    opts.file2 = positionals[1];
    return true;
}

// ---------------------------------------------------------------------------
// String -> enum conversions
// ---------------------------------------------------------------------------
std::string toLowerCopy(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

TimeFrame::Duration toTimeFrame(const std::string& s)
{
    const std::string l = toLowerCopy(s);
    if (l == "daily")    return TimeFrame::DAILY;
    if (l == "weekly")   return TimeFrame::WEEKLY;
    if (l == "monthly")  return TimeFrame::MONTHLY;
    if (l == "intraday") return TimeFrame::INTRADAY;
    throw std::runtime_error("Unknown timeframe: " + s);
}

TradingVolume::VolumeUnit toVolumeUnit(const std::string& s)
{
    const std::string l = toLowerCopy(s);
    if (l == "shares")    return TradingVolume::SHARES;
    if (l == "contracts") return TradingVolume::CONTRACTS;
    throw std::runtime_error("Unknown volume units: " + s);
}

const char* tfName(TimeFrame::Duration d)
{
    switch (d) {
        case TimeFrame::DAILY:     return "daily";
        case TimeFrame::WEEKLY:    return "weekly";
        case TimeFrame::MONTHLY:   return "monthly";
        case TimeFrame::INTRADAY:  return "intraday";
        case TimeFrame::QUARTERLY: return "quarterly";
        case TimeFrame::YEARLY:    return "yearly";
        default:                   return "unknown";
    }
}

// ---------------------------------------------------------------------------
// Tick resolution: --tick > --ticker (SecurityAttributes lookup) > default
// ---------------------------------------------------------------------------
Num resolveTick(const Options& opts)
{
    if (!opts.tickStr.empty()) {
        return num::fromString<Num>(opts.tickStr.c_str());
    }
    if (!opts.tickerSymbol.empty()) {
        try {
            auto attrs = getSecurityAttributes<Num>(opts.tickerSymbol);
            return attrs->getTick();
        } catch (const SecurityAttributesFactoryException& e) {
            throw std::runtime_error(
                "Tick lookup failed for ticker '" + opts.tickerSymbol +
                "': " + e.what() +
                ". Provide --tick explicitly.");
        }
    }
    return mkc_timeseries::DecimalConstants<Num>::EquityTick;
}

// ---------------------------------------------------------------------------
// Comparison data types
// ---------------------------------------------------------------------------
struct FieldDiff
{
    const char* name;
    Num         a;
    Num         b;
};

struct EntryDiff
{
    ptime                  timestamp;
    std::vector<FieldDiff> fields;
    bool                   timeFrameDiffers = false;
    TimeFrame::Duration    tfA{};
    TimeFrame::Duration    tfB{};
};

struct ComparisonResult
{
    std::size_t            numA       = 0;
    std::size_t            numB       = 0;
    std::size_t            numCommon  = 0;
    std::vector<ptime>     onlyInA;
    std::vector<ptime>     onlyInB;
    std::vector<EntryDiff> mismatches;
    bool                   timeFramesEqual = true;
    TimeFrame::Duration    tfA{};
    TimeFrame::Duration    tfB{};
};

EntryDiff diffEntries(const OHLCTimeSeriesEntry<Num>& a,
                      const OHLCTimeSeriesEntry<Num>& b)
{
    EntryDiff d;
    d.timestamp = a.getDateTime();

    if (a.getTimeFrame() != b.getTimeFrame()) {
        d.timeFrameDiffers = true;
        d.tfA = a.getTimeFrame();
        d.tfB = b.getTimeFrame();
    }
    if (a.getOpenValue()   != b.getOpenValue())   d.fields.push_back({"open",   a.getOpenValue(),   b.getOpenValue()});
    if (a.getHighValue()   != b.getHighValue())   d.fields.push_back({"high",   a.getHighValue(),   b.getHighValue()});
    if (a.getLowValue()    != b.getLowValue())    d.fields.push_back({"low",    a.getLowValue(),    b.getLowValue()});
    if (a.getCloseValue()  != b.getCloseValue())  d.fields.push_back({"close",  a.getCloseValue(),  b.getCloseValue()});
    if (a.getVolumeValue() != b.getVolumeValue()) d.fields.push_back({"volume", a.getVolumeValue(), b.getVolumeValue()});
    return d;
}

ComparisonResult compare(const OHLCTimeSeries<Num>& a,
                         const OHLCTimeSeries<Num>& b)
{
    ComparisonResult r;
    r.numA            = a.getNumEntries();
    r.numB            = b.getNumEntries();
    r.tfA             = a.getTimeFrame();
    r.tfB             = b.getTimeFrame();
    r.timeFramesEqual = (r.tfA == r.tfB);

    // Index B by ptime so we can erase as we match. std::map gives sorted
    // iteration of leftovers (the "only in B" set) for free at the end.
    std::map<ptime, OHLCTimeSeriesEntry<Num>> bMap;
    for (auto it = b.beginSortedAccess(); it != b.endSortedAccess(); ++it)
        bMap.emplace(it->getDateTime(), *it);

    for (auto it = a.beginSortedAccess(); it != a.endSortedAccess(); ++it) {
        auto found = bMap.find(it->getDateTime());
        if (found == bMap.end()) {
            r.onlyInA.push_back(it->getDateTime());
        } else {
            ++r.numCommon;
            EntryDiff d = diffEntries(*it, found->second);
            if (!d.fields.empty() || d.timeFrameDiffers)
                r.mismatches.push_back(std::move(d));
            bMap.erase(found);
        }
    }
    for (const auto& kv : bMap)
        r.onlyInB.push_back(kv.first);

    return r;
}

// ---------------------------------------------------------------------------
// Reporting
// ---------------------------------------------------------------------------
void printReport(std::ostream& os,
                 const Options& opts,
                 const ComparisonResult& r)
{
    os << "=== Time Series Comparison ===\n";
    os << "  File A:  " << opts.file1
       << "  (" << r.numA << " entries, " << tfName(r.tfA) << ")\n";
    os << "  File B:  " << opts.file2
       << "  (" << r.numB << " entries, " << tfName(r.tfB) << ")\n";
    os << "\n";
    os << "  Common timestamps: " << r.numCommon << "\n";
    os << "  Only in A:         " << r.onlyInA.size() << "\n";
    os << "  Only in B:         " << r.onlyInB.size() << "\n";
    os << "  Field mismatches:  " << r.mismatches.size() << "\n";
    os << "\n";

    if (!r.timeFramesEqual) {
        os << "*** Time frames differ: A=" << tfName(r.tfA)
           << ", B=" << tfName(r.tfB) << " ***\n\n";
    }

    if (opts.verbose) {
        if (!r.onlyInA.empty()) {
            os << "--- Timestamps only in A (" << r.onlyInA.size() << ") ---\n";
            for (const auto& t : r.onlyInA)
                os << "  " << boost::posix_time::to_simple_string(t) << "\n";
            os << "\n";
        }
        if (!r.onlyInB.empty()) {
            os << "--- Timestamps only in B (" << r.onlyInB.size() << ") ---\n";
            for (const auto& t : r.onlyInB)
                os << "  " << boost::posix_time::to_simple_string(t) << "\n";
            os << "\n";
        }
    }

    if (!r.mismatches.empty()) {
        os << "--- Field-level mismatches on common timestamps ---\n";
        std::size_t shown = 0;
        for (const auto& d : r.mismatches) {
            if (shown >= opts.maxMismatchesShown) break;
            os << "[" << (shown + 1) << "] "
               << boost::posix_time::to_simple_string(d.timestamp) << ":\n";
            if (d.timeFrameDiffers) {
                os << "    timeFrame: " << tfName(d.tfA)
                   << " vs " << tfName(d.tfB) << "\n";
            }
            for (const auto& f : d.fields) {
                os << "    " << std::left << std::setw(8) << f.name
                   << ": " << num::toString(f.a)
                   << " vs " << num::toString(f.b) << "\n";
            }
            ++shown;
        }
        if (shown < r.mismatches.size()) {
            os << "  ... " << (r.mismatches.size() - shown)
               << " more mismatches not shown (raise --max-mismatches)\n";
        }
        os << "\n";
    }
}

bool isEqual(const Options& opts, const ComparisonResult& r)
{
    if (!r.timeFramesEqual)    return false;
    if (!r.mismatches.empty()) return false;
    if (opts.strict && (!r.onlyInA.empty() || !r.onlyInB.empty()))
                               return false;
    if (r.numCommon == 0 && (r.numA > 0 || r.numB > 0))
                               return false;
    return true;
}

// Wraps loadOhlcTimeSeries with a per-file diagnostic so the user knows
// which input caused the parse error when comparing two files.
std::shared_ptr<OHLCTimeSeries<Num>>
loadWithDiagnostics(const std::string& path,
                    const std::string& formatStr,
                    TimeFrame::Duration tf,
                    TradingVolume::VolumeUnit vu,
                    const Num& tick,
                    const char* sideLabel)
{
    try {
        return loadOhlcTimeSeries<Num>(
            csvFileFormatFromString(formatStr),
            path, tf, vu, tick);
    } catch (const TimeSeriesException& e) {
        throw std::runtime_error(std::string("[") + sideLabel + " " + path +
            "] duplicate timestamps in input: " + e.what());
    } catch (const TimeSeriesEntryException& e) {
        throw std::runtime_error(std::string("[") + sideLabel + " " + path +
            "] invalid OHLC relationship in input: " + e.what());
    } catch (const std::exception& e) {
        throw std::runtime_error(std::string("[") + sideLabel + " " + path +
            "] " + e.what());
    }
}

} // namespace

int main(int argc, char** argv)
{
    Options opts;
    std::string err;
    if (!parseArgs(argc, argv, opts, err)) {
        std::cerr << "Error: " << err << "\n\n";
        printUsage(std::cerr, argv[0]);
        return 2;
    }
    if (opts.showHelp) {
        printUsage(std::cout, argv[0]);
        return 0;
    }

    try {
        const TimeFrame::Duration       tf   = toTimeFrame(opts.timeframe);
        const TradingVolume::VolumeUnit vu   = toVolumeUnit(opts.volumeUnits);
        const Num                       tick = resolveTick(opts);

        auto a = loadWithDiagnostics(opts.file1, opts.format1, tf, vu, tick, "FileA");
        auto b = loadWithDiagnostics(opts.file2, opts.format2, tf, vu, tick, "FileB");

        const ComparisonResult r = compare(*a, *b);
        printReport(std::cout, opts, r);

        const bool equal = isEqual(opts, r);
        std::cout << "=== Result: " << (equal ? "EQUAL" : "NOT EQUAL")
                  << " ===\n";
        return equal ? 0 : 1;
    }
    catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << "\n";
        return 2;
    }
}
