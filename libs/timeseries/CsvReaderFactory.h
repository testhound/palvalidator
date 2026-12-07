// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
//
// CsvReaderFactory.h
//
// Centralizes the mapping from "supported CSV format" to the concrete
// TimeSeriesCsvReader subclass that knows how to parse it. Lifted out of
// the application layer (formerly TimeSeriesProcessor::createTimeSeriesReader)
// so multiple tools - backtesters, validators, comparators - share one
// source of truth for which formats the library supports.

#ifndef MKC_CSV_READER_FACTORY_H_
#define MKC_CSV_READER_FACTORY_H_

#include "TimeSeriesCsvReader.h"
#include "RoundingPolicies.h"
#include "SecurityAttributesFactory.h"
#include <cctype>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace mkc_timeseries
{

  /**
   * @brief Identifies a supported CSV file format for time-series readers.
   *
   * The integer values are stable and match the legacy file-type codes used
   * by existing CLI/config files (see TimeSeriesProcessor::createTimeSeriesReader).
   * New code should prefer the named enumerators; the integer values exist
   * only for backward compatibility.
   */
  enum class CsvFileFormatType : int
  {
    CSI_FUTURES          = 1,  // CSIErrorCheckingFuturesCsvReader
    CSI_EXTENDED_FUTURES = 2,  // CSIErrorCheckingExtendedFuturesCsvReader
    TRADESTATION         = 3,  // TradeStation*CsvReader (variant chosen by timeFrame)
    PINNACLE             = 4,  // PinnacleErrorCheckingFormatCsvReader
    PAL                  = 5,  // PALFormatCsvReader
    WEALTH_LAB           = 6   // WealthLabCsvReader
  };

  /** @brief Human-readable / CLI-friendly name for a CsvFileFormatType. */
  inline std::string toString(CsvFileFormatType f)
  {
    switch (f)
      {
      case CsvFileFormatType::CSI_FUTURES:          return "csi";
      case CsvFileFormatType::CSI_EXTENDED_FUTURES: return "csi-extended";
      case CsvFileFormatType::TRADESTATION:         return "tradestation";
      case CsvFileFormatType::PINNACLE:             return "pinnacle";
      case CsvFileFormatType::PAL:                  return "pal";
      case CsvFileFormatType::WEALTH_LAB:           return "wealth-lab";
      }
    return "unknown";
  }

  /**
   * @brief Parse a CLI/config string into a CsvFileFormatType.
   * Accepts a small set of common synonyms (e.g. "wealthlab", "ts").
   * @throws std::invalid_argument if the string is not recognized.
   */
  inline CsvFileFormatType csvFileFormatFromString(const std::string& s)
  {
    std::string l;
    l.reserve(s.size());
    for (char c : s)
      l.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));

    if (l == "csi" || l == "csi-futures")                   return CsvFileFormatType::CSI_FUTURES;
    if (l == "csi-extended" || l == "csi-extended-futures") return CsvFileFormatType::CSI_EXTENDED_FUTURES;
    if (l == "tradestation" || l == "ts")                   return CsvFileFormatType::TRADESTATION;
    if (l == "pinnacle")                                    return CsvFileFormatType::PINNACLE;
    if (l == "pal")                                         return CsvFileFormatType::PAL;
    if (l == "wealth-lab" || l == "wealthlab" || l == "wl") return CsvFileFormatType::WEALTH_LAB;

    throw std::invalid_argument("Unknown CSV file format: '" + s + "'");
  }

  /**
   * @brief Convert the legacy 1..6 integer file-type code into a CsvFileFormatType.
   * @throws std::out_of_range if the code is not in the supported range.
   */
  inline CsvFileFormatType csvFileFormatFromInt(int code)
  {
    switch (code)
      {
      case 1: return CsvFileFormatType::CSI_FUTURES;
      case 2: return CsvFileFormatType::CSI_EXTENDED_FUTURES;
      case 3: return CsvFileFormatType::TRADESTATION;
      case 4: return CsvFileFormatType::PINNACLE;
      case 5: return CsvFileFormatType::PAL;
      case 6: return CsvFileFormatType::WEALTH_LAB;
      }
    throw std::out_of_range("Invalid CSV file-type code: " + std::to_string(code));
  }

  /**
   * @brief Construct the appropriate TimeSeriesCsvReader subclass for the
   *        given format. The returned reader has NOT yet been read; call
   *        readFile() on it (or use loadOhlcTimeSeries below).
   *
   * For TRADESTATION, the concrete variant is selected based on timeFrame:
   *   - INTRADAY -> TradeStationFormatCsvReader (no per-row error checking)
   *   - else     -> TradeStationErrorCheckingFormatCsvReader
   *
   * @tparam Decimal        The numeric type used by the time series.
   * @tparam RoundingPolicy Optional. Selects how raw prices read from the
   *                        file are normalized before being added to the
   *                        time series. Defaults to NoRounding, which leaves
   *                        prices untouched - matches pre-policy behavior.
   *                        Pass SplitAdjustedEquityRounding (or any other
   *                        stateful policy) along with a constructed policy
   *                        instance for symbol-aware tick snapping.
   *
   * @param policy Optional policy instance. Defaults to a value-initialized
   *               RoundingPolicy<Decimal>. For stateful policies that aren't
   *               default-constructible (e.g. SplitAdjustedEquityRounding,
   *               which requires SecurityAttributes), an explicit instance
   *               must be supplied.
   *
   * @throws std::invalid_argument if the format is not handled.
   *
   * Example (default behavior - unchanged from previous API):
   * @code
   *   auto reader = createTimeSeriesCsvReader<Num>(
   *       fmt, file, tf, volumeUnits, tick);
   * @endcode
   *
   * Example (symbol-aware rounding for an equity):
   * @code
   *   auto attrs  = SecurityAttributesFactory<Num>::instance()
   *                   .getSecurityAttributes("QQQ")->second;
   *   auto reader = createTimeSeriesCsvReader<Num, SplitAdjustedEquityRounding>(
   *       fmt, file, tf, volumeUnits, tick,
   *       SplitAdjustedEquityRounding<Num>(attrs));
   * @endcode
   */
  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  std::shared_ptr<TimeSeriesCsvReader<Decimal, RoundingPolicy>>
  createTimeSeriesCsvReader(CsvFileFormatType format,
                            const std::string& fileName,
                            TimeFrame::Duration timeFrame,
                            TradingVolume::VolumeUnit volumeUnits,
                            const Decimal& tick,
                            RoundingPolicy<Decimal> policy = RoundingPolicy<Decimal>{})
  {
    using std::make_shared;
    switch (format)
      {
      case CsvFileFormatType::CSI_FUTURES:
        return make_shared<CSIErrorCheckingFuturesCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));

      case CsvFileFormatType::CSI_EXTENDED_FUTURES:
        return make_shared<CSIErrorCheckingExtendedFuturesCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));

      case CsvFileFormatType::TRADESTATION:
        if (timeFrame == TimeFrame::INTRADAY)
          return make_shared<TradeStationFormatCsvReader<Decimal, RoundingPolicy>>(
            fileName, timeFrame, volumeUnits, tick, std::move(policy));
        return make_shared<TradeStationErrorCheckingFormatCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));

      case CsvFileFormatType::PINNACLE:
        return make_shared<PinnacleErrorCheckingFormatCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));

      case CsvFileFormatType::PAL:
        return make_shared<PALFormatCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));

      case CsvFileFormatType::WEALTH_LAB:
        return make_shared<WealthLabCsvReader<Decimal, RoundingPolicy>>(
          fileName, timeFrame, volumeUnits, tick, std::move(policy));
      }
    throw std::invalid_argument("Unhandled CsvFileFormatType in factory");
  }

  /**
   * @brief Convenience: construct the appropriate reader, run readFile(),
   *        and return the loaded OHLCTimeSeries.
   *
   * Accepts the same RoundingPolicy template parameter and policy argument
   * as createTimeSeriesCsvReader; see that function's docs for usage.
   *
   * Exceptions thrown by readFile() (e.g. TimeSeriesException for duplicate
   * timestamps, TimeSeriesEntryException for invalid OHLC relationships) are
   * NOT caught here. Callers that want format-specific diagnostics should
   * call createTimeSeriesCsvReader + readFile directly, or wrap this call in
   * their own try/catch.
   */
  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  std::shared_ptr<OHLCTimeSeries<Decimal>>
  loadOhlcTimeSeries(CsvFileFormatType format,
                     const std::string& fileName,
                     TimeFrame::Duration timeFrame,
                     TradingVolume::VolumeUnit volumeUnits,
                     const Decimal& tick,
                     RoundingPolicy<Decimal> policy = RoundingPolicy<Decimal>{})
  {
    auto reader = createTimeSeriesCsvReader<Decimal, RoundingPolicy>(
      format, fileName, timeFrame, volumeUnits, tick, std::move(policy));
    reader->readFile();
    return reader->getTimeSeries();
  }

  /// A series loaded with loadOhlcTimeSeriesAsGiven, and how many of its bars the OHLC repair changed.
  template <class Decimal>
  struct LoadedOhlcTimeSeries
  {
    std::shared_ptr<OHLCTimeSeries<Decimal>> series;
    std::size_t repairedBars = 0;
  };

  /**
   * @brief The OHLC repair tolerance for a security with this tick: one hundredth of a tick
   *        (1e-4 for a 0.01 equity tick). Adjusted data's order violations are far smaller
   *        (EWZ's WealthData file: up to 5e-5); a violation of a tick or more is a data error.
   */
  template <class Decimal>
  Decimal ohlcRepairTolerance(const Decimal& tick)
  {
    return tick * num::fromString<Decimal>("0.01");
  }

  /**
   * @brief Loads prices exactly as given (no rounding), repairing only bars whose OHLC order is
   *        broken by less than `repairTolerance` (TimeSeriesCsvReader::setOhlcRepairTolerance).
   *
   * This is how palsetup, palsearch and palvalidator load data: comparisons see the prices as
   * given, and only order prices are rounded to the tick (DESIGN.md 5.11).
   *
   * @throws TimeSeriesEntryException for a bar broken by repairTolerance or more.
   */
  template <class Decimal>
  LoadedOhlcTimeSeries<Decimal>
  loadOhlcTimeSeriesAsGiven(CsvFileFormatType format,
                            const std::string& fileName,
                            TimeFrame::Duration timeFrame,
                            TradingVolume::VolumeUnit volumeUnits,
                            const Decimal& tick,
                            const Decimal& repairTolerance)
  {
    auto reader = createTimeSeriesCsvReader<Decimal>(format, fileName, timeFrame, volumeUnits, tick);
    reader->setOhlcRepairTolerance(repairTolerance);
    reader->readFile();
    return LoadedOhlcTimeSeries<Decimal>{reader->getTimeSeries(), reader->getRepairedBarCount()};
  }

  /**
   * @brief Symbol-aware convenience: look up SecurityAttributes for the given
   *        ticker symbol and load the file using the most appropriate rounding
   *        policy for that instrument's asset class.
   *
   * Behavior (three-way dispatch):
   *
   *   1. If `tickerSymbol` is registered AND `isEquitySecurity()` is true,
   *      the file is read using SplitAdjustedEquityRounding<Decimal>. This
   *      snaps prices to the historical fractional grid (1/8 pre-1997-06-01,
   *      1/16 through 2001-04-08, decimal after) and applies Rule 612
   *      sub-penny rules. Covers stocks, ETFs, and other equity-like funds.
   *
   *   2. If `tickerSymbol` is registered AND `isEquitySecurity()` is false,
   *      the file is read using FuturesRounding<Decimal>. This snaps prices
   *      to the instrument's tick (from SecurityAttributes) with no fraction
   *      widening and no sub-penny logic. Covers futures contracts; the
   *      dispatch is "non-equity" rather than strictly "futures", so any
   *      future non-equity asset class will land here by default.
   *
   *   3. If `tickerSymbol` is NOT registered, the file is read using the
   *      default NoRounding policy - bit-identical to calling
   *      loadOhlcTimeSeries without a policy argument.
   *
   * This function is the recommended entry point for "I have a ticker
   * symbol and want a clean OHLC time series" callers. It hides the
   * factory lookup and policy-selection branching behind a single call.
   *
   * Exceptions thrown by readFile() are NOT caught here; see
   * loadOhlcTimeSeries for the rationale.
   *
   * Example (equity):
   * @code
   *   auto ts = loadOhlcTimeSeriesForSymbol<Num>(
   *       CsvFileFormatType::PAL, "QQQ.txt",
   *       TimeFrame::DAILY, TradingVolume::SHARES,
   *       DecimalConstants<Num>::EquityTick,
   *       "QQQ");
   * @endcode
   *
   * Example (futures):
   * @code
   *   auto ts = loadOhlcTimeSeriesForSymbol<Num>(
   *       CsvFileFormatType::CSI_FUTURES, "ES_data.csv",
   *       TimeFrame::DAILY, TradingVolume::CONTRACTS,
   *       num::fromString<Num>("0.25"),
   *       "@ES");
   * @endcode
   *
   * @throws std::invalid_argument if the format is not handled.
   */
  template <class Decimal>
  std::shared_ptr<OHLCTimeSeries<Decimal>>
  loadOhlcTimeSeriesForSymbol(CsvFileFormatType format,
                              const std::string& fileName,
                              TimeFrame::Duration timeFrame,
                              TradingVolume::VolumeUnit volumeUnits,
                              const Decimal& tick,
                              const std::string& tickerSymbol)
  {
    auto& attrsFactory = SecurityAttributesFactory<Decimal>::instance();
    auto attrsIt       = attrsFactory.getSecurityAttributes(tickerSymbol);

    if (attrsIt != attrsFactory.endSecurityAttributes())
      {
        const auto& attrs = attrsIt->second;

        if (attrs->isEquitySecurity())
          {
            return loadOhlcTimeSeries<Decimal, SplitAdjustedEquityRounding>(
              format, fileName, timeFrame, volumeUnits, tick,
              SplitAdjustedEquityRounding<Decimal>(attrs));
          }

        // Non-equity (futures today; potentially bonds/crypto/FX in the future).
        return loadOhlcTimeSeries<Decimal, FuturesRounding>(
          format, fileName, timeFrame, volumeUnits, tick,
          FuturesRounding<Decimal>(attrs));
      }

    // Symbol not registered - read with raw prices.
    return loadOhlcTimeSeries<Decimal>(
      format, fileName, timeFrame, volumeUnits, tick);
  }

} // namespace mkc_timeseries

#endif // MKC_CSV_READER_FACTORY_H_
