// SearchCommandLine.h
//
// The palsearch command (DESIGN.md 9 step 7): parse the command line into a SearchCommand, load the
// in-sample data, run the search and write the PAL-format export(s) and the run summary.
//
// It lives in the library, not in src/palsearch/main.cpp, so the unit tests can run the whole
// command. See searchUsage() for the options.
//
// With --setup (DESIGN.md 9.1, step 9d) palsearch reads the whole data file and does what palsetup
// does, through libs/palsetup: loading as given, clean start, split (percentages or dates), and
// the bootstrapped target/stop and threshold. It then searches the in-sample bars (with their real
// times, also intraday) and writes the files palvalidator reads, as palsetup + PAL would: palsetup's
// validation files (config CSV, <SYM>_ALL.txt, ...), the settings file and <SYM>_IR.txt. Everything
// comes from the command line; palsearch never prompts.

#pragma once

#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include <boost/date_time/posix_time/posix_time.hpp>

#include "CsvReaderFactory.h"
#include "PalSetupTypes.h"
#include "PriceMatrix.h"
#include "ResourceLocator.h"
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

    /// The security (--symbol; unset: the file name's leading letters). It selects only the
    /// security's attributes: the tick for the OHLC repair and for --exit-prices tick. Prices are
    /// always used as given (DESIGN.md 5.11).
    std::optional<std::string> symbol;

    /// In-sample period, inclusive; unset = the whole file.
    std::optional<boost::posix_time::ptime> first, last;
  };

  /// --setup: compute the in-sample period, target, stop and threshold from the data (libs/palsetup).
  struct SetupSource
  {
    mkc_palsetup::SplitSpecification split;   ///< default: 60% / 40% / 0%
    int holdingPeriod = 1;
    int intradayMinutes = 0;                   ///< bar length; required for intraday data
    std::string targetMultiple = "1.0";        ///< 0.5, 1.0 or 2.0 x the base target (palsetup's .TRS files)
    bool searchLong = true;
    bool searchShort = true;
    std::string settingsFile;                  ///< "" = <SYM>_settings.json in Validation_Files
    /// Root of palsetup's <SYM>_Validation/... tree: the validation files palsetup writes, and the
    /// export of both searched sides as <SYM>_IR.txt in the Risk_Reward_* directory of the target
    /// multiple (the IR file the config CSV names). No PAL_Files: the search replaces PAL.
    std::string outputDir = ".";
    /// --output-dir was given: a relative --summary is under it, and without --summary the summary
    /// is also written to <outputDir>/<SYM>_search_summary.txt.
    bool outputDirGiven = false;
  };

  /**
   * @brief A parsed palsearch command line: everything runSearchCommand() needs.
   *
   * Built by parseSearchCommandLine(). With `setup` set (--setup) the in-sample period, target,
   * stop and threshold are computed from the data by libs/palsetup; otherwise `data` names the
   * in-sample bars and `config` already holds the targets, stops and thresholds given on the
   * command line.
   */
  struct SearchCommand
  {
    DataSource data;
    std::optional<SetupSource> setup;   ///< set: --setup
    std::string catalogFile;         ///< --catalog; "" = locateCatalog's lookup (DESIGN.md 9.3)
    /// The palsearch executable's directory (set by main, not by the command line): where the
    /// installed and build-tree catalogs are looked for. "" = only --catalog and PALSEARCH_CATALOG.
    std::string executableDir;
    SearchConfiguration config;      ///< sourceFile defaults to the data file's name

    std::string outFile;             ///< both sides, long first ("" = none)
    std::string outLongFile;         ///< long side only
    std::string outShortFile;        ///< short side only
    /// --summary, resolved: a relative path is under --output-dir when that is given. "" = standard
    /// output (and, with --setup --output-dir, also <outputDir>/<SYM>_search_summary.txt).
    std::string summaryFile;

    bool singleThreaded = false;     ///< run on the calling thread (inside an outer parallel loop)
    bool help = false;
  };

  /// @throws CommandLineError
  SearchCommand parseSearchCommandLine(const std::vector<std::string>& args);

  std::string searchUsage();

  /// The environment variable naming the catalog (lookup step 2).
  inline constexpr const char* kCatalogEnvironmentVariable = "PALSEARCH_CATALOG";

  /**
   * @brief The template catalog (DESIGN.md 9.3): --catalog, then PALSEARCH_CATALOG, then the
   *        installed file (<executable dir>/../share/palvalidator/pal_template_catalog.json), then the
   *        build-tree copy next to the executable.
   * @throws std::runtime_error if a named file does not exist, or if none is found (listing every
   *         place looked)
   */
  mkc_palsetup::LocatedResource locateCatalog(const SearchCommand& command);

  /// The in-sample prices, as given, and what the load repaired.
  struct LoadedPrices
  {
    PriceMatrix prices;
    std::size_t repairedBars = 0;          ///< bars whose OHLC order was repaired (whole file)
    num::DefaultNumber repairTolerance;    ///< a hundredth of the security's tick
  };

  /// Loads the data source as given (no rounding), repairing only bars whose OHLC order is broken
  /// by less than a hundredth of the security's tick (SecurityAttributes of the source's symbol,
  /// else the default EquityTick); restricted to the in-sample period if one is given.
  /// @throws std::runtime_error if the file cannot be read or the period holds no bars
  /// @throws mkc_timeseries::TimeSeriesEntryException for a bar broken by the tolerance or more
  LoadedPrices loadPricesAsGiven(const DataSource& source);

  /// loadPricesAsGiven(source).prices.
  PriceMatrix loadPrices(const DataSource& source);

  /// Runs the command: search, then write the exports and the summary. Returns the summary.
  /// Progress and the summary go to `log` unless a summary file is given.
  SearchSummary runSearchCommand(const SearchCommand& command, std::ostream& log);
} // namespace mkc_palsearch
