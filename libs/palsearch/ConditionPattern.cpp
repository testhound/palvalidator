// ConditionPattern.cpp

#include "ConditionPattern.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>

#include "PalAst.h"

namespace mkc_palsearch
{
  namespace
  {
    PricePoint toPricePoint(const PriceBarReference& ref)
    {
      PriceField field;
      switch (ref.getReferenceType())
        {
        case PriceBarReference::OPEN:  field = PriceField::Open;  break;
        case PriceBarReference::HIGH:  field = PriceField::High;  break;
        case PriceBarReference::LOW:   field = PriceField::Low;   break;
        case PriceBarReference::CLOSE: field = PriceField::Close; break;
        default:
          throw std::invalid_argument(
            "ConditionPattern::fromAst: only OPEN, HIGH, LOW and CLOSE references are supported");
        }
      return PricePoint{field, ref.getBarOffset()};
    }

    void collectConditions(PatternExpression* expr, std::vector<GreaterThanCondition>& out)
    {
      if (auto* andExpr = dynamic_cast<AndExpr*>(expr))
        {
          collectConditions(andExpr->getLHS(), out);
          collectConditions(andExpr->getRHS(), out);
        }
      else if (auto* gt = dynamic_cast<GreaterThanExpr*>(expr))
        {
          out.push_back(GreaterThanCondition{toPricePoint(*gt->getLHS()), toPricePoint(*gt->getRHS())});
        }
      else
        {
          throw std::invalid_argument("ConditionPattern::fromAst: unsupported expression type");
        }
    }
  } // namespace

  ConditionPattern::ConditionPattern(Side side,
                                     double targetPct,
                                     double stopPct,
                                     std::vector<GreaterThanCondition> conditions)
    : mSide(side),
      mTargetPct(targetPct),
      mStopPct(stopPct),
      mConditions(std::move(conditions)),
      mMinOffset(std::numeric_limits<std::uint32_t>::max()),
      mMaxOffset(0)
  {
    if (mConditions.empty())
      throw std::invalid_argument("ConditionPattern: a pattern needs at least one condition");
    if (!(targetPct > 0.0) || !(stopPct > 0.0))
      throw std::invalid_argument("ConditionPattern: target and stop percentages must be positive");

    for (const auto& c : mConditions)
      {
        for (const PricePoint& p : {c.lhs, c.rhs})
          {
            mMinOffset = std::min(mMinOffset, p.offset);
            mMaxOffset = std::max(mMaxOffset, p.offset);
          }
      }
  }

  ConditionPattern ConditionPattern::fromAst(const PriceActionLabPattern& pattern)
  {
    auto expr = pattern.getPatternExpression();
    if (!expr)
      throw std::invalid_argument("ConditionPattern::fromAst: pattern has no expression");

    std::vector<GreaterThanCondition> conditions;
    collectConditions(expr.get(), conditions);

    const Side side = pattern.isLongPattern() ? Side::Long : Side::Short;
    return ConditionPattern(side,
                            num::to_double(pattern.getProfitTargetAsDecimal()),
                            num::to_double(pattern.getStopLossAsDecimal()),
                            std::move(conditions));
  }

  bool ConditionPattern::isChain() const
  {
    for (std::size_t i = 1; i < mConditions.size(); ++i)
      {
        if (mConditions[i].lhs != mConditions[i - 1].rhs)
          return false;
      }
    return true;
  }

  ConditionPattern ConditionPattern::withoutDelay() const
  {
    std::vector<GreaterThanCondition> shifted = mConditions;
    for (auto& c : shifted)
      {
        c.lhs.offset -= mMinOffset;
        c.rhs.offset -= mMinOffset;
      }
    return ConditionPattern(mSide, mTargetPct, mStopPct, std::move(shifted));
  }

  bool ConditionPattern::holdsAt(const PriceMatrix& prices, std::size_t bar) const
  {
    if (bar >= prices.size() || bar < mMaxOffset)
      return false;
    for (const auto& c : mConditions)
      {
        if (!(prices.value(c.lhs.field, bar - c.lhs.offset) > prices.value(c.rhs.field, bar - c.rhs.offset)))
          return false;
      }
    return true;
  }

  std::vector<std::uint32_t> ConditionPattern::firingBars(const PriceMatrix& prices) const
  {
    std::vector<std::uint32_t> bars;
    for (std::size_t t = mMaxOffset; t < prices.size(); ++t)
      {
        if (holdsAt(prices, t))
          bars.push_back(static_cast<std::uint32_t>(t));
      }
    return bars;
  }

  std::vector<std::uint32_t> ConditionPattern::formationBars(const PriceMatrix& prices) const
  {
    std::vector<std::uint32_t> bars = firingBars(prices);
    for (auto& b : bars)
      b -= mMinOffset;
    return bars;
  }
} // namespace mkc_palsearch
