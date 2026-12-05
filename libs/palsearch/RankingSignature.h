// RankingSignature.h
//
// The core of the search (DESIGN.md 5.2). For one template with k points, rank the k prices on
// every bar, highest first. Bars with the same ranking satisfy exactly the same strict chain
// P1 > P2 > ... > Pk, so grouping bars by ranking gives, in one pass, every pattern the template
// can produce and every bar on which it formed.
//
// A bar is skipped (it can satisfy no strict chain) if it is before the template's largest offset
// or if any two of its k prices are equal (DESIGN.md 3.5, production tie mode).

#pragma once

#include <cstdint>
#include <vector>

#include "PriceMatrix.h"
#include "TemplateCatalog.h"

namespace mkc_palsearch
{
  /// A ranking of a template's points: the point indices from highest to lowest price, packed
  /// 4 bits per position (position 0 in the lowest bits). Unique within one template.
  using RankingKey = std::uint64_t;

  /// One ranking of a template and the bars on which it formed.
  struct RankingGroup
  {
    RankingKey key;
    std::vector<std::uint32_t> bars;   ///< formation bars, ascending
  };

  class RankingSignatures
  {
  public:
    /// Computes the rankings of `tmpl` on every bar of `prices`.
    RankingSignatures(const PriceMatrix& prices, const Template& tmpl);

    /// All rankings that occur on at least one bar, in ascending key order.
    const std::vector<RankingGroup>& groups() const { return mGroups; }

    /// Point indices from highest to lowest price for a key of this template.
    std::vector<std::uint8_t> pointOrder(RankingKey key) const;

    /// The ranking as a chain: points from highest to lowest price.
    std::vector<PricePoint> chain(RankingKey key) const;

    const Template& getTemplate() const { return mTemplate; }

  private:
    const Template& mTemplate;
    std::vector<RankingGroup> mGroups;
  };

  /// Chain conditions (P1 > P2, P2 > P3, ...) of a ranking with every offset increased by `delay`.
  std::vector<GreaterThanCondition> chainConditions(const std::vector<PricePoint>& chain,
                                                    std::uint32_t delay);
} // namespace mkc_palsearch
