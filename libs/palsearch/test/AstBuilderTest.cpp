// AstBuilderTest.cpp - AstBuilder builds the same AST the parser builds from the writer's text.

#include <catch2/catch_test_macros.hpp>

#include <sstream>
#include <string>
#include <vector>

#include "AstBuilder.h"
#include "AstResourceManager.h"
#include "PalAst.h"
#include "PalExportWriter.h"
#include "PalTestSupport.h"

using namespace mkc_palsearch;
using palsearch_test::astDifference;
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
      makePattern(Side::Long, 7600, 20170215, "1.08202", "1.394308"),    // PS "24": integer token
      makePattern(Side::Long, 7813, 20180102, "2", "2.5"),               // integer target
      makePattern(Side::Short, 6667, 20190311, "1.197429", "1.211169"),
      makePattern(Side::Short, 10000, 20170215093000ULL, "0.25", "0.3"), // intraday, PL "0"
    };
  }
}

TEST_CASE("AstBuilder output equals the parse of the writer's text", "[AstBuilder]")
{
  const auto patterns = samples();
  std::ostringstream text;
  PalExportWriter::write(text, patterns);

  auto parsed = parsePalText(text.str());
  auto built = AstBuilder().buildSystem(patterns);

  REQUIRE(parsed->getNumPatterns() == patterns.size());
  REQUIRE(built->getNumPatterns() == patterns.size());
  REQUIRE(built->getNumLongPatterns() == parsed->getNumLongPatterns());
  REQUIRE(built->getNumShortPatterns() == parsed->getNumShortPatterns());

  auto b = built->allPatternsBegin();
  for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p, ++b)
    {
      INFO("pattern Index Date " << (*p)->getIndexDate());
      REQUIRE(astDifference(**p, **b) == "");
    }
}

TEST_CASE("AstBuilder nests AND to the left, like the parser", "[AstBuilder]")
{
  auto pattern = AstBuilder().build(samples()[0]);

  // And(And(And(c1, c2), c3), c4)
  auto* top = dynamic_cast<AndExpr*>(pattern->getPatternExpression().get());
  REQUIRE(top != nullptr);
  REQUIRE(dynamic_cast<GreaterThanExpr*>(top->getRHS()) != nullptr);
  auto* mid = dynamic_cast<AndExpr*>(top->getLHS());
  REQUIRE(mid != nullptr);
  auto* low = dynamic_cast<AndExpr*>(mid->getLHS());
  REQUIRE(low != nullptr);
  auto* first = dynamic_cast<GreaterThanExpr*>(low->getLHS());
  REQUIRE(first != nullptr);
  REQUIRE(first->getLHS()->getReferenceType() == PriceBarReference::HIGH);
  REQUIRE(first->getLHS()->getBarOffset() == 2);
  REQUIRE(first->getRHS()->getReferenceType() == PriceBarReference::OPEN);
}

TEST_CASE("AstBuilder description, side and values", "[AstBuilder]")
{
  auto shortPattern = AstBuilder().build(samples()[3]);
  REQUIRE(shortPattern->isShortPattern());
  REQUIRE(shortPattern->getIndexDate() == 20170215093000ULL);
  REQUIRE(shortPattern->getProfitTargetAsDecimal() == num::DefaultNumber(std::string("0.25")));
  REQUIRE(shortPattern->getStopLossAsDecimal() == num::DefaultNumber(std::string("0.3")));

  auto desc = shortPattern->getPatternDescription();
  REQUIRE(desc->getFileName() == "SPY_IS.txt");
  REQUIRE(desc->getpatternIndex() == 17);
  REQUIRE(*desc->getPercentShort() == num::DefaultNumber(std::string("100")));
  REQUIRE(*desc->getPercentLong() == num::DefaultNumber(std::string("0")));
  REQUIRE(desc->numTrades() == 25);
  REQUIRE(desc->numConsecutiveLosses() == 3);
}

TEST_CASE("AstBuilder can share a resource manager", "[AstBuilder]")
{
  auto rm = std::make_shared<mkc_palast::AstResourceManager>();
  AstBuilder builder(rm);
  REQUIRE(builder.resourceManager() == rm);
  REQUIRE_THROWS_AS(AstBuilder(nullptr), std::invalid_argument);
}

TEST_CASE("AstBuilder rejects invalid patterns", "[AstBuilder]")
{
  DiscoveredPattern p = samples()[0];
  p.sourceFile = "BRK B_IS.txt";
  REQUIRE_THROWS_AS(AstBuilder().build(p), std::invalid_argument);
}

TEST_CASE("The AST comparison catches description-only differences", "[AstBuilder]")
{
  // PriceActionLabPattern::operator== ignores the description; astDifference must not.
  AstBuilder builder;
  const DiscoveredPattern base = samples()[0];
  auto a = builder.build(base);

  REQUIRE(astDifference(*a, *builder.build(base)) == "");

  DiscoveredPattern p = base;
  p.trades += 1;
  REQUIRE(astDifference(*a, *builder.build(p)) == "Trades");

  p = base;
  p.indexDate = IndexDate::fromValue(20170216);
  REQUIRE(astDifference(*a, *builder.build(p)) == "Index Date");

  p = base;
  p.winPercentHundredths = 7601;
  REQUIRE(astDifference(*a, *builder.build(p)) == "PL");

  p = base;
  p.conditions.back().rhs.offset = 5;
  REQUIRE(astDifference(*a, *builder.build(p)) != "");
}

TEST_CASE("File names with any non-whitespace characters round-trip through the parser", "[AstBuilder]")
{
  std::vector<DiscoveredPattern> patterns;
  for (const char* name : {"BRK-B_IS.txt", "^GSPC_IS.txt", "1QQQ_IS.txt", "data/SPY_IS.txt",
                           "ES#F_IS.txt", "NOEXTENSION", "a:b}.txt"})
    {
      DiscoveredPattern p = samples()[0];
      p.sourceFile = name;
      patterns.push_back(p);
    }
  std::ostringstream text;
  PalExportWriter::write(text, patterns);

  auto parsed = parsePalText(text.str());
  auto built = AstBuilder().buildSystem(patterns);
  REQUIRE(parsed->getNumPatterns() == patterns.size());

  auto b = built->allPatternsBegin();
  std::size_t i = 0;
  for (auto p = parsed->allPatternsBegin(); p != parsed->allPatternsEnd(); ++p, ++b, ++i)
    {
      INFO(patterns[i].sourceFile);
      REQUIRE((*p)->getPatternDescription()->getFileName() == patterns[i].sourceFile);
      REQUIRE(astDifference(**p, **b) == "");
    }
}
