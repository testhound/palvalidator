// AstReaderTest.cpp - AstReader (discoveredPatternFromAst) is the inverse of AstBuilder and of the
// parser: a pattern read back writes the same export text. The round trip over PAL's own DIA and
// UNG exports is acceptance test 4 in PalExportRoundTripTest.cpp, which uses AstReader too.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <sstream>
#include <string>
#include <vector>

#include "AstBuilder.h"
#include "AstReader.h"
#include "PalAst.h"
#include "PalExportWriter.h"
#include "PalTestSupport.h"

using namespace mkc_palsearch;
using Catch::Matchers::ContainsSubstring;
using palsearch_test::parsePalText;

namespace
{
  PricePoint C(std::uint32_t o) { return PricePoint{PriceField::Close, o}; }
  PricePoint H(std::uint32_t o) { return PricePoint{PriceField::High, o}; }
  PricePoint L(std::uint32_t o) { return PricePoint{PriceField::Low, o}; }
  PricePoint O(std::uint32_t o) { return PricePoint{PriceField::Open, o}; }

  DiscoveredPattern makePattern(Side side, std::uint32_t winHundredths, std::uint64_t indexDate,
                                const std::string& target, const std::string& stop)
  {
    DiscoveredPattern p;
    p.sourceFile = "SPY_IS.txt";
    p.index = 17;
    p.indexDate = IndexDate::fromValue(indexDate);
    p.side = side;
    p.targetPercent = num::DefaultNumber(target);
    p.stopPercent = num::DefaultNumber(stop);
    p.conditions = {{H(2), O(2)}, {O(2), C(3)}, {C(3), L(2)}, {L(2), L(4)}};
    p.trades = 25;
    p.winPercentHundredths = winHundredths;
    p.maxConsecutiveLosses = 3;
    return p;
  }

  std::vector<DiscoveredPattern> samples()
  {
    return {
      makePattern(Side::Long, 7600, 20170215, "1.08202", "1.394308"),
      makePattern(Side::Long, 7813, 20180102, "2", "2.5"),
      makePattern(Side::Short, 6667, 20190311, "1.197429", "1.211169"),
      makePattern(Side::Short, 10000, 20170215093000ULL, "0.25", "0.3"),   // intraday, PL 0
    };
  }

  void requireSameRecord(const DiscoveredPattern& a, const DiscoveredPattern& b)
  {
    CHECK(a.sourceFile == b.sourceFile);
    CHECK(a.index == b.index);
    CHECK(a.indexDate.value() == b.indexDate.value());
    CHECK(a.side == b.side);
    CHECK(a.targetPercent == b.targetPercent);
    CHECK(a.stopPercent == b.stopPercent);
    CHECK(a.conditions == b.conditions);
    CHECK(a.trades == b.trades);
    CHECK(a.winPercentHundredths == b.winPercentHundredths);
    CHECK(a.maxConsecutiveLosses == b.maxConsecutiveLosses);
  }

  /// The one pattern of an export whose text is `block` (a description to the THEN clause).
  std::shared_ptr<PriceActionLabPattern> parseOne(const std::string& block)
  {
    auto system = parsePalText(PalExportWriter::formatFileHeader() + block);
    REQUIRE(system->getNumPatterns() == 1);
    return *system->allPatternsBegin();
  }

  std::string blockText(const std::string& description, const std::string& conditions)
  {
    return description + "\n\n" + conditions +
           "THEN BUY NEXT BAR ON THE OPEN WITH\n"
           "PROFIT TARGET AT ENTRY PRICE + 1.5 %\n"
           "AND STOP LOSS AT ENTRY PRICE - 1.25 %\n" +
           std::string(130, '-') + "\n \n";
  }

  const std::string kChain = "IF CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"
                             "AND CLOSE OF 2 BARS AGO > CLOSE OF 3 BARS AGO\n";
}

TEST_CASE("AstReader inverts AstBuilder", "[AstReader]")
{
  for (const auto& p : samples())
    {
      const DiscoveredPattern back = discoveredPatternFromAst(*AstBuilder().build(p));
      requireSameRecord(back, p);
      CHECK(back.profitFactor == 0.0);   // not in an export
      CHECK(PalExportWriter::formatPattern(back) == PalExportWriter::formatPattern(p));
    }
}

TEST_CASE("AstReader of the parsed writer text writes the same text", "[AstReader]")
{
  const auto patterns = samples();
  const std::string text = [&] {
    std::ostringstream out;
    PalExportWriter::write(out, patterns);
    return out.str();
  }();
  auto parsed = parsePalText(text);
  std::vector<DiscoveredPattern> back;
  for (auto it = parsed->allPatternsBegin(); it != parsed->allPatternsEnd(); ++it)
    back.push_back(discoveredPatternFromAst(**it));
  REQUIRE(back.size() == patterns.size());

  std::ostringstream rewritten;
  PalExportWriter::write(rewritten, back);
  CHECK(rewritten.str() == text);
}

TEST_CASE("AstReader: the conditions in the order written", "[AstReader]")
{
  const std::string desc = "{File:SPY_IS.txt  Index:3  Index Date:20200102  PL:60.00%  PS:40%  Trades:20  CL:2}";
  const auto p = discoveredPatternFromAst(*parseOne(blockText(desc, kChain)));
  REQUIRE(p.conditions.size() == 2);
  CHECK(p.conditions[0].lhs == C(1));
  CHECK(p.conditions[1].rhs == C(3));
  CHECK(p.winPercentHundredths == 6000);
}

TEST_CASE("AstReader rejects patterns PalExportWriter cannot reproduce", "[AstReader]")
{
  const std::string goodDesc =
    "{File:SPY_IS.txt  Index:3  Index Date:20200102  PL:60.00%  PS:40%  Trades:20  CL:2}";
  REQUIRE_NOTHROW(discoveredPatternFromAst(*parseOne(blockText(goodDesc, kChain))));

  SECTION("conditions that are not a chain")
  {
    const std::string notChain = "IF CLOSE OF 1 BARS AGO > CLOSE OF 2 BARS AGO\n"
                                 "AND OPEN OF 3 BARS AGO > CLOSE OF 4 BARS AGO\n";
    CHECK_THROWS_WITH(discoveredPatternFromAst(*parseOne(blockText(goodDesc, notChain))),
                      ContainsSubstring("chain"));
  }
  SECTION("PL and PS that do not add up to 100")
  {
    const std::string desc =
      "{File:SPY_IS.txt  Index:3  Index Date:20200102  PL:60.00%  PS:30%  Trades:20  CL:2}";
    CHECK_THROWS_WITH(discoveredPatternFromAst(*parseOne(blockText(desc, kChain))),
                      ContainsSubstring("add up to 100"));
  }
  SECTION("PL or PS with more than two decimals")
  {
    const std::string desc =
      "{File:SPY_IS.txt  Index:3  Index Date:20200102  PL:60.125%  PS:39.875%  Trades:20  CL:2}";
    CHECK_THROWS_WITH(discoveredPatternFromAst(*parseOne(blockText(desc, kChain))),
                      ContainsSubstring("two decimals"));
  }
}

TEST_CASE("percentHundredthsFromDecimal", "[AstReader]")
{
  CHECK(percentHundredthsFromDecimal(decimal7("76.19")) == 7619);
  CHECK(percentHundredthsFromDecimal(decimal7("24")) == 2400);
  CHECK(percentHundredthsFromDecimal(decimal7("0")) == 0);
  CHECK_THROWS(percentHundredthsFromDecimal(decimal7("1.005")));
  CHECK_THROWS(percentHundredthsFromDecimal(decimal7("-1")));
}
