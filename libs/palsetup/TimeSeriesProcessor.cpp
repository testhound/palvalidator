#include "TimeSeriesProcessor.h"
#include "TimeSeriesCsvReader.h"
#include "CsvReaderFactory.h"
#include "TimeSeriesIndicators.h"
#include "TimeSeriesException.h"
#include "SecurityAttributesFactory.h"
#include <stdexcept>
#include <iostream>

using namespace mkc_timeseries;

namespace mkc_palsetup
{

namespace {

    // Shared error-handling for readFile() on a constructed reader.
    // Used only by the legacy loadTimeSeries(reader) overload below; the new
    // symbol-aware overload routes errors through its own try/catch directly
    // around loadOhlcTimeSeriesForSymbol.
    template <typename Reader>
    void readFileWithErrorHandling(Reader& reader) {
        try {
            reader.readFile();
        } catch (const TimeSeriesException& e) {
            std::cerr << "ERROR: Data file contains duplicate timestamps." << std::endl;
            std::cerr << "Details: " << e.what() << std::endl;
            std::cerr << "Action: Please clean the data file and remove any duplicate entries." << std::endl;
            std::cerr << "Note: Pass the above details to your broker's data cleaning team." << std::endl;
            throw;
        } catch (const TimeSeriesEntryException& e) {
            std::cerr << "ERROR: Data file contains invalid OHLC price relationships." << std::endl;
            std::cerr << "Details: " << e.what() << std::endl;
            std::cerr << "Action: Please check and correct the data file for invalid price entries." << std::endl;
            std::cerr << "Note: Pass the above details to your broker's data cleaning team." << std::endl;
            throw;
        }
    }

} // namespace

TimeSeriesProcessor::TimeSeriesProcessor() : log_(&std::cout) {}

TimeSeriesProcessor::TimeSeriesProcessor(std::ostream& log) : log_(&log) {}

// ─────────────────────────────────────────────────────────────────────────────
// Legacy methods - unchanged, preserved for existing callers
// ─────────────────────────────────────────────────────────────────────────────

std::shared_ptr<TimeSeriesCsvReader<Num>> TimeSeriesProcessor::createTimeSeriesReader(
    int fileType,
    const std::string& fileName,
    const Num& tick,
    TimeFrame::Duration timeFrame) {

    return createTimeSeriesCsvReader<Num>(
        csvFileFormatFromInt(fileType),
        fileName, timeFrame, TradingVolume::SHARES, tick);
}

std::shared_ptr<OHLCTimeSeries<Num>> TimeSeriesProcessor::loadTimeSeries(
    std::shared_ptr<TimeSeriesCsvReader<Num>> reader) {

    readFileWithErrorHandling(*reader);
    return reader->getTimeSeries();
}

// ─────────────────────────────────────────────────────────────────────────────
// Symbol-aware load: delegates to CsvReaderFactory::loadOhlcTimeSeriesForSymbol,
// which performs the SecurityAttributesFactory lookup and selects the rounding
// policy based on the instrument's asset class:
//
//   - Registered equity     -> SplitAdjustedEquityRounding
//   - Registered non-equity -> FuturesRounding
//   - Not registered        -> NoRounding (raw prices preserved)
//
// This method wraps that call with diagnostic logging that names the policy
// actually selected, plus the standard error-handling messages.
// ─────────────────────────────────────────────────────────────────────────────

std::shared_ptr<OHLCTimeSeries<Num>> TimeSeriesProcessor::loadTimeSeries(
    int fileType,
    const std::string& fileName,
    const Num& tick,
    TimeFrame::Duration timeFrame,
    const std::string& tickerSymbol) {

    // Diagnostic: announce which policy the factory will select. The factory
    // repeats this lookup internally; the duplication is a std::map::find on
    // a small registry and is well below the noise floor for a one-shot load.
    auto& attrFactory = SecurityAttributesFactory<Num>::instance();
    auto  attrsIt     = attrFactory.getSecurityAttributes(tickerSymbol);
    if (attrsIt != attrFactory.endSecurityAttributes()) {
        const auto& attrs = attrsIt->second;
        if (attrs->isEquitySecurity()) {
            *log_ << "[Rounding] Using SplitAdjustedEquityRounding for symbol '"
                      << tickerSymbol << "' (equity, tick from SecurityAttributes: "
                      << attrs->getTick() << ")" << std::endl;
        } else {
            *log_ << "[Rounding] Using FuturesRounding for symbol '"
                      << tickerSymbol << "' (non-equity, tick from SecurityAttributes: "
                      << attrs->getTick() << ")" << std::endl;
        }
    } else {
        *log_ << "[Rounding] Symbol '" << tickerSymbol
                  << "' not registered in SecurityAttributesFactory; "
                  << "reading without rounding policy." << std::endl;
    }

    try {
        return loadOhlcTimeSeriesForSymbol<Num>(
            csvFileFormatFromInt(fileType),
            fileName, timeFrame, TradingVolume::SHARES, tick,
            tickerSymbol);
    }
    catch (const TimeSeriesException& e) {
        std::cerr << "ERROR: Data file contains duplicate timestamps." << std::endl;
        std::cerr << "Details: " << e.what() << std::endl;
        std::cerr << "Action: Please clean the data file and remove any duplicate entries." << std::endl;
        std::cerr << "Note: Pass the above details to your broker's data cleaning team." << std::endl;
        throw;
    }
    catch (const TimeSeriesEntryException& e) {
        std::cerr << "ERROR: Data file contains invalid OHLC price relationships." << std::endl;
        std::cerr << "Details: " << e.what() << std::endl;
        std::cerr << "Action: Please check and correct the data file for invalid price entries." << std::endl;
        std::cerr << "Note: Pass the above details to your broker's data cleaning team." << std::endl;
        throw;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Remaining methods - unchanged
// ─────────────────────────────────────────────────────────────────────────────

SplitTimeSeriesData TimeSeriesProcessor::splitTimeSeries(
    const OHLCTimeSeries<Num>& series,
    const SplitPlan& plan,
    const SetupConfiguration& config) {

    // Create split data container
    SplitTimeSeriesData splitData(series.getTimeFrame(), series.getVolumeUnits());

    // Bars before the in-sample start (the clean start, unless --is-start) are skipped.
    size_t globalIdx = 0;
    for (auto it = series.beginSortedAccess(); it != series.endSortedAccess(); ++it, ++globalIdx) {
        if (globalIdx < plan.inSampleFirst) continue;

        const auto& entry = *it;
        if (globalIdx < plan.inSampleEnd) {
            splitData.getInSample().addEntry(entry);
        } else if (globalIdx < plan.outOfSampleEnd) {
            splitData.getOutOfSample().addEntry(entry);
        } else {
            splitData.getReserved().addEntry(entry);
        }
    }

    // Calculate indicators if in indicator mode
    if (config.isIndicatorMode() && config.getSelectedIndicator() == "IBS") {
        *log_ << "Calculating Internal Bar Strength (IBS) indicator..." << std::endl;
        splitData.getInSampleIndicator() = calculateIndicators(splitData.getInSample(), "IBS");
        *log_ << "Generated " << splitData.getInSampleIndicator().getNumEntries()
                  << " IBS values for insample data." << std::endl;
    }

    return splitData;
}

NumericTimeSeries<Num> TimeSeriesProcessor::calculateIndicators(
    const OHLCTimeSeries<Num>& series,
    const std::string& indicatorType) {

    if (indicatorType == "IBS") {
        return IBS1Series(series);
    }

    throw std::invalid_argument("Unsupported indicator type: " + indicatorType);
}

void TimeSeriesProcessor::validateTimeSeries(const OHLCTimeSeries<Num>& series) {
    if (series.getNumEntries() == 0) {
        throw std::runtime_error("Time series is empty");
    }

    // Additional validation could be added here
}

} // namespace mkc_palsetup
