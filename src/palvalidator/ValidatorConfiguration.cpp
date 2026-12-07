// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//

#include <boost/algorithm/string.hpp>
#include <boost/filesystem.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include "csv.h"
#include "ValidatorConfiguration.h"
#include "PalParseDriver.h"
#include "TimeFrameUtility.h"
#include "TimeSeriesEntry.h"
#include "TimeSeriesCsvReader.h"
#include "RoundingPolicies.h"
#include "SecurityAttributes.h"
#include "SecurityAttributesFactory.h"
#include "SecurityFactory.h"
#include <cstdio>
#include <iostream>
#include <utility>
#include "number.h"

using namespace boost::filesystem;

using Decimal = num::DefaultNumber;

namespace mkc_timeseries
{
  // ---------------------------------------------------------------------------
  // Internal helpers: load the historic data file with the appropriate
  // rounding policy for the instrument's asset class.
  //
  // The validator's config files use a different set of format strings than
  // CsvReaderFactory (and pick non-error-checking variants for CSI and
  // TradeStation, plus the TRADESTATIONINDICATOR1 format that the factory
  // doesn't represent). Rather than push validator-specific format strings
  // into the shared factory, we keep the format-to-reader mapping local but
  // make it policy-aware so equity dividend-adjustment artifacts get snapped
  // away before OHLC validation runs.
  // ---------------------------------------------------------------------------

  namespace {

    /// Construct the appropriate reader for the validator's format strings,
    /// templated on the rounding policy so the chosen policy threads through
    /// the reader's template parameters and constructor.
    ///
    /// Format strings recognized (case-insensitive):
    ///   PAL                     -> PALFormatCsvReader
    ///   TRADESTATION            -> TradeStationFormatCsvReader (non-error-checking)
    ///   INTRADAY::TRADESTATION  -> TradeStationFormatCsvReader (non-error-checking)
    ///   CSIEXTENDED             -> CSIExtendedFuturesCsvReader (non-error-checking)
    ///   CSI                     -> CSIFuturesCsvReader (non-error-checking)
    ///   TRADESTATIONINDICATOR1  -> TradeStationIndicator1CsvReader
    template <template <class> class RoundingPolicy>
    std::shared_ptr<TimeSeriesCsvReader<Decimal, RoundingPolicy>>
    createValidatorReader(const std::string& historicDataFilePath,
                          const std::string& dataFileFormatStr,
                          TimeFrame::Duration timeFrame,
                          TradingVolume::VolumeUnit unitsOfVolume,
                          const Decimal& tickValue,
                          RoundingPolicy<Decimal> policy)
    {
      const std::string upperCaseFormatStr = boost::to_upper_copy(dataFileFormatStr);

      if (upperCaseFormatStr == "PAL")
        return std::make_shared<PALFormatCsvReader<Decimal, RoundingPolicy>>(
          historicDataFilePath, timeFrame, unitsOfVolume, tickValue, std::move(policy));

      if (upperCaseFormatStr == "TRADESTATION" ||
          upperCaseFormatStr == "INTRADAY::TRADESTATION")
        return std::make_shared<TradeStationFormatCsvReader<Decimal, RoundingPolicy>>(
          historicDataFilePath, timeFrame, unitsOfVolume, tickValue, std::move(policy));

      if (upperCaseFormatStr == "CSIEXTENDED")
        return std::make_shared<CSIExtendedFuturesCsvReader<Decimal, RoundingPolicy>>(
          historicDataFilePath, timeFrame, unitsOfVolume, tickValue, std::move(policy));

      if (upperCaseFormatStr == "CSI")
        return std::make_shared<CSIFuturesCsvReader<Decimal, RoundingPolicy>>(
          historicDataFilePath, timeFrame, unitsOfVolume, tickValue, std::move(policy));

      if (upperCaseFormatStr == "TRADESTATIONINDICATOR1")
        return std::make_shared<TradeStationIndicator1CsvReader<Decimal, RoundingPolicy>>(
          historicDataFilePath, timeFrame, unitsOfVolume, tickValue, std::move(policy));

      throw ValidatorConfigurationException(
        "Historic data file format " + dataFileFormatStr + " not recognized");
    }

    /// Symbol-aware historic-data load for the validator.
    ///
    /// Looks up SecurityAttributes for the ticker, selects the appropriate
    /// rounding policy by asset class, constructs the format-specific
    /// reader, runs readFile(), and returns the loaded OHLC series.
    ///
    /// Policy selection mirrors CsvReaderFactory::loadOhlcTimeSeriesForSymbol:
    ///   - isEquitySecurity() == true  -> SplitAdjustedEquityRounding
    ///   - isEquitySecurity() == false -> FuturesRounding
    ///
    /// There is no NoRounding fallback: the validator requires a registered
    /// instrument, and getSecurityAttributes throws SecurityAttributesFactoryException
    /// when the ticker is unknown. That exception propagates unchanged.
    std::shared_ptr<OHLCTimeSeries<Decimal>>
    loadHistoricDataFile(const std::string& tickerSymbol,
                         const std::string& historicDataFilePath,
                         const std::string& dataFileFormatStr,
                         TimeFrame::Duration timeFrame)
    {
      auto attrs = getSecurityAttributes<Decimal>(tickerSymbol);

      if (attrs->isEquitySecurity())
      {
        std::cout << "[Rounding] Using SplitAdjustedEquityRounding for symbol '"
                  << tickerSymbol << "' (equity, tick from SecurityAttributes: "
                  << attrs->getTick() << ")" << std::endl;

        auto reader = createValidatorReader<SplitAdjustedEquityRounding>(
          historicDataFilePath, dataFileFormatStr, timeFrame,
          attrs->getVolumeUnits(), attrs->getTick(),
          SplitAdjustedEquityRounding<Decimal>(attrs));
        reader->readFile();
        return reader->getTimeSeries();
      }

      std::cout << "[Rounding] Using FuturesRounding for symbol '"
                << tickerSymbol << "' (non-equity, tick from SecurityAttributes: "
                << attrs->getTick() << ")" << std::endl;

      auto reader = createValidatorReader<FuturesRounding>(
        historicDataFilePath, dataFileFormatStr, timeFrame,
        attrs->getVolumeUnits(), attrs->getTick(),
        FuturesRounding<Decimal>(attrs));
      reader->readFile();
      return reader->getTimeSeries();
    }

  } // anonymous namespace

  // ---------------------------------------------------------------------------
  // ValidatorConfigurationFileReader
  // ---------------------------------------------------------------------------

  ValidatorConfigurationFileReader::ValidatorConfigurationFileReader(const std::string& configurationFileName)
    : mConfigurationFileName(configurationFileName)
  {}

  std::shared_ptr<ValidatorConfiguration<Decimal>> ValidatorConfigurationFileReader::readConfigurationFile()
  {
    // Check if the file has a header row by reading the first line
    io::CSVReader<9> csvConfigFileCheck(mConfigurationFileName.c_str());
    char* firstLine = csvConfigFileCheck.next_line();
    bool hasHeader = false;
    if (firstLine) {
        std::string firstLineStr(firstLine);
        // Check if first line contains header keywords
        hasHeader = (firstLineStr.find("Symbol") != std::string::npos &&
                    firstLineStr.find("IRPath") != std::string::npos &&
                    firstLineStr.find("DataPath") != std::string::npos);
    }

    // Create the main CSV reader
    io::CSVReader<9> csvConfigFile(mConfigurationFileName.c_str());

    if (hasHeader) {
        csvConfigFile.read_header(io::ignore_no_column, "Symbol", "IRPath", "DataPath","FileFormat","ISDateStart",
                     "ISDateEnd", "OOSDateStart", "OOSDateEnd", "TimeFrame");
    } else {
        csvConfigFile.set_header("Symbol", "IRPath", "DataPath","FileFormat","ISDateStart",
                     "ISDateEnd", "OOSDateStart", "OOSDateEnd", "TimeFrame");
    }

    std::string tickerSymbol, palIRFilePathStr, historicDataFilePathStr, historicDataFormatStr;
    std::string inSampleStartDate, inSampleEndDate, oosStartDate, oosEndDate;
    std::string timeFrameStr;


    csvConfigFile.read_row (tickerSymbol, palIRFilePathStr, historicDataFilePathStr,
       historicDataFormatStr, inSampleStartDate, inSampleEndDate,
       oosStartDate, oosEndDate, timeFrameStr);

    return buildValidatorConfiguration(ValidatorConfigurationFields{
      tickerSymbol, palIRFilePathStr, historicDataFilePathStr, historicDataFormatStr,
      inSampleStartDate, inSampleEndDate, oosStartDate, oosEndDate, timeFrameStr});
  }

  std::shared_ptr<ValidatorConfiguration<Decimal>>
  buildValidatorConfiguration(const ValidatorConfigurationFields& fields)
  {
    const std::string& tickerSymbol = fields.tickerSymbol;
    const std::string& palIRFilePathStr = fields.irFilePath;
    const std::string& historicDataFilePathStr = fields.historicDataFilePath;
    const std::string& historicDataFormatStr = fields.historicDataFormat;
    const std::string& inSampleStartDate = fields.inSampleStartDate;
    const std::string& inSampleEndDate = fields.inSampleEndDate;
    const std::string& oosStartDate = fields.oosStartDate;
    const std::string& oosEndDate = fields.oosEndDate;
    const std::string& timeFrameStr = fields.timeFrame;


    // Parse dates - handle both YYYYMMDD (gregorian) and YYYYMMDDTHHMMSS (ptime) formats
    // Enforce format consistency - all dates must use the same format
    bool isInSamplePtimeFormat = (inSampleStartDate.length() > 8 || inSampleEndDate.length() > 8);
    bool isOosPtimeFormat = (oosStartDate.length() > 8 || oosEndDate.length() > 8);

    // Check for format consistency
    if (isInSamplePtimeFormat != isOosPtimeFormat) {
        throw ValidatorConfigurationException("ValidatorConfigurationFileReader::readConfigurationFile - Date format inconsistency: all dates must use either YYYYMMDD or YYYYMMDDTHHMMSS format");
    }

    // Check that within each date range, both dates use the same format
    if ((inSampleStartDate.length() > 8) != (inSampleEndDate.length() > 8)) {
        throw ValidatorConfigurationException("ValidatorConfigurationFileReader::readConfigurationFile - In-sample date format inconsistency: start and end dates must use the same format");
    }

    if ((oosStartDate.length() > 8) != (oosEndDate.length() > 8)) {
        throw ValidatorConfigurationException("ValidatorConfigurationFileReader::readConfigurationFile - Out-of-sample date format inconsistency: start and end dates must use the same format");
    }

    // NEW: Preserve ptime information when detected
    DateRange inSampleDates = [&]() {
        if (isInSamplePtimeFormat) {
            boost::posix_time::ptime ptimeStart = boost::posix_time::from_iso_string(inSampleStartDate);
            boost::posix_time::ptime ptimeEnd = boost::posix_time::from_iso_string(inSampleEndDate);
            return DateRange(ptimeStart, ptimeEnd);  // Preserves time precision
        } else {
            // Backward compatibility for gregorian dates
            boost::gregorian::date insampleDateStart = boost::gregorian::from_undelimited_string(inSampleStartDate);
            boost::gregorian::date insampleDateEnd = boost::gregorian::from_undelimited_string(inSampleEndDate);
            return DateRange(insampleDateStart, insampleDateEnd);
        }
    }();

    DateRange ooSampleDates = [&]() {
        if (isOosPtimeFormat) {
            boost::posix_time::ptime ptimeStart = boost::posix_time::from_iso_string(oosStartDate);
            boost::posix_time::ptime ptimeEnd = boost::posix_time::from_iso_string(oosEndDate);
            return DateRange(ptimeStart, ptimeEnd);  // Preserves time precision
        } else {
            // Backward compatibility for gregorian dates
            boost::gregorian::date oosDateStart = boost::gregorian::from_undelimited_string(oosStartDate);
            boost::gregorian::date oosDateEnd = boost::gregorian::from_undelimited_string(oosEndDate);
            return DateRange(oosDateStart, oosDateEnd);
        }
    }();

    if (ooSampleDates.getFirstDateTime() <= inSampleDates.getLastDateTime())
      throw ValidatorConfigurationException("ValidatorConfigurationFileReader::readConfigurationFile - OOS start date starts before insample end date");

    boost::filesystem::path irFilePath (palIRFilePathStr);

    if (!exists (irFilePath))
      throw ValidatorConfigurationException("PAL IR path " +irFilePath.string() +" does not exist");

    boost::filesystem::path historicDataFilePath (historicDataFilePathStr);
    if (!exists (historicDataFilePath))
      throw ValidatorConfigurationException("Historic data file path " +historicDataFilePath.string() +" does not exist");



    TimeFrame::Duration backTestingTimeFrame = getTimeFrameFromString(timeFrameStr);

    // Load the historic data file with the appropriate rounding policy for
    // the instrument's asset class. The reader is hidden inside this helper;
    // we work with the OHLCTimeSeries directly from here on.
    auto timeSeries = loadHistoricDataFile(tickerSymbol,
                                           historicDataFilePathStr,
                                           historicDataFormatStr,
                                           backTestingTimeFrame);

    auto security = SecurityFactory<Decimal>::createSecurity(tickerSymbol, timeSeries);

    // Validate that the in-sample start time is not too far before the time series start
    boost::posix_time::ptime timeSeriesStartDateTime = timeSeries->getFirstDateTime();
    if (inSampleDates.getFirstDateTime() < timeSeriesStartDateTime)
      {
        boost::posix_time::time_duration timeBetween = timeSeriesStartDateTime - inSampleDates.getFirstDateTime();

        // Calculate maximum allowed gap based on the time series interval
        boost::posix_time::time_duration maxAllowedGap;
        if (backTestingTimeFrame == TimeFrame::INTRADAY && timeSeries->getNumEntries() >= 2) {
            // For intraday data, use the actual interval and allow up to 10 intervals worth of gap
            try {
                boost::posix_time::time_duration interval = timeSeries->getIntradayTimeFrameDuration();
                maxAllowedGap = interval * 10;  // Allow up to 10 intervals
            } catch (const std::exception&) {
                // Fallback to 10 days if interval calculation fails
                maxAllowedGap = boost::posix_time::hours(240);
            }
        } else {
            // For EOD data or when interval can't be determined, use 10 days
            maxAllowedGap = boost::posix_time::hours(240);
        }

        if (timeBetween > maxAllowedGap)
          {
            std::string inSampleDateStr = boost::posix_time::to_simple_string(inSampleDates.getFirstDateTime());
            std::string timeSeriesDateStr = boost::posix_time::to_simple_string(timeSeriesStartDateTime);

            throw ValidatorConfigurationException (std::string("Time gap between configuration file IS start time of ") +inSampleDateStr +std::string(" and TimeSeries start time of ") +timeSeriesDateStr +std::string(" is greater than allowed maximum"));
          }
      }

    // Constructor driver (facade) that will parse the IR and return
    // and AST representation
    mkc_palast::PalParseDriver driver (irFilePath.string());

    // Read the IR file

    driver.Parse();

    std::cout << "Parsing successfully completed." << std::endl << std::endl;
    auto system = driver.getPalStrategies();
    std::cout << "Total number IR patterns = " << system->getNumPatterns() << std::endl;
    std::cout << "Total long IR patterns = " << system->getNumLongPatterns() << std::endl;
    std::cout << "Total short IR patterns = " << system->getNumShortPatterns() << std::endl;

    // SIMPLIFIED: Constructor call without BackTester creation
    return std::make_shared<ValidatorConfiguration<Decimal>>(security, system, inSampleDates, ooSampleDates);
  }

}
