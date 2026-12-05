// SearchCommandLine.h
//
// The palsearch command (DESIGN.md 9 step 7): parse the command line into a SearchCommand, load the
// in-sample data, run the search and write the PAL-format export(s) and the run summary.
//
// It lives in the library, not in src/palsearch/main.cpp, so the unit tests can run the whole
// command. See searchUsage() for the options.

#pragma once

#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "CsvReaderFactory.h"
#include "PriceMatrix.h"
#include "SearchConfiguration.h"
#include "SearchSummary.h"
#include "TimeFrame.h"

namespace mkc_palsearch
{
  /// A command-line error; the message is meant for the user, followed by the usage text.
  class CommandLineError : public std::invalid_argument
  {
  public:
    using std::invalid_argument::invalid_argument;
  };

  /// Where the in-sample bars come from.
  struct DataSource
  {
    std::string path;
    mkc_timeseries::CsvFileFormatType format = mkc_timeseries::CsvFileFormatType::PAL;
    mkc_timeseries::TimeFrame::Duration timeFrame = mkc_timeseries::TimeFrame::DAILY;

    /// If set, prices are rounded as palsetup does for this symbol (SecurityAttributes); otherwise
    /// they are used exactly as in the file. palsetup's in-sample file needs no symbol: it already
    /// holds the prices PAL searched.
    std::optional<std::string> symbol;

    /// In-sample period, inclusive; unset = the whole file.
    std::optional<boost::posix_time::ptime> first, last;
  };

  struct SearchCommand
  {
    DataSource data;
    std::string catalogFile;
    SearchConfiguration config;      ///< sourceFile defaults to the data file's name

    std::string outFile;             ///< both sides, long first ("" = none)
    std::string outLongFile;         ///< long side only
    std::string outShortFile;        ///< short side only
    std::string summaryFile;         ///< "" = standard output

    bool singleThreaded = false;     ///< run on the calling thread (inside an outer parallel loop)
    bool help = false;
  };

  /// @throws CommandLineError
  SearchCommand parseSearchCommandLine(const std::vector<std::string>& args);

  std::string searchUsage();

  /// Loads the data source as a PriceMatrix (restricted to the in-sample period if one is given).
  /// @throws std::runtime_error if the file cannot be read or the period holds no bars
  PriceMatrix loadPrices(const DataSource& source);

  /// Runs the command: search, then write the exports and the summary. Returns the summary.
  /// Progress and the summary go to `log` unless a summary file is given.
  SearchSummary runSearchCommand(const SearchCommand& command, std::ostream& log);
} // namespace mkc_palsearch
