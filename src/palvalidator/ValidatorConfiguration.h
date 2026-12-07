// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//

#pragma once

#include <string>
#include <memory>
#include <exception>
#include <boost/date_time.hpp>
#include "Security.h"
#include "DateRange.h"
#include "PalAst.h"
#include "number.h"

namespace mkc_timeseries
{
  class ValidatorConfigurationException : public std::runtime_error
  {
  public:
  ValidatorConfigurationException(const std::string msg)
    : std::runtime_error(msg)
      {}

    ~ValidatorConfigurationException()
      {}
  };

  template <class Decimal>
  class ValidatorConfiguration
  {
  public:
    ValidatorConfiguration(std::shared_ptr<mkc_timeseries::Security<Decimal>> aSecurity,
			   std::shared_ptr<PriceActionLabSystem> patterns,
			   const DateRange& insampleDateRange,
			   const DateRange& oosDateRange)
      : mSecurity(aSecurity),
        mPricePatterns(patterns),
        mInsampleDateRange(insampleDateRange),
        mOosDateRange(oosDateRange)
    {}

    // Backward compatibility constructor with raw pointer - REMOVED
    // This constructor was causing memory corruption due to improper shared_ptr management

    ValidatorConfiguration (const ValidatorConfiguration& rhs)
      : mSecurity(rhs.mSecurity),
        mPricePatterns(rhs.mPricePatterns),
        mInsampleDateRange(rhs.mInsampleDateRange),
        mOosDateRange(rhs.mOosDateRange)
    {}

    ValidatorConfiguration<Decimal>&
    operator=(const ValidatorConfiguration<Decimal> &rhs)
    {
      if (this == &rhs)
        return *this;

      mSecurity = rhs.mSecurity;
      mPricePatterns = rhs.mPricePatterns;
      mInsampleDateRange = rhs.mInsampleDateRange;
      mOosDateRange = rhs.mOosDateRange;

      return *this;
    }

    ~ValidatorConfiguration()
    {}

    std::shared_ptr<Security<Decimal>> getSecurity() const
    {
      return mSecurity;
    }

    // New interface returning shared_ptr
    std::shared_ptr<PriceActionLabSystem> getPricePatterns() const
    {
      return mPricePatterns;
    }


    const DateRange& getInsampleDateRange() const
    {
      return mInsampleDateRange;
    }

    const DateRange& getOosDateRange() const
    {
      return mOosDateRange;
    }

  private:
    std::shared_ptr<Security<Decimal>> mSecurity;
    std::shared_ptr<PriceActionLabSystem> mPricePatterns;
    DateRange mInsampleDateRange;
    DateRange mOosDateRange;
  };

  /// The nine fields of a config CSV row. The legacy mode reads them from the config CSV; the
  /// settings mode (DESIGN.md 9.2) fills them from the settings file. Either way the configuration
  /// is built from them by buildValidatorConfiguration.
  struct ValidatorConfigurationFields
  {
    std::string tickerSymbol;
    std::string irFilePath;
    std::string historicDataFilePath;
    std::string historicDataFormat;
    std::string inSampleStartDate, inSampleEndDate;
    std::string oosStartDate, oosEndDate;
    std::string timeFrame;
  };

  /// Checks the dates and paths, loads the data and parses the IR file (what
  /// ValidatorConfigurationFileReader::readConfigurationFile does after reading its row).
  /// @throws ValidatorConfigurationException, SecurityAttributesFactoryException
  std::shared_ptr<ValidatorConfiguration<num::DefaultNumber>>
  buildValidatorConfiguration(const ValidatorConfigurationFields& fields);

  class ValidatorConfigurationFileReader
  {
    using Decimal = num::DefaultNumber;

  public:
    ValidatorConfigurationFileReader (const std::string& configurationFileName);
    ~ValidatorConfigurationFileReader()
      {}

    std::shared_ptr<ValidatorConfiguration<Decimal>> readConfigurationFile();

  private:
    std::string mConfigurationFileName;
  };
}

