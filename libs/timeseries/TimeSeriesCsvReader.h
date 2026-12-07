// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//

#ifndef MKC_CSVREADER_H_
#define MKC_CSVREADER_H_

#include <algorithm>
#include <cstddef>
#include <fstream>
#include <stdexcept>
#include <utility>
#include "TimeSeries.h"
#include <boost/date_time.hpp>
#include "DecimalConstants.h"
#include "csv.h"
#include "RoundingPolicies.h"

namespace mkc_timeseries
{
  using boost::posix_time::ptime;
  using boost::posix_time::time_duration;
  using boost::posix_time::duration_from_string;

  // ---------------------------------------------------------------------------
  // TimeSeriesCsvReader base class
  //
  // The RoundingPolicy template parameter selects how raw prices read from the
  // file are normalized before being added to the OHLC time series. Two
  // constructors are provided:
  //
  //   - The original (fileName, timeFrame, unitsOfVolume, minimumTick) form
  //     default-constructs the policy. Use this with stateless policies
  //     (NoRounding, TickRounding). Existing call sites continue to work.
  //
  //   - The new (..., minimumTick, policy) form accepts a constructed policy.
  //     Use this with stateful policies such as SecurityAttributesAwareRounding,
  //     which holds a SecurityAttributes pointer for the instrument.
  //
  // Concrete readers should always call normalizePrice(date, rawPrice) - the
  // bar's date is required so that contextual policies can apply the correct
  // historical tick grid (pre-2001 fractions, Rule 612, etc.). Parse the date
  // before parsing prices in each readFile() implementation.
  // ---------------------------------------------------------------------------

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class TimeSeriesCsvReader
  {
  public:
    /**
     * @brief Construct a reader with a default-constructed rounding policy.
     * Backward-compatible with all pre-existing call sites.
     */
    TimeSeriesCsvReader(const std::string& fileName,
                        TimeFrame::Duration timeFrame,
                        TradingVolume::VolumeUnit unitsOfVolume,
                        const Decimal& minimumTick)
      : mFileName(fileName),
        mTimeSeries(std::make_shared<OHLCTimeSeries<Decimal>>(timeFrame, unitsOfVolume)),
        mMinimumTick(minimumTick),
        mMinimumTickDiv2(minimumTick / DecimalConstants<Decimal>::DecimalTwo),
        mPolicy()
    {
      std::ifstream fin(mFileName);
      if (!fin.is_open())
        throw std::runtime_error("Cannot open file: " + mFileName);
    }

    /**
     * @brief Construct a reader with a caller-supplied rounding policy instance.
     * Required for stateful policies such as SecurityAttributesAwareRounding.
     */
    TimeSeriesCsvReader(const std::string& fileName,
                        TimeFrame::Duration timeFrame,
                        TradingVolume::VolumeUnit unitsOfVolume,
                        const Decimal& minimumTick,
                        RoundingPolicy<Decimal> policy)
      : mFileName(fileName),
        mTimeSeries(std::make_shared<OHLCTimeSeries<Decimal>>(timeFrame, unitsOfVolume)),
        mMinimumTick(minimumTick),
        mMinimumTickDiv2(minimumTick / DecimalConstants<Decimal>::DecimalTwo),
        mPolicy(std::move(policy))
    {
      std::ifstream fin(mFileName);
      if (!fin.is_open())
        throw std::runtime_error("Cannot open file: " + mFileName);
    }

    TimeSeriesCsvReader(const TimeSeriesCsvReader& rhs)
      : mFileName(rhs.mFileName),
        mTimeSeries(rhs.mTimeSeries),
        mMinimumTick(rhs.mMinimumTick),
        mMinimumTickDiv2(rhs.mMinimumTickDiv2),
        mPolicy(rhs.mPolicy),
        mRepairTolerance(rhs.mRepairTolerance),
        mRepairedBars(rhs.mRepairedBars)
    {}

    TimeSeriesCsvReader& operator=(const TimeSeriesCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      mFileName        = rhs.mFileName;
      mTimeSeries      = rhs.mTimeSeries;
      mMinimumTick     = rhs.mMinimumTick;
      mMinimumTickDiv2 = rhs.mMinimumTickDiv2;
      mPolicy          = rhs.mPolicy;
      mRepairTolerance = rhs.mRepairTolerance;
      mRepairedBars    = rhs.mRepairedBars;

      return *this;
    }

    virtual ~TimeSeriesCsvReader() {}

    const std::string& getFileName() const
    {
      return mFileName;
    }

    const TimeFrame::Duration getTimeFrame() const
    {
      return mTimeSeries->getTimeFrame();
    }

    const Decimal& getTick() const
    {
      return mMinimumTick;
    }

    void addEntry(OHLCTimeSeriesEntry<Decimal>&& entry)
    {
      mTimeSeries->addEntry(std::move(entry));
    }

    std::shared_ptr<OHLCTimeSeries<Decimal>> getTimeSeries()
    {
      return mTimeSeries;
    }

    /**
     * @brief Repair bars whose OHLC order is broken by less than `tolerance` (0, the default,
     *        repairs nothing).
     *
     * Adjusted data sometimes puts a bar's low a few millionths above its close, or its high just
     * below its open (dividend-adjustment residue). Such a bar is widened: high becomes the largest
     * of its four prices and low the smallest; open and close are kept. A bar broken by
     * `tolerance` or more stays an error: TimeSeriesEntryException, in every format. (Without the
     * repair, the error-checking readers - CSI, CSI extended, TradeStation daily, Pinnacle - skip
     * such a bar with an "OHLC Error" message, as they always have.) Set before readFile().
     */
    void setOhlcRepairTolerance(const Decimal& tolerance)
    {
      mRepairTolerance = tolerance;
    }

    /// The number of bars readFile() repaired.
    std::size_t getRepairedBarCount() const
    {
      return mRepairedBars;
    }

    virtual void readFile() = 0;

  protected:
    /**
     * @brief Normalize a raw price via the configured rounding policy.
     *
     * Called by every concrete reader after parsing the bar's date. The date
     * is required because contextual policies (e.g. SecurityAttributesAwareRounding)
     * use it to select the correct historical tick grid.
     */
    Decimal normalizePrice(const boost::gregorian::date& d, const Decimal& price)
    {
      return mPolicy.round(d, price, mMinimumTick, mMinimumTickDiv2);
    }

    /// True once setOhlcRepairTolerance set a positive tolerance.
    bool ohlcRepairEnabled() const
    {
      return mRepairTolerance > DecimalConstants<Decimal>::DecimalZero;
    }

    /// Applies the OHLC repair (setOhlcRepairTolerance) to one bar; counts it if repaired.
    void repairBar(const Decimal& open, Decimal& high, Decimal& low, const Decimal& close)
    {
      if (!ohlcRepairEnabled())
        return;
      const Decimal top    = std::max(std::max(open, close), std::max(high, low));
      const Decimal bottom = std::min(std::min(open, close), std::min(high, low));
      if (top == high && bottom == low)
        return;
      const Decimal overshoot = std::max(top - high, low - bottom);
      if (overshoot < mRepairTolerance)
        {
          high = top;
          low = bottom;
          ++mRepairedBars;
        }
    }

    bool checkForErrors(boost::gregorian::date entryDate,
                        const Decimal& openPrice, const Decimal& highPrice,
                        const Decimal& lowPrice, const Decimal& closePrice)
    {
      bool errorFound = false;

      if (highPrice < openPrice)
      {
        errorFound = true;
        std::cout << std::string("OHLC Error: on - ")
                  + boost::gregorian::to_simple_string(entryDate)
                  + std::string(" high of ") + num::toString(highPrice)
                  + std::string(" is less than open of ") + num::toString(openPrice)
                  << std::endl;
      }

      if (highPrice < lowPrice)
      {
        errorFound = true;
        std::cout << std::string("OHLC Error: on - ")
                  + boost::gregorian::to_simple_string(entryDate)
                  + std::string(" high of ") + num::toString(highPrice)
                  + std::string(" is less than low of ") + num::toString(lowPrice)
                  << std::endl;
      }

      if (highPrice < closePrice)
      {
        errorFound = true;
        std::cout << std::string("OHLC Error: on - ")
                  + boost::gregorian::to_simple_string(entryDate)
                  + std::string(" high of ") + num::toString(highPrice)
                  + std::string(" is less than close of ") + num::toString(closePrice)
                  << std::endl;
      }

      if (lowPrice > openPrice)
      {
        errorFound = true;
        std::cout << std::string("OHLC Error: on - ")
                  + boost::gregorian::to_simple_string(entryDate)
                  + std::string(" low of ") + num::toString(lowPrice)
                  + std::string(" is greater than open of ") + num::toString(openPrice)
                  << std::endl;
      }

      if (lowPrice > closePrice)
      {
        errorFound = true;
        std::cout << std::string("OHLC Error: on - ")
                  + boost::gregorian::to_simple_string(entryDate)
                  + std::string(" low of ") + num::toString(lowPrice)
                  + std::string(" is greater than close of ") + num::toString(closePrice)
                  << std::endl;
      }

      return errorFound;
    }

  private:
    std::string mFileName;
    std::shared_ptr<OHLCTimeSeries<Decimal>> mTimeSeries;
    Decimal mMinimumTick;
    Decimal mMinimumTickDiv2;
    RoundingPolicy<Decimal> mPolicy;
    Decimal mRepairTolerance{DecimalConstants<Decimal>::DecimalZero};
    std::size_t mRepairedBars = 0;
  };

  // ===========================================================================
  // PALFormatCsvReader  - Price Action Lab CSV format
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class PALFormatCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    PALFormatCsvReader(const std::string& fileName,
                       TimeFrame::Duration timeFrame = TimeFrame::DAILY,
                       TradingVolume::VolumeUnit unitsOfVolume = TradingVolume::SHARES,
                       const Decimal& minimumTick = DecimalConstants<Decimal>::EquityTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    PALFormatCsvReader(const std::string& fileName,
                       TimeFrame::Duration timeFrame,
                       TradingVolume::VolumeUnit unitsOfVolume,
                       const Decimal& minimumTick,
                       RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    PALFormatCsvReader(const PALFormatCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    PALFormatCsvReader& operator=(const PALFormatCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~PALFormatCsvReader() {}

    void readFile()
    {
      // PAL format does not support intraday timeframes
      if (this->getTimeFrame() == TimeFrame::INTRADAY)
        throw std::runtime_error("PALFormatCsvReader does not support intraday timeframe");

      mCsvFile.set_header("Date", "Open", "High", "Low", "Close");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      boost::gregorian::date entryDate;

      while (mCsvFile.read_row(dateStamp, openString, highString, lowString, closeString))
      {
        // Parse date first so it can drive the rounding policy
        entryDate = boost::gregorian::from_undelimited_string(dateStamp);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        this->addEntry(OHLCTimeSeriesEntry<Decimal>(
            entryDate, openPrice, highPrice, lowPrice, closePrice,
            DecimalConstants<Decimal>::DecimalZero,
            this->getTimeFrame()));
      }
    }

  private:
    io::CSVReader<5> mCsvFile;
  };

  // ===========================================================================
  // CSIExtendedFuturesCsvReader  - CSI Extended Futures format
  //   Date, Open, High, Low, Close, Volume, Open Interest, Rollover date, Unadjusted Close
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class CSIExtendedFuturesCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    CSIExtendedFuturesCsvReader(const std::string& fileName,
                                TimeFrame::Duration timeFrame,
                                TradingVolume::VolumeUnit unitsOfVolume,
                                const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    CSIExtendedFuturesCsvReader(const std::string& fileName,
                                TimeFrame::Duration timeFrame,
                                TradingVolume::VolumeUnit unitsOfVolume,
                                const Decimal& minimumTick,
                                RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    CSIExtendedFuturesCsvReader(const CSIExtendedFuturesCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    CSIExtendedFuturesCsvReader& operator=(const CSIExtendedFuturesCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~CSIExtendedFuturesCsvReader() {}

    void readFile()
    {
      mCsvFile.set_header("Date", "Open", "High", "Low", "Close", "Vol", "OI", "RollDate", "UnAdjClose");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString, volString, OIString;
      std::string rollDateString, unadjustedCloseString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      while (mCsvFile.read_row(dateStamp, openString, highString, lowString, closeString,
                               volString, OIString, rollDateString, unadjustedCloseString))
      {
        entryDate = boost::gregorian::from_undelimited_string(dateStamp);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        this->addEntry(OHLCTimeSeriesEntry<Decimal>(
            entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
            this->getTimeFrame()));
      }
    }

  private:
    io::CSVReader<9> mCsvFile;
  };

  // ===========================================================================
  // CSIErrorCheckingExtendedFuturesCsvReader  - same format with soft validation
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class CSIErrorCheckingExtendedFuturesCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    CSIErrorCheckingExtendedFuturesCsvReader(const std::string& fileName,
                                             TimeFrame::Duration timeFrame,
                                             TradingVolume::VolumeUnit unitsOfVolume,
                                             const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    CSIErrorCheckingExtendedFuturesCsvReader(const std::string& fileName,
                                             TimeFrame::Duration timeFrame,
                                             TradingVolume::VolumeUnit unitsOfVolume,
                                             const Decimal& minimumTick,
                                             RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    CSIErrorCheckingExtendedFuturesCsvReader(const CSIErrorCheckingExtendedFuturesCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    CSIErrorCheckingExtendedFuturesCsvReader& operator=(const CSIErrorCheckingExtendedFuturesCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~CSIErrorCheckingExtendedFuturesCsvReader() {}

    void readFile()
    {
      mCsvFile.set_header("Date", "Open", "High", "Low", "Close", "Vol", "OI", "RollDate", "UnAdjClose");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString, volString, OIString;
      std::string rollDateString, unadjustedCloseString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      while (mCsvFile.read_row(dateStamp, openString, highString, lowString, closeString,
                               volString, OIString, rollDateString, unadjustedCloseString))
      {
        entryDate = boost::gregorian::from_undelimited_string(dateStamp);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        const bool errorResult = this->checkForErrors(entryDate, openPrice, highPrice,
                                                      lowPrice, closePrice);
        // With the OHLC repair on, a bar still broken is an error, as in every format.
        if (!errorResult || this->ohlcRepairEnabled())
        {
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
              this->getTimeFrame()));
        }
      }
    }

  private:
    io::CSVReader<9> mCsvFile;
  };

  // ===========================================================================
  // CSIFuturesCsvReader  - Date, Open, High, Low, Close, Volume, Open Interest
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class CSIFuturesCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    CSIFuturesCsvReader(const std::string& fileName,
                        TimeFrame::Duration timeFrame,
                        TradingVolume::VolumeUnit unitsOfVolume,
                        const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    CSIFuturesCsvReader(const std::string& fileName,
                        TimeFrame::Duration timeFrame,
                        TradingVolume::VolumeUnit unitsOfVolume,
                        const Decimal& minimumTick,
                        RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    CSIFuturesCsvReader(const CSIFuturesCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    CSIFuturesCsvReader& operator=(const CSIFuturesCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~CSIFuturesCsvReader() {}

    void readFile()
    {
      mCsvFile.set_header("Date", "Open", "High", "Low", "Close", "Vol", "OI");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString, volString, OIString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      while (mCsvFile.read_row(dateStamp, openString, highString, lowString, closeString,
                               volString, OIString))
      {
        entryDate = boost::gregorian::from_undelimited_string(dateStamp);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        this->addEntry(OHLCTimeSeriesEntry<Decimal>(
            entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
            this->getTimeFrame()));
      }
    }

  private:
    io::CSVReader<7> mCsvFile;
  };

  // ===========================================================================
  // CSIErrorCheckingFuturesCsvReader  - same format with soft validation
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class CSIErrorCheckingFuturesCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    CSIErrorCheckingFuturesCsvReader(const std::string& fileName,
                                     TimeFrame::Duration timeFrame,
                                     TradingVolume::VolumeUnit unitsOfVolume,
                                     const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    CSIErrorCheckingFuturesCsvReader(const std::string& fileName,
                                     TimeFrame::Duration timeFrame,
                                     TradingVolume::VolumeUnit unitsOfVolume,
                                     const Decimal& minimumTick,
                                     RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    CSIErrorCheckingFuturesCsvReader(const CSIErrorCheckingFuturesCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    CSIErrorCheckingFuturesCsvReader& operator=(const CSIErrorCheckingFuturesCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~CSIErrorCheckingFuturesCsvReader() {}

    void readFile()
    {
      mCsvFile.set_header("Date", "Open", "High", "Low", "Close", "Vol", "OI");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString, volString, OIString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      while (mCsvFile.read_row(dateStamp, openString, highString, lowString, closeString,
                               volString, OIString))
      {
        entryDate = boost::gregorian::from_undelimited_string(dateStamp);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        const bool errorResult = this->checkForErrors(entryDate, openPrice, highPrice,
                                                      lowPrice, closePrice);
        // With the OHLC repair on, a bar still broken is an error, as in every format.
        if (!errorResult || this->ohlcRepairEnabled())
        {
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
              this->getTimeFrame()));
        }
      }
    }

  private:
    io::CSVReader<7> mCsvFile;
  };

  // ===========================================================================
  // TradeStationFormatCsvReader  - TradeStation export, M/D/YYYY date format
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class TradeStationFormatCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    TradeStationFormatCsvReader(const std::string& fileName,
                                TimeFrame::Duration timeFrame,
                                TradingVolume::VolumeUnit unitsOfVolume,
                                const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationFormatCsvReader(const std::string& fileName,
                                TimeFrame::Duration timeFrame,
                                TradingVolume::VolumeUnit unitsOfVolume,
                                const Decimal& minimumTick,
                                RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationFormatCsvReader(const TradeStationFormatCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile),
        mDateParser(rhs.mDateParser)
    {}

    TradeStationFormatCsvReader& operator=(const TradeStationFormatCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      mDateParser = rhs.mDateParser;
      return *this;
    }

    ~TradeStationFormatCsvReader() {}

    void readFile()
    {
      if (this->getTimeFrame() != TimeFrame::INTRADAY)
        mCsvFile.read_header(io::ignore_extra_column, "Date", "Time", "Open", "High", "Low",
                             "Close", "Vol", "OI");
      else
        mCsvFile.read_header(io::ignore_extra_column, "Date", "Time", "Open", "High", "Low",
                             "Close", "Up", "Down");

      std::string dateStamp, timeString;
      std::string openString, highString, lowString, closeString;
      std::string volumeString, openInterestString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      time_duration barTime(0, 0, 0);
      boost::gregorian::date entryDate;

      std::string dateFormat("%m/%d/%YYYY");
      boost::date_time::special_values_parser<boost::gregorian::date, char> special_parser;

      int lineNo = 1;
      while (mCsvFile.read_row(dateStamp, timeString, openString, highString,
                               lowString, closeString,
                               volumeString, openInterestString))
      {
        // Parse date and time first so the rounding policy sees the bar's date
        entryDate = mDateParser.parse_date(dateStamp, dateFormat, special_parser);
        barTime   = duration_from_string(timeString);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volumeString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        this->addEntry(OHLCTimeSeriesEntry<Decimal>(
            ptime(entryDate, barTime),
            openPrice, highPrice, lowPrice, closePrice, volume,
            this->getTimeFrame()));
        ++lineNo;
      }

      if (lineNo == 1)
        throw std::runtime_error("No data rows found in file: " + this->getFileName());
    }

  private:
    io::CSVReader<8, io::trim_chars<' '>, io::double_quote_escape<',', '\"'>> mCsvFile;
    boost::date_time::format_date_parser<boost::gregorian::date, char> mDateParser;
  };

  // ===========================================================================
  // TradeStationErrorCheckingFormatCsvReader  - same with soft validation
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class TradeStationErrorCheckingFormatCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    TradeStationErrorCheckingFormatCsvReader(const std::string& fileName,
                                             TimeFrame::Duration timeFrame,
                                             TradingVolume::VolumeUnit unitsOfVolume,
                                             const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationErrorCheckingFormatCsvReader(const std::string& fileName,
                                             TimeFrame::Duration timeFrame,
                                             TradingVolume::VolumeUnit unitsOfVolume,
                                             const Decimal& minimumTick,
                                             RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationErrorCheckingFormatCsvReader(const TradeStationErrorCheckingFormatCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile),
        mDateParser(rhs.mDateParser)
    {}

    TradeStationErrorCheckingFormatCsvReader& operator=(const TradeStationErrorCheckingFormatCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      mDateParser = rhs.mDateParser;
      return *this;
    }

    ~TradeStationErrorCheckingFormatCsvReader() {}

    void readFile()
    {
      mCsvFile.read_header(io::ignore_extra_column, "Date", "Time", "Open", "High", "Low",
                           "Close", "Vol", "OI");

      std::string dateStamp, timeString;
      std::string openString, highString, lowString, closeString;
      std::string volumeString, openInterestString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      std::string dateFormat("%m/%d/%YYYY");
      boost::date_time::special_values_parser<boost::gregorian::date, char> special_parser;

      while (mCsvFile.read_row(dateStamp, timeString, openString, highString,
                               lowString, closeString,
                               volumeString, openInterestString))
      {
        entryDate = mDateParser.parse_date(dateStamp, dateFormat, special_parser);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volumeString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        const bool errorResult = this->checkForErrors(entryDate, openPrice, highPrice,
                                                      lowPrice, closePrice);
        // With the OHLC repair on, a bar still broken is an error, as in every format.
        if (!errorResult || this->ohlcRepairEnabled())
        {
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
              this->getTimeFrame()));
        }
      }
    }

  private:
    io::CSVReader<8, io::trim_chars<' '>, io::double_quote_escape<',', '\"'>> mCsvFile;
    boost::date_time::format_date_parser<boost::gregorian::date, char> mDateParser;
  };

  // ===========================================================================
  // TradeStationIndicator1CsvReader  - TradeStation with custom indicator column
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class TradeStationIndicator1CsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    TradeStationIndicator1CsvReader(const std::string& fileName,
                                    TimeFrame::Duration timeFrame,
                                    TradingVolume::VolumeUnit unitsOfVolume,
                                    const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationIndicator1CsvReader(const std::string& fileName,
                                    TimeFrame::Duration timeFrame,
                                    TradingVolume::VolumeUnit unitsOfVolume,
                                    const Decimal& minimumTick,
                                    RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    TradeStationIndicator1CsvReader(const TradeStationIndicator1CsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile),
        mDateParser(rhs.mDateParser)
    {}

    TradeStationIndicator1CsvReader& operator=(const TradeStationIndicator1CsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      mDateParser = rhs.mDateParser;
      return *this;
    }

    ~TradeStationIndicator1CsvReader() {}

    void readFile()
    {
      int lineNum = 1;

      mCsvFile.set_header("Date", "Time", "Open", "High", "Low",
                          "Close", "Vol", "OI", "Indicator1");

      std::string dateStamp, timeString;
      std::string openString, highString, lowString, closeString;
      std::string volumeString, openInterestString, indicator1String;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal indicator1;
      boost::gregorian::date entryDate;

      std::string dateFormat("%m/%d/%YYYY");
      boost::date_time::special_values_parser<boost::gregorian::date, char> special_parser;

      std::cout << "TradeStationIndicator1CsvReader.readFile" << std::endl << std::endl;

      while (mCsvFile.read_row(dateStamp, timeString, openString, highString,
                               lowString, closeString,
                               volumeString, openInterestString, indicator1String))
      {
        std::cout << "line num = " << lineNum << std::endl;

        entryDate  = mDateParser.parse_date(dateStamp, dateFormat, special_parser);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        indicator1 = num::fromString<Decimal>(indicator1String.c_str());

        std::cout << entryDate << ", " << openPrice << ", " << highPrice << ", "
                  << lowPrice << ", " << closePrice << ", " << indicator1 << std::endl;

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        this->addEntry(OHLCTimeSeriesEntry<Decimal>(
            entryDate, openPrice, highPrice, lowPrice, closePrice, indicator1,
            this->getTimeFrame()));
        ++lineNum;
      }
    }

  private:
    io::CSVReader<9, io::trim_chars<' '>, io::double_quote_escape<',', '\"'>> mCsvFile;
    boost::date_time::format_date_parser<boost::gregorian::date, char> mDateParser;
  };

  // ===========================================================================
  // WealthLabCsvReader
  //
  // Format (header + rows):
  //   Date/Time,Open,High,Low,Close,Volume
  //   5/30/2000,0.22578125,0.23463542,0.22473957,0.22890625,306210240
  //
  // Notes:
  //   - Date is US-style M/D/YYYY or MM/DD/YYYY (no zero-padding required).
  //   - Time is optional in the "Date/Time" column. For non-intraday timeframes
  //     the reader uses the date-only constructor (00:00) like other readers.
  //   - For intraday and when a time is present, the time is parsed.
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class WealthLabCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    WealthLabCsvReader(const std::string& fileName,
                       TimeFrame::Duration timeFrame = TimeFrame::DAILY,
                       TradingVolume::VolumeUnit unitsOfVolume = TradingVolume::SHARES,
                       const Decimal& minimumTick = DecimalConstants<Decimal>::EquityTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str())
    {}

    WealthLabCsvReader(const std::string& fileName,
                       TimeFrame::Duration timeFrame,
                       TradingVolume::VolumeUnit unitsOfVolume,
                       const Decimal& minimumTick,
                       RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str())
    {}

    WealthLabCsvReader(const WealthLabCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile)
    {}

    WealthLabCsvReader& operator=(const WealthLabCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      return *this;
    }

    ~WealthLabCsvReader() {}

    void readFile()
    {
      // Wealth-Lab files include a header row
      mCsvFile.read_header(io::ignore_extra_column,
                           "Date/Time", "Open", "High", "Low", "Close", "Volume");

      std::string dateTimeField;
      std::string openStr, highStr, lowStr, closeStr, volStr;

      while (mCsvFile.read_row(dateTimeField, openStr, highStr, lowStr, closeStr, volStr))
      {
        // Split "Date/Time" into date and (optional) time
        std::string datePart = dateTimeField;
        std::string timePart;
        if (auto sp = dateTimeField.find(' '); sp != std::string::npos)
        {
          datePart = dateTimeField.substr(0, sp);
          timePart = dateTimeField.substr(sp + 1);
        }

        // Parse US-style date (accepts M/D/YYYY and MM/DD/YYYY)
        const boost::gregorian::date d = boost::gregorian::from_us_string(datePart);

        // Now that the date is known, normalize prices through the policy
        const Decimal open  = this->normalizePrice(d, num::fromString<Decimal>(openStr.c_str()));
        Decimal high        = this->normalizePrice(d, num::fromString<Decimal>(highStr.c_str()));
        Decimal low         = this->normalizePrice(d, num::fromString<Decimal>(lowStr.c_str()));
        const Decimal close = this->normalizePrice(d, num::fromString<Decimal>(closeStr.c_str()));
        const Decimal vol   = num::fromString<Decimal>(volStr.c_str());
        this->repairBar(open, high, low, close);

        if (this->getTimeFrame() == TimeFrame::INTRADAY && !timePart.empty())
        {
          const boost::posix_time::time_duration td =
              boost::posix_time::duration_from_string(timePart);
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              boost::posix_time::ptime(d, td),
              open, high, low, close, vol,
              this->getTimeFrame()));
        }
        else
        {
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              d, open, high, low, close, vol,
              this->getTimeFrame()));
        }
      }
    }

  private:
    io::CSVReader<6, io::trim_chars<' '>, io::double_quote_escape<',', '\"'>> mCsvFile;
  };

  // ===========================================================================
  // PinnacleErrorCheckingFormatCsvReader  - Pinnacle format with soft validation
  // ===========================================================================

  template <class Decimal,
            template <class> class RoundingPolicy = NoRounding>
  class PinnacleErrorCheckingFormatCsvReader : public TimeSeriesCsvReader<Decimal, RoundingPolicy>
  {
  public:
    PinnacleErrorCheckingFormatCsvReader(const std::string& fileName,
                                         TimeFrame::Duration timeFrame,
                                         TradingVolume::VolumeUnit unitsOfVolume,
                                         const Decimal& minimumTick)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume, minimumTick),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    PinnacleErrorCheckingFormatCsvReader(const std::string& fileName,
                                         TimeFrame::Duration timeFrame,
                                         TradingVolume::VolumeUnit unitsOfVolume,
                                         const Decimal& minimumTick,
                                         RoundingPolicy<Decimal> policy)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(fileName, timeFrame, unitsOfVolume,
                                                     minimumTick, std::move(policy)),
        mCsvFile(fileName.c_str()),
        mDateParser(std::string("%m/%d/%YYYY"), std::locale("C"))
    {}

    PinnacleErrorCheckingFormatCsvReader(const PinnacleErrorCheckingFormatCsvReader& rhs)
      : TimeSeriesCsvReader<Decimal, RoundingPolicy>(rhs),
        mCsvFile(rhs.mCsvFile),
        mDateParser(rhs.mDateParser)
    {}

    PinnacleErrorCheckingFormatCsvReader& operator=(const PinnacleErrorCheckingFormatCsvReader& rhs)
    {
      if (this == &rhs)
        return *this;

      TimeSeriesCsvReader<Decimal, RoundingPolicy>::operator=(rhs);
      mCsvFile = rhs.mCsvFile;
      mDateParser = rhs.mDateParser;
      return *this;
    }

    ~PinnacleErrorCheckingFormatCsvReader() {}

    void readFile()
    {
      mCsvFile.set_header("Date", "Open", "High", "Low", "Close", "Vol", "OI");

      std::string dateStamp;
      std::string openString, highString, lowString, closeString;
      std::string volumeString, openInterestString;

      Decimal openPrice, highPrice, lowPrice, closePrice;
      Decimal volume;
      boost::gregorian::date entryDate;

      std::string dateFormat("%m/%d/%YYYY");
      boost::date_time::special_values_parser<boost::gregorian::date, char> special_parser;

      while (mCsvFile.read_row(dateStamp, openString, highString,
                               lowString, closeString,
                               volumeString, openInterestString))
      {
        entryDate = mDateParser.parse_date(dateStamp, dateFormat, special_parser);

        openPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(openString.c_str()));
        highPrice  = this->normalizePrice(entryDate, num::fromString<Decimal>(highString.c_str()));
        lowPrice   = this->normalizePrice(entryDate, num::fromString<Decimal>(lowString.c_str()));
        closePrice = this->normalizePrice(entryDate, num::fromString<Decimal>(closeString.c_str()));
        volume     = num::fromString<Decimal>(volumeString.c_str());

        this->repairBar(openPrice, highPrice, lowPrice, closePrice);
        const bool errorResult = this->checkForErrors(entryDate, openPrice, highPrice,
                                                      lowPrice, closePrice);
        // With the OHLC repair on, a bar still broken is an error, as in every format.
        if (!errorResult || this->ohlcRepairEnabled())
        {
          this->addEntry(OHLCTimeSeriesEntry<Decimal>(
              entryDate, openPrice, highPrice, lowPrice, closePrice, volume,
              this->getTimeFrame()));
        }
      }
    }

  private:
    io::CSVReader<7, io::trim_chars<' '>, io::double_quote_escape<',', '\"'>> mCsvFile;
    boost::date_time::format_date_parser<boost::gregorian::date, char> mDateParser;
  };

} // namespace mkc_timeseries

#endif // MKC_CSVREADER_H_