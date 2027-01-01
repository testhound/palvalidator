#pragma once

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace palvalidator::holdout
{
  /**
   * @brief One read of a holdout: when, which period and patterns, and what it gave.
   *
   * A row of the holdout read log. Built once, then only read.
   *
   * @param time When the holdout was read, local time, YYYY-MM-DDTHH:MM:SS.
   * @param symbol The security's symbol.
   * @param dataContentHash The data file's FNV-1a 64 hash.
   * @param first The reserved period's first bar (YYYYMMDD or YYYYMMDDTHHMMSS).
   * @param last Its last bar, in the same form.
   * @param patternsHash The FNV-1a 64 hash of the meta-strategy's patterns (patternSetHash).
   * @param patternCount The meta-strategy's number of patterns.
   * @param tradeCount The meta-strategy's trades in the reserved period.
   * @param pValue The t-test's p-value, or nothing if it could not run.
   * @param annualizedReturn The observed annualized return, a fraction.
   * @param hurdle The hurdle, a fraction.
   * @param verdict "PASS", "FAIL" or "INSUFFICIENT DATA".
   */
  class HoldoutRead
  {
  public:
    /**
     * @brief Holds the read.
     * @param time When.
     * @param symbol The symbol.
     * @param dataContentHash The data file's hash.
     * @param first The first bar.
     * @param last The last bar.
     * @param patternsHash The patterns' hash.
     * @param patternCount The number of patterns.
     * @param tradeCount The number of trades.
     * @param pValue The p-value, if any.
     * @param annualizedReturn The annualized return.
     * @param hurdle The hurdle.
     * @param verdict The verdict's text.
     */
    HoldoutRead(std::string time, std::string symbol, std::string dataContentHash, std::string first,
                std::string last, std::string patternsHash, std::size_t patternCount, std::size_t tradeCount,
                std::optional<double> pValue, double annualizedReturn, double hurdle, std::string verdict);

    /** @brief When the holdout was read. @return Local time, YYYY-MM-DDTHH:MM:SS. */
    const std::string& getTime() const { return mTime; }
    /** @brief The security's symbol. @return The symbol. */
    const std::string& getSymbol() const { return mSymbol; }
    /** @brief The data file's hash. @return 16 hex digits. */
    const std::string& getDataContentHash() const { return mDataContentHash; }
    /** @brief The reserved period's first bar. @return As the settings file writes it. */
    const std::string& getFirst() const { return mFirst; }
    /** @brief The reserved period's last bar. @return As the settings file writes it. */
    const std::string& getLast() const { return mLast; }
    /** @brief The meta-strategy's patterns' hash. @return 16 hex digits. */
    const std::string& getPatternsHash() const { return mPatternsHash; }
    /** @brief The meta-strategy's number of patterns. @return The count. */
    std::size_t getPatternCount() const { return mPatternCount; }
    /** @brief The trades in the reserved period. @return The count. */
    std::size_t getTradeCount() const { return mTradeCount; }
    /** @brief The t-test's p-value. @return It, or nothing if the test could not run. */
    const std::optional<double>& getPValue() const { return mPValue; }
    /** @brief The observed annualized return. @return A fraction. */
    double getAnnualizedReturn() const { return mAnnualizedReturn; }
    /** @brief The hurdle. @return A fraction. */
    double getHurdle() const { return mHurdle; }
    /** @brief The verdict. @return "PASS", "FAIL" or "INSUFFICIENT DATA". */
    const std::string& getVerdict() const { return mVerdict; }

    /**
     * @brief Whether this read used any bar of a period of the same security.
     *
     * A date (YYYYMMDD) covers the whole day, so dates and date-times compare correctly.
     * @param symbol The security's symbol.
     * @param first The period's first bar.
     * @param last The period's last bar.
     * @return true if the symbols are equal and the periods overlap.
     */
    bool overlaps(const std::string& symbol, const std::string& first, const std::string& last) const;

  private:
    std::string mTime;
    std::string mSymbol;
    std::string mDataContentHash;
    std::string mFirst;
    std::string mLast;
    std::string mPatternsHash;
    std::size_t mPatternCount;
    std::size_t mTradeCount;
    std::optional<double> mPValue;
    double mAnnualizedReturn;
    double mHurdle;
    std::string mVerdict;
  };

  /**
   * @brief The record of every read of a holdout (pal-validation-pipeline-assessment.md,
   *        section 3.1: "A holdout that is read, acted on and read again is no longer a holdout.
   *        Record each use.").
   *
   * A tab-separated text file next to the settings file, one row per read, with a header line
   * starting with '#'. Before a holdout is read, findEarlierReads() lists the reads that used any
   * of its bars; after, record() appends the new read. A later read is still made, but reported
   * as no longer unbiased.
   *
   * The log only sees reads made through this settings file's directory.
   *
   * @param file The log file; it need not exist yet.
   */
  class HoldoutReadLog
  {
  public:
    /// The header line.
    static const char* const kHeader;

    /**
     * @brief Names the log.
     * @param file The log file.
     */
    explicit HoldoutReadLog(std::filesystem::path file);

    /**
     * @brief The log file.
     * @return Its path.
     */
    const std::filesystem::path& getFile() const { return mFile; }

    /**
     * @brief The earlier reads that used any bar of a period of the same security.
     * @param symbol The security's symbol.
     * @param first The period's first bar.
     * @param last The period's last bar.
     * @return The reads, in the order they were made; empty if the log does not exist.
     * @throws std::runtime_error if the log exists but cannot be read or a row is malformed.
     */
    std::vector<HoldoutRead> findEarlierReads(const std::string& symbol, const std::string& first,
                                              const std::string& last) const;

    /**
     * @brief Appends a read, writing the header first if the log is new.
     * @param read The read.
     * @throws std::runtime_error if the log cannot be written.
     */
    void record(const HoldoutRead& read) const;

  private:
    std::filesystem::path mFile;
  };

  /**
   * @brief The FNV-1a 64 hash of a text.
   * @param text The text.
   * @return 16 lowercase hex digits.
   */
  std::string fnv1a64Hex(const std::string& text);

  /**
   * @brief The hash that identifies a set of patterns, whatever their order: fnv1a64Hex of the
   *        patterns' texts, sorted and joined by newlines.
   * @param patternTexts Each pattern's text.
   * @return 16 lowercase hex digits.
   */
  std::string patternSetHash(std::vector<std::string> patternTexts);

  /**
   * @brief The local time now, for a read's time column.
   * @return YYYY-MM-DDTHH:MM:SS.
   */
  std::string localTimeNow();
}
