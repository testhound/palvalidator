#pragma once

#include <filesystem>
#include <string>
#include <utility>

#include "DateRange.h"

namespace palvalidator::holdout
{
  /**
   * @brief What a run with --holdout reads at the end (pal-validation-pipeline-assessment.md,
   *        section 3.1): the settings file's reserved period, and where each read is recorded.
   *
   * Built once in main() from the settings file, after the reserve has been checked (not empty,
   * after the out-of-sample period, inside the data), and passed to the bootstrap stage through
   * ValidationParameters. The holdout is read only if the level-0 meta-strategy passes out of
   * sample.
   *
   * @param dates The reserved period's first and last bar, as a date range.
   * @param firstText The reserved period's first bar, as the settings file writes it
   *        (YYYYMMDD or YYYYMMDDTHHMMSS).
   * @param lastText The reserved period's last bar, in the same form.
   * @param symbol The security's symbol.
   * @param dataContentHash The data file's FNV-1a 64 hash, as the settings file records it.
   * @param readLogFile The file each read of the holdout is recorded in (next to the settings file).
   */
  class HoldoutRequest
  {
  public:
    /**
     * @brief Holds the request.
     * @param dates The reserved period.
     * @param firstText Its first bar as text.
     * @param lastText Its last bar as text.
     * @param symbol The security's symbol.
     * @param dataContentHash The data file's hash.
     * @param readLogFile The read log's path.
     */
    HoldoutRequest(const mkc_timeseries::DateRange& dates, std::string firstText, std::string lastText,
                   std::string symbol, std::string dataContentHash, std::filesystem::path readLogFile)
      : mDates(dates),
        mFirstText(std::move(firstText)),
        mLastText(std::move(lastText)),
        mSymbol(std::move(symbol)),
        mDataContentHash(std::move(dataContentHash)),
        mReadLogFile(std::move(readLogFile))
    {
    }

    /**
     * @brief The reserved period.
     * @return Its date range.
     */
    const mkc_timeseries::DateRange& getDates() const { return mDates; }

    /**
     * @brief The reserved period's first bar as the settings file writes it.
     * @return YYYYMMDD or YYYYMMDDTHHMMSS.
     */
    const std::string& getFirstText() const { return mFirstText; }

    /**
     * @brief The reserved period's last bar as the settings file writes it.
     * @return YYYYMMDD or YYYYMMDDTHHMMSS.
     */
    const std::string& getLastText() const { return mLastText; }

    /**
     * @brief The security's symbol.
     * @return The symbol.
     */
    const std::string& getSymbol() const { return mSymbol; }

    /**
     * @brief The data file's FNV-1a 64 hash.
     * @return 16 lowercase hex digits.
     */
    const std::string& getDataContentHash() const { return mDataContentHash; }

    /**
     * @brief The file each read of the holdout is recorded in.
     * @return Its path.
     */
    const std::filesystem::path& getReadLogFile() const { return mReadLogFile; }

  private:
    mkc_timeseries::DateRange mDates;
    std::string mFirstText;
    std::string mLastText;
    std::string mSymbol;
    std::string mDataContentHash;
    std::filesystem::path mReadLogFile;
  };
}
