// RankingSignature.cpp

#include "RankingSignature.h"

#include <algorithm>
#include <array>
#include <utility>

namespace mkc_palsearch
{
  RankingSignatures::RankingSignatures(const PriceMatrix& prices, const Template& tmpl)
    : mTemplate(tmpl)
  {
    const std::size_t n = prices.size();
    const std::size_t k = tmpl.points.size();

    // Field arrays and offsets of the points, for the inner loop.
    std::array<const double*, TemplateCatalog::kMaxPoints> field{};
    std::array<std::uint32_t, TemplateCatalog::kMaxPoints> offset{};
    for (std::size_t j = 0; j < k; ++j)
      {
        field[j] = prices.fieldData(tmpl.points[j].field);
        offset[j] = tmpl.points[j].offset;
      }

    std::vector<std::pair<RankingKey, std::uint32_t>> keyed;   // (ranking, bar) for valid bars
    keyed.reserve(n);

    std::array<double, TemplateCatalog::kMaxPoints> value{};
    std::array<std::uint8_t, TemplateCatalog::kMaxPoints> order{};
    for (std::size_t t = tmpl.maxOffset; t < n; ++t)
      {
        for (std::size_t j = 0; j < k; ++j)
          {
            value[j] = field[j][t - offset[j]];
            order[j] = static_cast<std::uint8_t>(j);
          }

        // Insertion sort of point indices by price, highest first (k <= 16).
        for (std::size_t i = 1; i < k; ++i)
          {
            const std::uint8_t idx = order[i];
            std::size_t j = i;
            while (j > 0 && value[order[j - 1]] < value[idx])
              {
                order[j] = order[j - 1];
                --j;
              }
            order[j] = idx;
          }

        // Strict ranking only: any tie and the bar can satisfy no strict chain.
        bool strict = true;
        for (std::size_t i = 1; i < k && strict; ++i)
          strict = value[order[i - 1]] > value[order[i]];
        if (!strict)
          continue;

        RankingKey key = 0;
        for (std::size_t i = 0; i < k; ++i)
          key |= static_cast<RankingKey>(order[i]) << (4 * i);
        keyed.emplace_back(key, static_cast<std::uint32_t>(t));
      }

    // Group bars by ranking. Sorting (key, bar) pairs keeps the bars of each group ascending.
    std::sort(keyed.begin(), keyed.end());
    for (std::size_t i = 0; i < keyed.size();)
      {
        RankingGroup group{keyed[i].first, {}};
        for (; i < keyed.size() && keyed[i].first == group.key; ++i)
          group.bars.push_back(keyed[i].second);
        mGroups.push_back(std::move(group));
      }
  }

  std::vector<std::uint8_t> RankingSignatures::pointOrder(RankingKey key) const
  {
    std::vector<std::uint8_t> order(mTemplate.points.size());
    for (std::size_t i = 0; i < order.size(); ++i)
      order[i] = static_cast<std::uint8_t>((key >> (4 * i)) & 0xF);
    return order;
  }

  std::vector<PricePoint> RankingSignatures::chain(RankingKey key) const
  {
    std::vector<PricePoint> points;
    for (std::uint8_t j : pointOrder(key))
      points.push_back(mTemplate.points[j]);
    return points;
  }

  std::vector<GreaterThanCondition> chainConditions(const std::vector<PricePoint>& chain,
                                                    std::uint32_t delay)
  {
    std::vector<GreaterThanCondition> conditions;
    for (std::size_t i = 1; i < chain.size(); ++i)
      {
        conditions.push_back(GreaterThanCondition{
          PricePoint{chain[i - 1].field, chain[i - 1].offset + delay},
          PricePoint{chain[i].field, chain[i].offset + delay}});
      }
    return conditions;
  }
} // namespace mkc_palsearch
