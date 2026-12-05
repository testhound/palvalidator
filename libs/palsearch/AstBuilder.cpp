// AstBuilder.cpp

#include "AstBuilder.h"

#include <stdexcept>
#include <string>

#include "AstResourceManager.h"
#include "PalAst.h"
#include "PalExportFormat.h"

namespace mkc_palsearch
{
  namespace
  {
    /// A decimal as the parser creates it from export text: "integernumber" tokens go through
    /// getDecimalNumber(int), "number" tokens (with a decimal point) through getDecimalNumber(string).
    std::shared_ptr<decimal7> decimalFromText(mkc_palast::AstResourceManager& rm, const std::string& text)
    {
      if (text.find('.') == std::string::npos)
        return rm.getDecimalNumber(std::stoi(text));
      return rm.getDecimalNumber(text);
    }

    std::shared_ptr<PriceBarReference> priceReference(mkc_palast::AstResourceManager& rm, const PricePoint& p)
    {
      switch (p.field)
        {
        case PriceField::Open:  return rm.getPriceOpen(p.offset);
        case PriceField::High:  return rm.getPriceHigh(p.offset);
        case PriceField::Low:   return rm.getPriceLow(p.offset);
        case PriceField::Close: return rm.getPriceClose(p.offset);
        }
      throw std::invalid_argument("AstBuilder: unknown price field");
    }
  } // namespace

  AstBuilder::AstBuilder()
    : AstBuilder(std::make_shared<mkc_palast::AstResourceManager>())
  {}

  AstBuilder::AstBuilder(std::shared_ptr<mkc_palast::AstResourceManager> resourceManager)
    : mResourceManager(std::move(resourceManager))
  {
    if (!mResourceManager)
      throw std::invalid_argument("AstBuilder: null resource manager");
  }

  std::shared_ptr<PriceActionLabPattern> AstBuilder::build(const DiscoveredPattern& p) const
  {
    p.validate();
    auto& rm = *mResourceManager;

    // Conditions, AND-nested to the left exactly as grammar.yy's "conds" rule builds them.
    std::shared_ptr<PatternExpression> expr;
    for (const auto& c : p.conditions)
      {
        auto gt = std::make_shared<GreaterThanExpr>(priceReference(rm, c.lhs), priceReference(rm, c.rhs));
        expr = expr ? std::static_pointer_cast<PatternExpression>(std::make_shared<AndExpr>(expr, gt))
                    : std::static_pointer_cast<PatternExpression>(gt);
      }

    // Description, with PL/PS taken from the same text the writer prints.
    auto description = std::make_shared<PatternDescription>(
      p.sourceFile.c_str(),
      p.index,
      p.indexDate.value(),
      decimalFromText(rm, pal_export::percentLongText(p)),
      decimalFromText(rm, pal_export::percentShortText(p)),
      p.trades,
      p.maxConsecutiveLosses);

    auto target = decimalFromText(rm, pal_export::formatPercentValue(p.targetPercent));
    auto stop = decimalFromText(rm, pal_export::formatPercentValue(p.stopPercent));

    const bool isLong = p.side == Side::Long;
    return rm.createPattern(description,
                            expr,
                            isLong ? rm.getLongMarketEntryOnOpen() : rm.getShortMarketEntryOnOpen(),
                            isLong ? rm.getLongProfitTarget(target) : rm.getShortProfitTarget(target),
                            isLong ? rm.getLongStopLoss(stop) : rm.getShortStopLoss(stop));
  }

  std::shared_ptr<PriceActionLabSystem>
  AstBuilder::buildSystem(const std::vector<DiscoveredPattern>& patterns) const
  {
    // As PalParseDriver: SmallestVolatilityTieBreaker, tie-breaker not used.
    auto system = std::make_shared<PriceActionLabSystem>(
      std::shared_ptr<PatternTieBreaker>(new SmallestVolatilityTieBreaker), false);
    for (const auto& p : patterns)
      system->addPattern(build(p));
    return system;
  }
} // namespace mkc_palsearch
