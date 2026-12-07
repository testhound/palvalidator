// AstReader.cpp

#include "AstReader.h"

#include <stdexcept>
#include <string>

#include "ConditionPattern.h"
#include "IndexDate.h"

namespace mkc_palsearch
{
  std::uint32_t percentHundredthsFromDecimal(const decimal7& value)
  {
    static_assert(decimal7::decimal_points >= 2, "two-decimal percentages need at least two decimals");
    long long perHundredth = 1;
    for (int i = 2; i < decimal7::decimal_points; ++i)
      perHundredth *= 10;

    const long long unbiased = value.getUnbiased();
    if (unbiased < 0 || unbiased % perHundredth != 0)
      throw std::invalid_argument("AstReader: PL or PS is not a percentage with at most two decimals");
    return static_cast<std::uint32_t>(unbiased / perHundredth);
  }

  DiscoveredPattern discoveredPatternFromAst(const PriceActionLabPattern& ast)
  {
    if (ast.getVolatilityAttribute() != PriceActionLabPattern::VOLATILITY_NONE ||
        ast.getPortfolioAttribute() != PriceActionLabPattern::PORTFOLIO_FILTER_NONE)
      throw std::invalid_argument("AstReader: volatility and portfolio attributes cannot be written");

    auto desc = ast.getPatternDescription();
    if (!desc)
      throw std::invalid_argument("AstReader: pattern has no description");

    DiscoveredPattern p;
    p.sourceFile = desc->getFileName();
    p.index = desc->getpatternIndex();
    p.indexDate = IndexDate::fromValue(desc->getIndexDate());
    p.side = ast.isLongPattern() ? Side::Long : Side::Short;
    p.targetPercent = ast.getProfitTargetAsDecimal();
    p.stopPercent = ast.getStopLossAsDecimal();
    // Throws for references other than OPEN/HIGH/LOW/CLOSE and expressions other than AND and >.
    p.conditions = ConditionPattern::fromAst(ast).conditions();
    p.trades = desc->numTrades();
    p.maxConsecutiveLosses = desc->numConsecutiveLosses();

    const std::uint32_t pl = percentHundredthsFromDecimal(*desc->getPercentLong());
    const std::uint32_t ps = percentHundredthsFromDecimal(*desc->getPercentShort());
    // The writer prints the other side as 100 - win %, so only a pair adding up to 100 is reproduced.
    if (pl + ps != 10000)
      throw std::invalid_argument("AstReader: PL and PS do not add up to 100");
    p.winPercentHundredths = p.side == Side::Long ? pl : ps;

    p.validate();   // chain, file name, positive target and stop, win % at most 100
    return p;
  }
} // namespace mkc_palsearch
