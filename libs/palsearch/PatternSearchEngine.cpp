// PatternSearchEngine.cpp

#include "PatternSearchEngine.h"

#include <algorithm>
#include <set>
#include <tuple>
#include <utility>

#include "AcceptanceFilter.h"
#include "OutcomeTable.h"
#include "PalPercent.h"
#include "PalTradeSimulator.h"
#include "RankingSignature.h"

namespace mkc_palsearch
{
  namespace
  {
    /// A chain as a comparable value, to recognise a ranking produced by two templates.
    using ChainId = std::vector<std::pair<std::uint8_t, std::uint32_t>>;

    ChainId chainId(const std::vector<PricePoint>& chain)
    {
      ChainId id;
      id.reserve(chain.size());
      for (const auto& p : chain)
        id.emplace_back(static_cast<std::uint8_t>(p.field), p.offset);
      return id;
    }

    auto conditionTuple(const GreaterThanCondition& c)
    {
      return std::make_tuple(static_cast<int>(c.lhs.field), c.lhs.offset,
                             static_cast<int>(c.rhs.field), c.rhs.offset);
    }
  } // namespace

  bool palExportOrder(const DiscoveredPattern& a, const DiscoveredPattern& b)
  {
    if (a.indexDate != b.indexDate)
      return b.indexDate < a.indexDate;                 // newest first
    const std::string fa = a.fieldFamily(), fb = b.fieldFamily();
    if (fa != fb)
      return fa < fb;
    if (a.index != b.index)
      return a.index < b.index;
    return std::lexicographical_compare(
      a.conditions.begin(), a.conditions.end(), b.conditions.begin(), b.conditions.end(),
      [](const GreaterThanCondition& x, const GreaterThanCondition& y) {
        return conditionTuple(x) < conditionTuple(y);
      });
  }

  PatternSearchEngine::PatternSearchEngine(const PriceMatrix& prices,
                                           const TemplateCatalog& catalog,
                                           SearchConfiguration config,
                                           std::shared_ptr<const DelayPolicy> delayPolicy)
    : mPrices(prices),
      mCatalog(catalog),
      mConfig(std::move(config)),
      mDelayPolicy(delayPolicy ? std::move(delayPolicy) : std::make_shared<PalCompatibleDelayPolicy>())
  {}

  SideSearchResult PatternSearchEngine::searchSide(Side side) const
  {
    const SideParameters& params = mConfig.sideParameters(side);
    const std::size_t n = mPrices.size();

    const OutcomeTable table(mPrices, side, num::to_double(params.targetPercent),
                             num::to_double(params.stopPercent));
    AcceptanceFilter filter;
    filter.minWinPercent = params.minProfitabilityPercent;
    filter.minTrades = mConfig.minTrades;
    filter.maxConsecutiveLosses = mConfig.maxConsecutiveLosers;
    filter.minProfitFactor = mConfig.minProfitFactor;
    filter.payoffRatio = num::to_double(params.targetPercent) / num::to_double(params.stopPercent);

    // First bar of the candidate window.
    const std::size_t windowStart =
      (mConfig.candidateWindowBars == 0 || mConfig.candidateWindowBars >= n) ? 0
                                                                              : n - mConfig.candidateWindowBars;

    SideSearchResult result;
    result.side = side;

    std::set<ChainId> evaluated;   // rankings already evaluated (shared shapes counted once)
    std::vector<TradeStatistics> perDelay(mConfig.maxDelay + 1);

    for (const Template& tmpl : mCatalog.templates())
      {
        if (!mConfig.searchModes.count(tmpl.mode))
          continue;

        const RankingSignatures signatures(mPrices, tmpl);
        for (const RankingGroup& group : signatures.groups())
          {
            // Candidate only if the ranking occurs in the window; its latest occurrence is then
            // in the window (the window is the tail of the data) and is the Index Date.
            const std::uint32_t indexBar = group.bars.back();
            if (indexBar < windowStart)
              continue;

            const std::vector<PricePoint> chain = signatures.chain(group.key);
            if (!evaluated.insert(chainId(chain)).second)
              continue;

            const std::uint32_t* first = group.bars.data();
            const std::uint32_t* last = first + group.bars.size();
            for (std::uint32_t d = 0; d <= mConfig.maxDelay; ++d)
              {
                perDelay[d] = PalTradeSimulator::simulate(first, last, d, table);
                ++result.tested;
                // signal bars f + d inside the data
                const auto signals = static_cast<std::size_t>(
                  d >= n ? 0 : std::lower_bound(first, last, static_cast<std::uint32_t>(n - d)) - first);
                if (signals >= mConfig.minTrades)
                  ++result.eligible;
              }

            const std::optional<std::uint32_t> delay = mDelayPolicy->choose(perDelay, filter);
            if (!delay)
              continue;

            const TradeStatistics& stats = perDelay[*delay];
            DiscoveredPattern p;
            p.sourceFile = mConfig.sourceFile;
            p.index = tmpl.index;
            p.indexDate = mPrices.isIntraday() ? IndexDate::fromTimestamp(mPrices.timestamp(indexBar))
                                               : IndexDate::fromDate(mPrices.timestamp(indexBar).date());
            p.side = side;
            p.targetPercent = params.targetPercent;
            p.stopPercent = params.stopPercent;
            p.conditions = chainConditions(chain, *delay);
            p.trades = stats.trades;
            p.winPercentHundredths = palWinPercentHundredths(stats.wins, stats.trades);
            p.maxConsecutiveLosses = stats.maxConsecutiveLosses;
            result.patterns.push_back(std::move(p));
          }
      }

    std::sort(result.patterns.begin(), result.patterns.end(), palExportOrder);
    return result;
  }

  SearchResult PatternSearchEngine::search() const
  {
    SearchResult result;
    if (mConfig.longSide)
      result.longResult = searchSide(Side::Long);
    if (mConfig.shortSide)
      result.shortResult = searchSide(Side::Short);
    return result;
  }

  std::uint64_t SearchResult::tested() const
  {
    return (longResult ? longResult->tested : 0) + (shortResult ? shortResult->tested : 0);
  }

  std::uint64_t SearchResult::eligible() const
  {
    return (longResult ? longResult->eligible : 0) + (shortResult ? shortResult->eligible : 0);
  }

  std::size_t SearchResult::numPatterns() const
  {
    return (longResult ? longResult->patterns.size() : 0) + (shortResult ? shortResult->patterns.size() : 0);
  }

  std::vector<DiscoveredPattern> SearchResult::allPatterns() const
  {
    std::vector<DiscoveredPattern> all;
    all.reserve(numPatterns());
    for (const auto* side : {&longResult, &shortResult})
      {
        if (*side)
          all.insert(all.end(), (*side)->patterns.begin(), (*side)->patterns.end());
      }
    return all;
  }
} // namespace mkc_palsearch
