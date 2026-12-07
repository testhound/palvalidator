// PalExportRoundTripTest.cpp - DESIGN.md 6, acceptance tests 4 and 5 on the golden PAL exports.
//
//   Test 4 (writer round-trip): every parsed pattern, converted by AstReader
//          (discoveredPatternFromAst) and written by PalExportWriter, reproduces its export block
//          exactly, with PAL's occasional "DAYS AGO" normalised to "BARS AGO". The whole file is
//          reproduced too.
//   Test 5 (AST equivalence): AstBuilder's AST for each pattern equals the AST the parser built
//          from PAL's export, and equals the parse of the writer's own text (DESIGN.md 5.6).

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "AstBuilder.h"
#include "PalAst.h"
#include "PalExportFormat.h"
#include "PalExportWriter.h"
#include "PalTestSupport.h"

using namespace mkc_palsearch;
using palsearch_test::astDifference;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;

  std::string readFile(const std::string& path)
  {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  }

  std::string replaceAll(std::string s, const std::string& from, const std::string& to)
  {
    for (std::size_t pos = s.find(from); pos != std::string::npos; pos = s.find(from, pos + to.size()))
      s.replace(pos, from.size(), to);
    return s;
  }

  /// PAL's export text with DAYS AGO normalised, split into the file header and the pattern blocks
  /// (each ending with the separator and the one-space line).
  struct ExportText
  {
    std::string whole;
    std::string header;
    std::vector<std::string> blocks;
  };

  ExportText readExport(const std::string& path)
  {
    ExportText t;
    t.whole = replaceAll(readFile(path), " DAYS AGO", " BARS AGO");

    const std::string terminator = pal_export::separator() + "\n \n";
    std::size_t pos = t.whole.find(terminator);
    REQUIRE(pos != std::string::npos);
    t.header = t.whole.substr(0, pos + terminator.size());
    pos += terminator.size();
    while (pos < t.whole.size())
      {
        const std::size_t end = t.whole.find(terminator, pos);
        REQUIRE(end != std::string::npos);
        t.blocks.push_back(t.whole.substr(pos, end + terminator.size() - pos));
        pos = end + terminator.size();
      }
    return t;
  }

  struct RoundTrip
  {
    std::size_t patterns = 0;
    std::size_t blocksMatching = 0;     // test 4
    bool fileMatches = false;           // test 4, whole file
    std::size_t astMatchingPal = 0;     // test 5: AstBuilder vs parse of PAL's export
    std::size_t astMatchingWriter = 0;  // test 5: AstBuilder vs parse of the writer's text
    std::vector<std::string> mismatches;
  };

  RoundTrip roundTrip(const std::string& exportFile)
  {
    const std::string path = kFixtureDir + "/" + exportFile;
    const ExportText pal = readExport(path);
    auto parsed = palsearch_test::parsePalFile(path);

    RoundTrip r;
    std::vector<DiscoveredPattern> discovered;
    for (auto it = parsed->allPatternsBegin(); it != parsed->allPatternsEnd(); ++it)
      discovered.push_back(palsearch_test::discoveredFromAst(**it));
    r.patterns = discovered.size();
    REQUIRE(pal.blocks.size() == r.patterns);
    REQUIRE(pal.header == PalExportWriter::formatFileHeader());

    // Test 4
    std::ostringstream written;
    PalExportWriter::write(written, discovered);
    r.fileMatches = written.str() == pal.whole;
    for (std::size_t i = 0; i < r.patterns; ++i)
      {
        const std::string block = PalExportWriter::formatPattern(discovered[i]);
        if (block == pal.blocks[i])
          ++r.blocksMatching;
        else if (r.mismatches.size() < 5)
          r.mismatches.push_back("block " + std::to_string(i) + "\n--- PAL\n" + pal.blocks[i] +
                                 "--- writer\n" + block);
      }

    // Test 5
    auto built = AstBuilder().buildSystem(discovered);
    auto reparsed = palsearch_test::parsePalText(written.str());
    REQUIRE(built->getNumPatterns() == r.patterns);
    REQUIRE(reparsed->getNumPatterns() == r.patterns);

    auto b = built->allPatternsBegin();
    auto w = reparsed->allPatternsBegin();
    std::size_t i = 0;
    for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p, ++b, ++w, ++i)
      {
        const std::string vsPal = astDifference(**p, **b);
        const std::string vsWriter = astDifference(**w, **b);
        if (vsPal.empty())
          ++r.astMatchingPal;
        if (vsWriter.empty())
          ++r.astMatchingWriter;
        if ((!vsPal.empty() || !vsWriter.empty()) && r.mismatches.size() < 5)
          r.mismatches.push_back("AST " + std::to_string(i) + ": vs PAL [" + vsPal + "] vs writer [" +
                                 vsWriter + "]");
      }
    return r;
  }

  std::string report(const RoundTrip& r)
  {
    std::string s;
    for (const auto& m : r.mismatches)
      s += "\nMISMATCH " + m;
    return s;
  }
}

TEST_CASE("PAL export DIA: writer round-trip and AST equivalence (acceptance tests 4 and 5)",
          "[fixture][DIA]")
{
  const RoundTrip r = roundTrip("DIA_IR_1_1_Delay5.txt");
  INFO(report(r));
  REQUIRE(r.patterns == 12060);
  REQUIRE(r.blocksMatching == 12060);     // test 4
  REQUIRE(r.fileMatches);
  REQUIRE(r.astMatchingPal == 12060);     // test 5
  REQUIRE(r.astMatchingWriter == 12060);
}

TEST_CASE("PAL export UNG: writer round-trip and AST equivalence (acceptance tests 4 and 5)",
          "[fixture][UNG]")
{
  const RoundTrip r = roundTrip("UNG_Patterns_1_1_Delay5.txt");
  INFO(report(r));
  REQUIRE(r.patterns == 6240);
  REQUIRE(r.blocksMatching == 6240);      // test 4
  REQUIRE(r.fileMatches);
  REQUIRE(r.astMatchingPal == 6240);      // test 5
  REQUIRE(r.astMatchingWriter == 6240);
}
