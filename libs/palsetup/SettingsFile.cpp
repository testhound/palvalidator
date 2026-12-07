#include "SettingsFile.h"
#include "CsvReaderFactory.h"
#include "DecimalConstants.h"
#include "ProfitabilityThreshold.h"
#include "version.h"

#include <rapidjson/prettywriter.h>
#include <rapidjson/stringbuffer.h>

#include <boost/date_time/gregorian/gregorian.hpp>
#include <cstdio>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace mkc_palsetup
{

namespace
{
using Writer = rapidjson::PrettyWriter<rapidjson::StringBuffer>;

void key(Writer& w, const char* name) { w.Key(name); }

void text(Writer& w, const char* name, const std::string& value)
{
    w.Key(name);
    w.String(value.c_str(), static_cast<rapidjson::SizeType>(value.size()));
}

// bars, first, last (null when empty), into the current object.
void periodFields(Writer& w, const PeriodRange& range, bool intraday)
{
    key(w, "bars");
    w.Uint64(range.bars);
    if (range.empty()) {
        key(w, "first"); w.Null();
        key(w, "last"); w.Null();
    } else {
        text(w, "first", formatSplitDate(range.first, intraday));
        text(w, "last", formatSplitDate(range.last, intraday));
    }
}

void period(Writer& w, const char* name, const PeriodRange& range, bool intraday)
{
    key(w, name);
    w.StartObject();
    periodFields(w, range, intraday);
    w.EndObject();
}

// One side: base target/stop and threshold, the target multiples palsetup writes as .TRS files
// (<SYM>_0_5, _1_0, _2_0), and the bootstrap settings used.
void side(Writer& w, const char* name, const std::string& symbol, const char* suffix,
          const Num& target, const Num& stop, const BootstrapRecord& bootstrap)
{
    using mkc_timeseries::DecimalConstants;
    const Num profitFactor = defaultThresholdProfitFactor();

    key(w, name);
    w.StartObject();
    text(w, "target", decimalText(target));
    text(w, "stop", decimalText(stop));
    text(w, "profitFactor", decimalText(profitFactor));
    text(w, "threshold", decimalText(profitabilityThreshold(target, stop, profitFactor)));

    // Same products as FileOperations::writeSeparateTargetStopFiles.
    const struct { const char* multiple; const char* file; Num value; } multiples[] = {
        {"0.5", "_0_5_", target * DecimalConstants<Num>::createDecimal("0.5")},
        {"1.0", "_1_0_", target},
        {"2.0", "_2_0_", target * DecimalConstants<Num>::DecimalTwo},
    };
    key(w, "targetMultiples");
    w.StartArray();
    for (const auto& m : multiples) {
        w.StartObject();
        text(w, "multiple", m.multiple);
        text(w, "file", symbol + m.file + suffix + ".TRS");
        text(w, "target", decimalText(m.value));
        text(w, "stop", decimalText(stop));
        text(w, "threshold", decimalText(profitabilityThreshold(m.value, stop, profitFactor)));
        w.EndObject();
    }
    w.EndArray();

    key(w, "bootstrap");
    w.StartObject();
    key(w, "blockLength");
    w.Uint64(bootstrap.blockLength);
    // A string: a 64-bit seed does not survive JSON readers that use doubles.
    text(w, "masterSeed", std::to_string(bootstrap.masterSeed));
    w.EndObject();

    w.EndObject();
}
} // namespace

std::string decimalText(const Num& value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}

std::string fileContentHash(const std::filesystem::path& file)
{
    std::ifstream in(file, std::ios::binary);
    if (!in)
        throw std::runtime_error("Cannot read " + file.string() + " for its content hash");
    std::uint64_t h = 0xcbf29ce484222325ULL;
    char buffer[65536];
    while (in) {
        in.read(buffer, sizeof buffer);
        for (std::streamsize i = 0; i < in.gcount(); ++i) {
            h ^= static_cast<unsigned char>(buffer[i]);
            h *= 0x100000001b3ULL;
        }
    }
    char hex[17];
    std::snprintf(hex, sizeof hex, "%016llx", static_cast<unsigned long long>(h));
    return hex;
}

std::string setupSettingsJson(const SetupRunRecord& run)
{
    const SetupConfiguration& config = run.config;
    const bool intraday = run.split.intraday;

    rapidjson::StringBuffer buffer;
    Writer w(buffer);
    w.SetIndent(' ', 2);
    w.StartObject();

    key(w, "settingsVersion");
    w.Int(kSettingsFileVersion);

    key(w, "program");
    w.StartObject();
    text(w, "name", run.program);
    text(w, "version", palvalidator::Version::getVersion());
    text(w, "git", palvalidator::Version::GIT_DESCRIBE);
    w.EndObject();

    key(w, "data");
    w.StartObject();
    text(w, "file", config.getHistoricDataFileName());
    text(w, "contentHashFnv1a64", fileContentHash(config.getHistoricDataFileName()));
    key(w, "fileType");
    w.Int(config.getFileType());
    text(w, "format", mkc_timeseries::toString(mkc_timeseries::csvFileFormatFromInt(config.getFileType())));
    text(w, "timeFrame", config.getTimeFrameStr());
    if (intraday) {
        key(w, "intradayMinutes");
        w.Int(config.getIntradayMinutes());
    }
    text(w, "symbol", config.getTickerSymbol());
    text(w, "securityTick", decimalText(config.getSecurityTick()));
    text(w, "prices", "as given");
    text(w, "ohlcRepairTolerance", decimalText(mkc_timeseries::ohlcRepairTolerance(config.getSecurityTick())));
    key(w, "ohlcRepairedBars");
    w.Uint64(run.repairedBars);
    periodFields(w, describePeriod(run.data), intraday);
    w.EndObject();

    const CleanStartResult& clean = run.cleanStart.cleanStart;
    key(w, "cleanStart");
    w.StartObject();
    key(w, "index");
    w.Uint64(clean.getStartIndex());
    if (clean.getStartIndex() < run.data.getNumEntries())
        text(w, "bar", formatSplitDate(run.data.getEntriesCopy()[clean.getStartIndex()].getDateTime(),
                                       intraday));
    key(w, "tick");
    w.Double(clean.getTick());
    text(w, "tickSource", run.cleanStart.tickSource);
    w.EndObject();

    // The split as asked for, then the periods it gave.
    const SplitSpecification& spec = config.getSplitSpecification();
    auto bound = [&](const char* name, const std::optional<SplitBound>& b) {
        key(w, name);
        if (b) w.String(b->text.c_str()); else w.Null();
    };
    key(w, "split");
    w.StartObject();
    if (!spec.byDate()) {
        text(w, "method", "percent");
        key(w, "inSamplePercent");     w.Double(spec.inSamplePercent);
        key(w, "outOfSamplePercent");  w.Double(spec.outOfSamplePercent);
        key(w, "reservedPercent");     w.Double(spec.reservedPercent);
    } else {
        text(w, "method", "date");
        bound("inSampleEnd", spec.inSampleEnd);
        bound("outOfSampleEnd", spec.outOfSampleEnd);
        if (!spec.outOfSampleEnd) {
            key(w, "reservedPercent");  w.Double(spec.reservedPercent);
        }
    }
    bound("inSampleStart", spec.inSampleStart);
    key(w, "minInSampleBars");     w.Uint64(spec.minInSampleBars);
    key(w, "minOutOfSampleBars");  w.Uint64(spec.minOutOfSampleBars);
    key(w, "warnings");
    w.StartArray();
    for (const auto& warning : run.plan.warnings)
        w.String(warning.c_str());
    w.EndArray();
    period(w, "inSample", run.split.inSample, intraday);
    period(w, "outOfSample", run.split.outOfSample, intraday);
    period(w, "reserved", run.split.reserved, intraday);
    w.EndObject();

    key(w, "holdingPeriod");
    w.Int(config.getHoldingPeriod());

    const auto& longStats = run.stats.getLongResults();
    const auto& shortStats = run.stats.getShortResults();
    side(w, "long", config.getTickerSymbol(), "LONG",
         longStats.getProfitTargetValue(), longStats.getStopValue(), longStats.getBootstrap());
    side(w, "short", config.getTickerSymbol(), "SHORT",
         shortStats.getProfitTargetValue(), shortStats.getStopValue(), shortStats.getBootstrap());

    if (!run.validationFiles.empty()) {
        key(w, "validationFiles");
        w.StartObject();
        key(w, "targetMultiples");
        w.StartArray();
        for (const ValidationFileRecord& v : run.validationFiles) {
            w.StartObject();
            text(w, "multiple", v.multiple);
            text(w, "directory", v.directory);
            text(w, "configFile", v.configFile);
            text(w, "dataFile", v.dataFile);
            text(w, "dataContentHashFnv1a64", v.dataContentHash);
            if (!v.irFile.empty())
                text(w, "irFile", v.irFile);
            w.EndObject();
        }
        w.EndArray();
        w.EndObject();
    }

    if (run.exits) {
        rapidjson::Document d;
        key(w, "exits");
        run.exits->toJson(d.GetAllocator()).Accept(w);
    }

    if (run.search) {
        key(w, "search");
        run.search->Accept(w);
    }

    w.EndObject();
    return std::string(buffer.GetString(), buffer.GetSize()) + "\n";
}

std::filesystem::path writeSetupSettingsFile(const std::filesystem::path& directory,
                                             const SetupRunRecord& run)
{
    const std::filesystem::path file = directory / (run.config.getTickerSymbol() + "_settings.json");
    writeSetupSettingsFileAs(file, run);
    return file;
}

void writeSetupSettingsFileAs(const std::filesystem::path& file, const SetupRunRecord& run)
{
    const std::string json = setupSettingsJson(run);
    std::ofstream out(file, std::ios::binary);
    if (!out)
        throw std::runtime_error("Cannot write the settings file " + file.string());
    out << json;
    if (!out)
        throw std::runtime_error("Error writing the settings file " + file.string());
}

} // namespace mkc_palsetup
