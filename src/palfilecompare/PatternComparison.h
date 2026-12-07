// PatternComparison.h - what palfilecompare computes, separated from the program so it can be
// unit tested (src/palfilecompare/test).
//
// Two patterns match when operator==(PriceActionLabPattern, PriceActionLabPattern) holds: the same
// side, target, stop, volatility and portfolio attributes and the same condition tree (in the same
// order). The description (File, Index, Index Date, PL, PS, Trades, CL) is not compared.
//
// Matching groups the patterns by matchKey(), a text key that is equal for patterns that are equal,
// and confirms every candidate with operator==, so the result is the same as comparing every pair.
// Patterns are counted per occurrence: a pattern that appears twice in a file counts twice.

#pragma once

#include <cstddef>
#include <filesystem>
#include <ostream>
#include <string>
#include <utility>
#include <vector>

#include "PalAst.h"

namespace palfilecompare
{
  /// A count split by side.
  struct SideCounts
  {
    std::size_t total = 0;
    std::size_t longs = 0;
    std::size_t shorts = 0;

    void add(bool isLong)
    {
      ++total;
      ++(isLong ? longs : shorts);
    }
  };

  /// A matched pattern: the first copy in file 1 and the first equal copy in file 2.
  struct MatchedPair
  {
    PALPatternPtr file1;
    PALPatternPtr file2;
  };

  struct ComparisonResult
  {
    SideCounts file1Patterns, file2Patterns;   ///< every occurrence
    std::size_t file1Distinct = 0, file2Distinct = 0;
    SideCounts common;          ///< file 1's patterns with a match in file 2
    SideCounts file2Matched;    ///< file 2's patterns with a match in file 1
    SideCounts uniqueToFile1, uniqueToFile2;
    std::vector<PALPatternPtr> onlyInFile1, onlyInFile2;   ///< in file order, every occurrence
    std::vector<MatchedPair> pairs;   ///< one per distinct matched pattern, in file 1's order

    std::size_t file1Duplicates() const { return file1Patterns.total - file1Distinct; }
    std::size_t file2Duplicates() const { return file2Patterns.total - file2Distinct; }
  };

  /// The patterns of a parsed file, in the order read.
  std::vector<PALPatternPtr> patternsOf(const PriceActionLabSystem& system);

  /// A key equal for patterns that operator== finds equal (side, target, stop, attributes, and the
  /// condition tree with its shape and order). An expression type operator== does not compare
  /// gives a key no other pattern has.
  std::string matchKey(const PriceActionLabPattern& pattern);

  ComparisonResult comparePatterns(const std::vector<PALPatternPtr>& file1,
                                   const std::vector<PALPatternPtr>& file2);

  /// The console report (file names without directories).
  void printComparisonReport(std::ostream& out, const ComparisonResult& result,
                             const std::string& file1Name, const std::string& file2Name);

  // ---------------------------------------------------------------------------------------------
  // Statistics of matched patterns (--compare-stats)

  /// The statistics a PAL export prints: Trades, the traded side's win % (PL for a long pattern,
  /// PS for a short one) and CL, the maximum run of consecutive losers.
  struct PatternStatistics
  {
    unsigned int trades = 0;
    decimal7 winPercent;
    unsigned int consecutiveLosses = 0;
  };

  PatternStatistics statisticsOf(const PriceActionLabPattern& pattern);

  struct StatisticsDifference
  {
    MatchedPair pair;
    bool trades = false, winPercent = false, consecutiveLosses = false;
  };

  struct StatisticsComparison
  {
    decimal7 winTolerance;
    SideCounts agree, disagree;
    std::size_t tradesDiffer = 0, winPercentDiffers = 0, consecutiveLossesDiffer = 0;
    std::vector<StatisticsDifference> differences;   ///< in the pairs' order
  };

  /// Compares Trades and CL exactly, and win % within winTolerance percentage points (0: equal).
  StatisticsComparison compareStatistics(const std::vector<MatchedPair>& pairs, const decimal7& winTolerance);

  void printStatisticsReport(std::ostream& out, const StatisticsComparison& stats);

  /// One line per disagreeing pair, after a header line naming the columns.
  void writeStatisticsDifferences(std::ostream& out, const StatisticsComparison& stats);

  /// A pattern's conditions on one line, e.g. "C3>C4 AND C4>C5" (O, H, L, C and the bar offset).
  std::string conditionsText(const PriceActionLabPattern& pattern);

  // ---------------------------------------------------------------------------------------------
  // Writing patterns (--unmatched-dir)

  struct WriteResult
  {
    std::size_t written = 0;
    std::size_t fallback = 0;   ///< written with LogPalPattern instead of PalExportWriter
  };

  /**
   * @brief Writes patterns as a PAL export, in order: PAL's exact format through AstReader and
   *        palsearch's PalExportWriter, or, for a pattern that format cannot hold (not a chain, a
   *        reference other than OPEN/HIGH/LOW/CLOSE, ...), LogPalPattern's format, which the parser
   *        also reads.
   * @throws std::runtime_error if the file cannot be written
   */
  WriteResult writePatternFile(const std::filesystem::path& path, const std::vector<PALPatternPtr>& patterns);
} // namespace palfilecompare
