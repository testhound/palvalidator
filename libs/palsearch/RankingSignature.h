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

  /**
   * @brief Every pattern one template produces on the data, with the bars it formed on, found in
   *        one pass over the bars.
   *
   * This is the idea that makes the search fast. Take a template with k points. On each bar, sort
   * the k prices from highest to lowest: the order (the *ranking*) is the one chain
   * P1 > P2 > ... > Pk that holds on that bar. So instead of testing each of the k! possible
   * patterns on every bar, the search computes each bar's ranking once and groups the bars by
   * ranking. Each group is a pattern that occurred, with every bar on which it held (its
   * *formation bars*); orderings that never occurred cost nothing.
   *
   * Example, template {C0, C1, C2}: on a bar where C1 = 101, C0 = 100 and C2 = 99 the ranking is
   * (C1, C0, C2), the pattern C1 > C0 > C2.
   *
   * Skipped bars: those before the template's largest offset (not enough history), and those on
   * which two of the k prices are equal (no strict ordering holds there).
   *
   * The groups are undelayed (the template's own offsets); the engine tries each at delays
   * 0 .. maxDelay. Built by PatternSearchEngine, one per template inside that template's task.
   * Keeps a reference to the template.
   */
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
