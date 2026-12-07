// PatternComparisonTest.cpp - palfilecompare's comparison, reports, statistics comparison and
// pattern-file writer (PatternComparison.h).

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "DiscoveredPattern.h"
#include "PalExportWriter.h"
#include "PalParseDriver.h"
#include "PatternComparison.h"

using namespace palfilecompare;
using namespace mkc_palsearch;
using Catch::Matchers::ContainsSubstring;
namespace fs = std::filesystem;

namespace
{
  /// A directory of its own, removed at the end of the test.
  struct TempDir
  {
    fs::path path;
    TempDir()
    {
      static std::atomic<int> counter{0};
      path = fs::temp_directory_path() /
             ("palfilecompare_test_" + std::to_string(::getpid()) + "_" + std::to_string(counter++));
      fs::create_directories(path);
    }
    ~TempDir() { fs::remove_all(path); }
  };

  std::string readFile(const fs::path& path)
  {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  std::vector<PALPatternPtr> parseFile(const fs::path& path)
  {
    mkc_palast::PalParseDriver driver(path.string());
    REQUIRE(driver.Parse() == 0);
    REQUIRE(driver.getPalStrategies());
    return patternsOf(*driver.getPalStrategies());
  }

  std::vector<PALPatternPtr> parseText(const std::string& text)
  {
    TempDir dir;
    const fs::path file = dir.path / "patterns.txt";
    std::ofstream(file, std::ios::binary) << text;
    return parseFile(file);
  }

  PricePoint C(std::uint32_t o) { return PricePoint{PriceField::Close, o}; }
  PricePoint H(std::uint32_t o) { return PricePoint{PriceField::High, o}; }
  PricePoint L(std::uint32_t o) { return PricePoint{PriceField::Low, o}; }

  /// A pattern record; `variant` picks one of several distinct condition chains.
  DiscoveredPattern record(Side side, int variant, std::uint32_t index = 1, std::uint32_t trades = 20,
                           std::uint32_t winHundredths = 7000, std::uint32_t cl = 2,
                           const std::string& target = "1.5", const std::string& stop = "1.25")
  {
    DiscoveredPattern p;
    p.sourceFile = "SPY_IS.txt";
    p.index = index;
    p.indexDate = IndexDate::fromValue(20200102);
    p.side = side;
    p.targetPercent = num::DefaultNumber(target);
    p.stopPercent = num::DefaultNumber(stop);
    const std::uint32_t v = static_cast<std::uint32_t>(variant);
    p.conditions = {{C(1 + v), C(2 + v)}, {C(2 + v), H(3 + v)}, {H(3 + v), L(4)}};
    p.trades = trades;
    p.winPercentHundredths = winHundredths;
    p.maxConsecutiveLosses = cl;
    return p;
  }

  std::string exportText(const std::vector<DiscoveredPattern>& records)
  {
    std::ostringstream out;
    PalExportWriter::write(out, records);
    return out.str();
  }

  std::vector<PALPatternPtr> parse(const std::vector<DiscoveredPattern>& records)
  {
    return parseText(exportText(records));
  }

  /// One long pattern block with the conditions given as text (any order, chain or not).
  std::string blockWithConditions(const std::string& conditions, std::uint32_t index = 1)
  {
    return "{File:SPY_IS.txt  Index:" + std::to_string(index) +
           "  Index Date:20200102  PL:70.00%  PS:30%  Trades:20  CL:2}\n\n" + conditions +
           "THEN BUY NEXT BAR ON THE OPEN WITH\n"
           "PROFIT TARGET AT ENTRY PRICE + 1.5 %\n"
           "AND STOP LOSS AT ENTRY PRICE - 1.25 %\n" +
           std::string(130, '-') + "\n \n";
  }

  std::string report(const ComparisonResult& r)
  {
    std::ostringstream out;
    printComparisonReport(out, r, "A.txt", "B.txt");
    return out.str();
  }
}

TEST_CASE("Matching: operator== semantics; the description is ignored, the condition order is not",
          "[palfilecompare]")
{
  const auto base = parse({record(Side::Long, 0)})[0];
  const auto otherDescription = parse({record(Side::Long, 0, 99, 31, 5500, 7)})[0];
  const auto otherTarget = parse({record(Side::Long, 0, 1, 20, 7000, 2, "1.6")})[0];
  const auto otherSide = parse({record(Side::Short, 0)})[0];

  CHECK(*base == *otherDescription);
  CHECK(matchKey(*base) == matchKey(*otherDescription));
  CHECK(matchKey(*base) != matchKey(*otherTarget));
  CHECK(matchKey(*base) != matchKey(*otherSide));

  // The same two conditions in the other order: not equal for operator==, so no match.
  const auto ab = parseText(PalExportWriter::formatFileHeader() +
                            blockWithConditions("IF CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"
                                                "AND OPEN OF 3 BARS AGO > CLOSE OF 4 BARS AGO\n"))[0];
  const auto ba = parseText(PalExportWriter::formatFileHeader() +
                            blockWithConditions("IF OPEN OF 3 BARS AGO > CLOSE OF 4 BARS AGO\n"
                                                "AND CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"))[0];
  CHECK_FALSE(*ab == *ba);
  CHECK(matchKey(*ab) != matchKey(*ba));
  CHECK(comparePatterns({ab}, {ba}).common.total == 0);
}

TEST_CASE("comparePatterns: common and unique patterns by side, recall both ways, and the report",
          "[palfilecompare]")
{
  // File 1: long 0, long 1, short 2. File 2: long 0 and short 2 (other descriptions), short 3.
  const auto file1 = parse({record(Side::Long, 0), record(Side::Long, 1), record(Side::Short, 2)});
  const auto file2 = parse({record(Side::Long, 0, 7, 25), record(Side::Short, 2, 8, 30), record(Side::Short, 3)});
  const ComparisonResult r = comparePatterns(file1, file2);

  CHECK(r.file1Patterns.total == 3);
  CHECK(r.file2Patterns.total == 3);
  CHECK(r.common.total == 2);
  CHECK(r.common.longs == 1);
  CHECK(r.common.shorts == 1);
  CHECK(r.file2Matched.total == 2);
  CHECK(r.uniqueToFile1.total == 1);
  CHECK(r.uniqueToFile1.longs == 1);
  CHECK(r.uniqueToFile2.total == 1);
  CHECK(r.uniqueToFile2.shorts == 1);
  REQUIRE(r.onlyInFile1.size() == 1);
  CHECK(r.onlyInFile1[0] == file1[1]);
  REQUIRE(r.onlyInFile2.size() == 1);
  CHECK(r.onlyInFile2[0] == file2[2]);
  REQUIRE(r.pairs.size() == 2);
  CHECK(r.pairs[0].file1 == file1[0]);
  CHECK(r.pairs[0].file2 == file2[0]);

  const std::string text = report(r);
  // The lines palfilecompare always printed ...
  CHECK_THAT(text, ContainsSubstring("File 1: A.txt\n  Total patterns: 3\n"));
  CHECK_THAT(text, ContainsSubstring("  Common patterns (exist in both files): 2\n"
                                     "  Patterns unique to file 1: 1\n"
                                     "  Patterns unique to file 2: 1\n"));
  CHECK_THAT(text, ContainsSubstring("Common patterns:\n  Long patterns:  1\n  Short patterns: 1\n"));
  CHECK_THAT(text, ContainsSubstring("Pattern overlap: 66.67%\n"));
  CHECK_THAT(text, ContainsSubstring("Jaccard similarity: 0.5000\n"));
  // ... and the new ones.
  CHECK_THAT(text, ContainsSubstring("  Distinct patterns: 3 (duplicates: 0)\n"));
  CHECK_THAT(text, ContainsSubstring("  File 2 contains 66.67% of file 1's patterns (long 50.00%, short 100.00%)\n"));
  CHECK_THAT(text, ContainsSubstring("  File 1 contains 66.67% of file 2's patterns (long 100.00%, short 50.00%)\n"));

  // A side a file does not have: n/a, not a division by zero.
  const std::string longsOnly = report(comparePatterns(parse({record(Side::Long, 0)}), parse({record(Side::Long, 0)})));
  CHECK_THAT(longsOnly, ContainsSubstring("File 2 contains 100.00% of file 1's patterns (long 100.00%, short n/a)"));
}

TEST_CASE("comparePatterns: duplicates are counted per occurrence, and reported", "[palfilecompare]")
{
  // File 1: A, A, B. File 2: A three times.
  const auto file1 = parse({record(Side::Long, 0, 1), record(Side::Long, 0, 2), record(Side::Long, 1)});
  const auto file2 = parse({record(Side::Long, 0, 5), record(Side::Long, 0, 6), record(Side::Long, 0, 7)});
  const ComparisonResult r = comparePatterns(file1, file2);

  CHECK(r.file1Distinct == 2);
  CHECK(r.file1Duplicates() == 1);
  CHECK(r.file2Distinct == 1);
  CHECK(r.file2Duplicates() == 2);
  CHECK(r.common.total == 2);         // both copies of A in file 1
  CHECK(r.uniqueToFile1.total == 1);  // B
  CHECK(r.file2Matched.total == 3);   // every copy of A in file 2
  CHECK(r.uniqueToFile2.total == 0);
  // The statistics comparison uses the first copy on each side.
  REQUIRE(r.pairs.size() == 1);
  CHECK(r.pairs[0].file1 == file1[0]);
  CHECK(r.pairs[0].file2 == file2[0]);
  CHECK_THAT(report(r), ContainsSubstring("  Distinct patterns: 1 (duplicates: 2)\n"));
}

TEST_CASE("comparePatterns gives the same result as comparing every pair", "[palfilecompare]")
{
  // Two files drawn from a small set of patterns, so there are many matches and duplicates.
  std::mt19937 rng(12345);
  auto draw = [&](std::size_t n) {
    std::vector<DiscoveredPattern> records;
    for (std::size_t i = 0; i < n; ++i)
      records.push_back(record(rng() % 2 ? Side::Long : Side::Short, static_cast<int>(rng() % 6),
                               static_cast<std::uint32_t>(i), 20, 7000, 2, rng() % 2 ? "1.5" : "2"));
    return parse(records);
  };
  const auto file1 = draw(150);
  const auto file2 = draw(120);
  const ComparisonResult r = comparePatterns(file1, file2);

  auto hasMatch = [](const PALPatternPtr& p, const std::vector<PALPatternPtr>& in) {
    for (const auto& q : in)
      if (*p == *q)
        return true;
    return false;
  };
  auto distinct = [](const std::vector<PALPatternPtr>& v) {
    std::size_t n = 0;
    for (std::size_t i = 0; i < v.size(); ++i)
      {
        bool seen = false;
        for (std::size_t j = 0; j < i && !seen; ++j)
          seen = *v[j] == *v[i];
        n += !seen;
      }
    return n;
  };
  std::size_t common = 0, matched2 = 0;
  for (const auto& p : file1)
    common += hasMatch(p, file2);
  for (const auto& q : file2)
    matched2 += hasMatch(q, file1);

  CHECK(r.common.total == common);
  CHECK(r.uniqueToFile1.total == file1.size() - common);
  CHECK(r.file2Matched.total == matched2);
  CHECK(r.uniqueToFile2.total == file2.size() - matched2);
  CHECK(r.file1Distinct == distinct(file1));
  CHECK(r.file2Distinct == distinct(file2));
  CHECK(common > 0);
  CHECK(r.file1Duplicates() > 0);
}

TEST_CASE("writePatternFile: PAL's export format, parsed again to the same patterns", "[palfilecompare]")
{
  TempDir dir;
  const std::vector<DiscoveredPattern> records = {record(Side::Long, 0, 5, 42, 7619, 4),
                                                  record(Side::Short, 1, 133, 29, 7241, 2, "1.197429", "1.211169")};
  const auto patterns = parse(records);

  SECTION("chain patterns: written exactly as PalExportWriter writes them")
  {
    const fs::path file = dir.path / "only.txt";
    const WriteResult w = writePatternFile(file, patterns);
    CHECK(w.written == 2);
    CHECK(w.fallback == 0);
    CHECK(readFile(file) == exportText(records));

    const auto back = parseFile(file);
    REQUIRE(back.size() == 2);
    for (std::size_t i = 0; i < 2; ++i)
      {
        CHECK(*back[i] == *patterns[i]);
        CHECK(back[i]->getPatternDescription()->getpatternIndex() == records[i].index);
        CHECK(back[i]->getPatternDescription()->numTrades() == records[i].trades);
      }
    // palfilecompare reads its own output: everything matches.
    CHECK(comparePatterns(patterns, back).common.total == 2);
  }

  SECTION("a pattern that is not a chain: LogPalPattern's format, still parsed to the same pattern")
  {
    const auto notChain = parseText(PalExportWriter::formatFileHeader() +
                                    blockWithConditions("IF CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"
                                                        "AND OPEN OF 3 BARS AGO > CLOSE OF 4 BARS AGO\n", 9))[0];
    const std::vector<PALPatternPtr> mixed = {patterns[0], notChain, patterns[1]};
    const fs::path file = dir.path / "mixed.txt";
    const WriteResult w = writePatternFile(file, mixed);
    CHECK(w.written == 3);
    CHECK(w.fallback == 1);

    const auto back = parseFile(file);
    REQUIRE(back.size() == 3);
    for (std::size_t i = 0; i < 3; ++i)
      CHECK(*back[i] == *mixed[i]);
    CHECK(back[1]->getPatternDescription()->getpatternIndex() == 9);
  }

  SECTION("a file that cannot be written")
  {
    CHECK_THROWS_AS(writePatternFile(dir.path / "missing" / "only.txt", patterns), std::runtime_error);
  }
}

TEST_CASE("compareStatistics: Trades and CL exactly, win % within the tolerance", "[palfilecompare]")
{
  // Five matched long/short pairs: equal; Trades differ; CL differs; win % 0.01 apart (long);
  // win % 0.02 apart (short).
  const auto file1 = parse({record(Side::Long, 0, 1, 20, 7000, 2), record(Side::Long, 1, 2, 20, 7000, 2),
                            record(Side::Short, 2, 3, 20, 7000, 2), record(Side::Long, 3, 4, 20, 7000, 2),
                            record(Side::Short, 4, 5, 20, 7000, 2)});
  const auto file2 = parse({record(Side::Long, 0, 1, 20, 7000, 2), record(Side::Long, 1, 2, 21, 7000, 2),
                            record(Side::Short, 2, 3, 20, 7000, 3), record(Side::Long, 3, 4, 20, 7001, 2),
                            record(Side::Short, 4, 5, 20, 6998, 2)});
  const ComparisonResult r = comparePatterns(file1, file2);
  REQUIRE(r.pairs.size() == 5);

  SECTION("exact (the default)")
  {
    const StatisticsComparison s = compareStatistics(r.pairs, decimal7(0));
    CHECK(s.agree.total == 1);
    CHECK(s.disagree.total == 4);
    CHECK(s.disagree.longs == 2);
    CHECK(s.disagree.shorts == 2);
    CHECK(s.tradesDiffer == 1);
    CHECK(s.consecutiveLossesDiffer == 1);
    CHECK(s.winPercentDiffers == 2);
  }
  SECTION("a tolerance of 0.01 percentage points accepts 0.01 but not 0.02")
  {
    const StatisticsComparison s = compareStatistics(r.pairs, decimal7("0.01"));
    CHECK(s.agree.total == 2);
    CHECK(s.agree.longs == 2);
    CHECK(s.winPercentDiffers == 1);
  }
  SECTION("a tolerance just below the gap rejects it")
  {
    CHECK(compareStatistics(r.pairs, decimal7("0.009")).winPercentDiffers == 2);
  }
  SECTION("a negative tolerance is an error")
  {
    CHECK_THROWS_AS(compareStatistics(r.pairs, decimal7("-0.01")), std::invalid_argument);
  }
  SECTION("the report and the differences file")
  {
    const StatisticsComparison s = compareStatistics(r.pairs, decimal7(0));
    std::ostringstream printed;
    printStatisticsReport(printed, s);
    CHECK_THAT(printed.str(), ContainsSubstring("Pairs compared: 5 (long 3, short 2)"));
    CHECK_THAT(printed.str(), ContainsSubstring("Win % tolerance: 0 percentage points (exact)"));
    CHECK_THAT(printed.str(), ContainsSubstring("Agree on all three: 1 (long 1, short 0)"));
    CHECK_THAT(printed.str(), ContainsSubstring("Disagree: 4 (long 2, short 2)"));

    std::ostringstream file;
    writeStatisticsDifferences(file, s);
    const std::string text = file.str();
    CHECK(std::count(text.begin(), text.end(), '\n') == 5);   // the header and four pairs
    CHECK_THAT(text, ContainsSubstring("Side\tTrades1\tWin%1\tCL1\tTrades2\tWin%2\tCL2\tDiffers"));
    CHECK_THAT(text, ContainsSubstring("Long\t20\t70\t2\t21\t70\t2\tTrades\t2\t20200102\t2\t20200102\t1.5\t1.25\tC2>C3 AND C3>H4 AND H4>L4\n"));
    CHECK_THAT(text, ContainsSubstring("Long\t20\t70\t2\t20\t70.01\t2\tWin%\t"));
    CHECK_THAT(text, ContainsSubstring("Short\t20\t70\t2\t20\t69.98\t2\tWin%\t"));
  }
}
