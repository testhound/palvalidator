// SearchSummary.h
//
// The run summary (DESIGN.md 4.1 F6c, F7): the settings, and per side the hypotheses tested,
// distinct rankings, eligible hypotheses and patterns, in total, per search mode and per delay,
// plus the runtime; then every pattern with its trades, win %, nominal profit factor, CL and time
// exits.
//
// The counts are in-sample diagnostics. Multiple-testing corrections in validation count the
// strategies tested out-of-sample, not these (DESIGN.md 8.8).

#pragma once

#include <cstddef>
#include <ostream>
#include <string>
#include <vector>

#include "PatternSearchEngine.h"
#include "SearchConfiguration.h"

namespace mkc_palsearch
{
  /**
   * @brief Everything the run summary prints: the settings, the inputs, the search result and the
   *        runtime.
   *
   * Filled by runSearchCommand() (SearchCommandLine.h) and written by writeSearchSummary(). A
   * client calling PatternSearchEngine directly can fill one to print the same report.
   */
  struct SearchSummary
  {
    SearchConfiguration config;
    std::string dataFile;
    std::string pricesLine;   ///< "prices: as given ...; OHLC order repaired on N bars ..." (DESIGN.md 5.11)
    std::string catalogFile;        ///< absolute path
    std::string catalogSource;      ///< "--catalog", "PALSEARCH_CATALOG", "installed", "next to the executable"
    std::string catalogHash;        ///< FNV-1a 64 of the file
    std::size_t catalogTemplates = 0;   ///< templates in the catalog
    std::size_t numTemplates = 0;   ///< templates of the searched modes
    std::size_t numBars = 0;
    std::string firstBar, lastBar;  ///< in-sample period searched
    std::string threads;            ///< e.g. "1 (calling thread)" or "32"
    std::vector<std::string> setupLines;   ///< --setup: symbol, clean start, split, settings file
    std::string summaryFile;        ///< the file the summary is written to; "" = standard output only
    double seconds = 0.0;
    SearchResult result;
  };

  /// Writes the summary as plain text: "key: value" lines and small tables.
  void writeSearchSummary(std::ostream& out, const SearchSummary& summary);
} // namespace mkc_palsearch
