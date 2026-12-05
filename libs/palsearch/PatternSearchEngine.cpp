// PatternSearchEngine.cpp

#include "PatternSearchEngine.h"

#include <algorithm>
#include <map>
#include <exception>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <utility>

#include "ParallelFor.h"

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

  namespace
  {
    /// A delay chosen for one side of one ranking.
    struct SideChoice
    {
      std::uint32_t delay;
      TradeStatistics stats;
    };

    /// One ranking of one template that is a candidate (it occurs in the window).
    struct Candidate
    {
      std::vector<PricePoint> chain;
      std::uint32_t indexBar = 0;
      std::uint32_t eligibleDelays = 0;            // the same for both sides
      std::optional<SideChoice> choice[2];         // [0] long, [1] short
    };

    /// What one template's task produces. Tasks share nothing mutable.
    ///
    /// Only a template whose shape another selected template shares can produce a ranking that is
    /// also produced elsewhere. Such a template keeps every candidate, for the merge to de-duplicate
    /// and count. Any other template counts its candidates itself and keeps only those with a
    /// pattern, which keeps the serial merge short.
    struct TemplateResult
    {
      std::vector<Candidate> candidates;
      std::uint64_t ownCandidates = 0;                 // counted here (unshared shape only)
      std::vector<std::uint64_t> ownEligibleAtDelay;   // per delay, same candidates
      std::exception_ptr error;
    };

    /// A template's shape: its points, sorted.
    std::vector<std::pair<std::uint8_t, std::uint32_t>> shapeOf(const Template& t)
    {
      std::vector<std::pair<std::uint8_t, std::uint32_t>> s;
      for (const auto& p : t.points)
        s.emplace_back(static_cast<std::uint8_t>(p.field), p.offset);
      std::sort(s.begin(), s.end());
      return s;
    }

    constexpr std::size_t sideSlot(Side side) { return side == Side::Long ? 0 : 1; }

    /// Templates per task: small chunks, so uneven template costs balance out (DESIGN.md 5.9).
    constexpr std::uint32_t kTemplatesPerTask = 2;
  } // namespace

  SideSearchResult PatternSearchEngine::searchSide(Side side, IParallelExecutor* executor) const
  {
    mConfig.sideParameters(side);   // throws if the side is not configured
    SearchResult r = run(side == Side::Long, side == Side::Short, executor);
    return side == Side::Long ? std::move(*r.longResult) : std::move(*r.shortResult);
  }

  SearchResult PatternSearchEngine::search(IParallelExecutor* executor) const
  {
    return run(mConfig.longSide.has_value(), mConfig.shortSide.has_value(), executor);
  }

  SearchResult PatternSearchEngine::run(bool searchLong, bool searchShort, IParallelExecutor* executor) const
  {
    const std::size_t n = mPrices.size();
    std::vector<Side> sides;
    if (searchLong)
      sides.push_back(Side::Long);
    if (searchShort)
      sides.push_back(Side::Short);

    // Per side, built once and shared read-only by every task.
    std::unique_ptr<OutcomeTable> tables[2];
    AcceptanceFilter filters[2];
    std::optional<ExitPriceRounding> rounding;
    if (mConfig.exitTickSymbol)
      rounding.emplace(*mConfig.exitTickSymbol);
    for (Side side : sides)
      {
        const SideParameters& params = mConfig.sideParameters(side);
        const std::size_t i = sideSlot(side);
        const ExitRules rules = mConfig.exitRules(side);
        tables[i] = rounding
          ? std::make_unique<OutcomeTable>(mPrices, side, params.targetPercent, params.stopPercent, *rounding,
                                           rules)
          : std::make_unique<OutcomeTable>(mPrices, side, num::to_double(params.targetPercent),
                                           num::to_double(params.stopPercent), rules);
        filters[i].minWinPercent = params.minProfitabilityPercent;
        filters[i].minTrades = mConfig.minTrades;
        filters[i].maxConsecutiveLosses = mConfig.maxConsecutiveLosers;
        filters[i].minProfitFactor = mConfig.minProfitFactor;
        filters[i].payoffRatio = num::to_double(params.targetPercent) / num::to_double(params.stopPercent);
      }

    // First bar of the candidate window.
    const std::size_t windowStart =
      (mConfig.candidateWindowBars == 0 || mConfig.candidateWindowBars >= n) ? 0
                                                                              : n - mConfig.candidateWindowBars;

    // The templates to search, in (mode, Index) order.
    std::vector<const Template*> templates;
    for (const Template& tmpl : mCatalog.templates())
      {
        if (mConfig.searchModes.count(tmpl.mode))
          templates.push_back(&tmpl);
      }

    // Templates whose shape another selected template has (DESIGN.md 3.3).
    std::vector<bool> sharedShape(templates.size(), false);
    {
      std::map<std::vector<std::pair<std::uint8_t, std::uint32_t>>, std::vector<std::size_t>> byShape;
      for (std::size_t t = 0; t < templates.size(); ++t)
        byShape[shapeOf(*templates[t])].push_back(t);
      for (const auto& [shape, members] : byShape)
        {
          if (members.size() > 1)
            for (std::size_t t : members)
              sharedShape[t] = true;
        }
    }

    std::vector<TemplateResult> perTemplate(templates.size());

    auto searchTemplate = [&](std::size_t t) {
      TemplateResult& out = perTemplate[t];
      try
        {
          out.ownEligibleAtDelay.assign(mConfig.maxDelay + 1, 0);
          std::vector<TradeStatistics> perDelay(mConfig.maxDelay + 1);
          const RankingSignatures signatures(mPrices, *templates[t]);
          for (const RankingGroup& group : signatures.groups())
            {
              // Candidate only if the ranking occurs in the window; its latest occurrence is then
              // in the window (the window is the tail of the data) and is the Index Date.
              const std::uint32_t indexBar = group.bars.back();
              if (indexBar < windowStart)
                continue;

              Candidate c;
              c.indexBar = indexBar;

              const std::uint32_t* first = group.bars.data();
              const std::uint32_t* last = first + group.bars.size();
              for (std::uint32_t d = 0; d <= mConfig.maxDelay; ++d)
                {
                  // signal bars f + d inside the data
                  const auto signals = static_cast<std::size_t>(
                    d >= n ? 0 : std::lower_bound(first, last, static_cast<std::uint32_t>(n - d)) - first);
                  if (signals >= mConfig.minTrades)
                    ++c.eligibleDelays;
                }

              for (Side side : sides)
                {
                  const std::size_t i = sideSlot(side);
                  for (std::uint32_t d = 0; d <= mConfig.maxDelay; ++d)
                    perDelay[d] = PalTradeSimulator::simulate(first, last, d, *tables[i], mConfig.delayBlockingRule);
                  if (const auto delay = mDelayPolicy->choose(perDelay, filters[i]))
                    c.choice[i] = SideChoice{*delay, perDelay[*delay]};
                }

              if (!sharedShape[t])
                {
                  ++out.ownCandidates;
                  for (std::uint32_t d = 0; d < c.eligibleDelays; ++d)
                    ++out.ownEligibleAtDelay[d];
                  if (!c.choice[0] && !c.choice[1])
                    continue;
                }
              c.chain = signatures.chain(group.key);
              out.candidates.push_back(std::move(c));
            }
        }
      catch (...)
        {
          // Rethrown after every task has finished, so no task outlives what it refers to.
          out.error = std::current_exception();
        }
    };

    if (executor)
      {
        concurrency::parallel_for_chunked(static_cast<std::uint32_t>(templates.size()), *executor,
                                          [&](std::uint32_t t) { searchTemplate(t); },
                                          kTemplatesPerTask);
      }
    else
      {
        for (std::size_t t = 0; t < templates.size(); ++t)
          searchTemplate(t);
      }

    // Merge in (mode, Index) order, whatever order the tasks finished in.
    const std::uint32_t numDelays = mConfig.maxDelay + 1;
    SideSearchResult sideResults[2];
    for (Side side : sides)
      {
        SideSearchResult& r = sideResults[sideSlot(side)];
        r.side = side;
        r.perDelay.resize(numDelays);
        for (SearchMode mode : mConfig.searchModes)
          r.perMode[mode];   // every searched mode is listed, even with no candidates
      }

    // Counts one evaluated ranking, eligible at delays 0..eligibleDelays-1 (the number of signal
    // bars inside the data falls as the delay grows, so the eligible delays are always a prefix).
    auto countRankings = [&](SideSearchResult& r, SearchMode mode, std::uint64_t rankings,
                             const std::vector<std::uint64_t>& eligibleAtDelay) {
      std::uint64_t eligible = 0;
      for (std::uint32_t d = 0; d < numDelays; ++d)
        {
          r.perDelay[d].rankings += rankings;
          r.perDelay[d].tested += rankings;
          r.perDelay[d].eligible += eligibleAtDelay[d];
          eligible += eligibleAtDelay[d];
        }
      auto& m = r.perMode[mode];
      m.rankings += rankings;
      m.tested += rankings * numDelays;
      m.eligible += eligible;
      r.rankings += rankings;
      r.tested += rankings * numDelays;
      r.eligible += eligible;
    };
    std::vector<std::uint64_t> oneRanking(numDelays);

    for (const TemplateResult& tr : perTemplate)
      {
        if (tr.error)
          std::rethrow_exception(tr.error);
      }

    std::set<ChainId> evaluated;   // rankings of shared-shape templates already evaluated
    for (std::size_t t = 0; t < templates.size(); ++t)
      {
        const SearchMode mode = templates[t]->mode;
        for (Side side : sides)
          countRankings(sideResults[sideSlot(side)], mode, perTemplate[t].ownCandidates,
                        perTemplate[t].ownEligibleAtDelay);

        for (const Candidate& c : perTemplate[t].candidates)
          {
            if (sharedShape[t])
              {
                // Counted here, once: the lowest (mode, Index) producing this chain wins.
                if (!evaluated.insert(chainId(c.chain)).second)
                  continue;
                for (std::uint32_t d = 0; d < numDelays; ++d)
                  oneRanking[d] = d < c.eligibleDelays ? 1 : 0;
                for (Side side : sides)
                  countRankings(sideResults[sideSlot(side)], mode, 1, oneRanking);
              }

            for (Side side : sides)
              {
                const std::size_t i = sideSlot(side);
                SideSearchResult& r = sideResults[i];
                if (!c.choice[i])
                  continue;

                const SideParameters& params = mConfig.sideParameters(side);
                const SideChoice& choice = *c.choice[i];
                ++r.perMode[mode].patterns;
                ++r.perDelay[choice.delay].patterns;
                DiscoveredPattern p;
                p.sourceFile = mConfig.sourceFile;
                p.index = templates[t]->index;
                p.indexDate = mPrices.isIntraday() ? IndexDate::fromTimestamp(mPrices.timestamp(c.indexBar))
                                                   : IndexDate::fromDate(mPrices.timestamp(c.indexBar).date());
                p.side = side;
                p.targetPercent = params.targetPercent;
                p.stopPercent = params.stopPercent;
                p.conditions = chainConditions(c.chain, choice.delay);
                p.trades = choice.stats.trades;
                p.winPercentHundredths = palWinPercentHundredths(choice.stats.wins, choice.stats.trades);
                p.maxConsecutiveLosses = choice.stats.maxConsecutiveLosses;
                p.profitFactor = filters[i].profitFactor(choice.stats);
                p.timeExits = choice.stats.timeExits();
                r.patterns.push_back(std::move(p));
              }
          }
        std::vector<Candidate>().swap(perTemplate[t].candidates);   // free as we go
      }

    SearchResult result;
    for (Side side : sides)
      {
        SideSearchResult& r = sideResults[sideSlot(side)];
        std::sort(r.patterns.begin(), r.patterns.end(), palExportOrder);
        (side == Side::Long ? result.longResult : result.shortResult) = std::move(r);
      }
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
