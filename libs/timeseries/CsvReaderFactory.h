// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
//
// CsvReaderFactory.h
//
// Centralizes the mapping from "supported CSV format" to the concrete
// TimeSeriesCsvReader subclass that knows how to parse it. Lifted out of
// the application layer (formerly TimeSeriesProcessor::createTimeSeriesReader)
// so multiple tools — backtesters, validators, comparators — share one
// source of truth for which formats the library supports.

#ifndef __CSV_READER_FACTORY_H
#define __CSV_READER_FACTORY_H 1

#include "TimeSeriesCsvReader.h"
#include <cctype>
#include <memory>
#include <stdexcept>
#include <string>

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
   * @throws std::invalid_argument if the format is not handled.
   */
  template <class Decimal>
  std::shared_ptr<TimeSeriesCsvReader<Decimal>>
  createTimeSeriesCsvReader(CsvFileFormatType format,
                            const std::string& fileName,
                            TimeFrame::Duration timeFrame,
                            TradingVolume::VolumeUnit volumeUnits,
                            const Decimal& tick)
  {
    using std::make_shared;
    switch (format)
      {
      case CsvFileFormatType::CSI_FUTURES:
        return make_shared<CSIErrorCheckingFuturesCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);

      case CsvFileFormatType::CSI_EXTENDED_FUTURES:
        return make_shared<CSIErrorCheckingExtendedFuturesCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);

      case CsvFileFormatType::TRADESTATION:
        if (timeFrame == TimeFrame::INTRADAY)
          return make_shared<TradeStationFormatCsvReader<Decimal>>(
            fileName, timeFrame, volumeUnits, tick);
        return make_shared<TradeStationErrorCheckingFormatCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);

      case CsvFileFormatType::PINNACLE:
        return make_shared<PinnacleErrorCheckingFormatCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);

      case CsvFileFormatType::PAL:
        return make_shared<PALFormatCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);

      case CsvFileFormatType::WEALTH_LAB:
        return make_shared<WealthLabCsvReader<Decimal>>(
          fileName, timeFrame, volumeUnits, tick);
      }
    throw std::invalid_argument("Unhandled CsvFileFormatType in factory");
  }

  /**
   * @brief Convenience: construct the appropriate reader, run readFile(),
   *        and return the loaded OHLCTimeSeries.
   *
   * Exceptions thrown by readFile() (e.g. TimeSeriesException for duplicate
   * timestamps, TimeSeriesEntryException for invalid OHLC relationships) are
   * NOT caught here. Callers that want format-specific diagnostics should
   * call createTimeSeriesCsvReader + readFile directly, or wrap this call in
   * their own try/catch.
   */
  template <class Decimal>
  std::shared_ptr<OHLCTimeSeries<Decimal>>
  loadOhlcTimeSeries(CsvFileFormatType format,
                     const std::string& fileName,
                     TimeFrame::Duration timeFrame,
                     TradingVolume::VolumeUnit volumeUnits,
                     const Decimal& tick)
  {
    auto reader = createTimeSeriesCsvReader<Decimal>(
      format, fileName, timeFrame, volumeUnits, tick);
    reader->readFile();
    return reader->getTimeSeries();
  }

} // namespace mkc_timeseries

#endif // __CSV_READER_FACTORY_H
