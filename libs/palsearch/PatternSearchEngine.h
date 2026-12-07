// PatternSearchEngine.h
//
// The pattern search (DESIGN.md 3.4, 5.2, 5.9):
//
//   for each template of the configured search modes (one task per template):
//     group the bars by ranking (RankingSignatures), once for both sides;
//     for each ranking whose latest occurrence is in the candidate window, and each side:
//       simulate it at every delay 0..maxDelay over the entire history;
//       choose a delay with the DelayPolicy; keep the pattern if one passes the filters.
//   merge the task results in (mode, Index) order: a chain already produced by an earlier
//     template (a shape shared by two Indexes) is dropped and not counted, so the lower Index wins;
//   sort each side into PAL's export order (palExportOrder).
//
// The Index Date is the ranking's latest occurrence.
//
// Templates run on an optional IParallelExecutor (inner parallelism); without one the search runs
// on the calling thread (for an outer parallel loop, e.g. one market per task). Because the merge
// is ordered and every task is independent, the output is identical for any executor and any
// number of threads (DESIGN.md N1).

#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "IParallelExecutor.h"

#include "DelayPolicy.h"
#include "DiscoveredPattern.h"
#include "PriceMatrix.h"
#include "SearchConfiguration.h"
#include "TemplateCatalog.h"

namespace mkc_palsearch
{
  /**
   * @brief The result of searching one side: the accepted patterns and the counts behind them.
   *
   * `patterns` is what the search found, in the order PAL exports them. The counts describe the
   * search's in-sample work (how many hypotheses were tried) for the run summary; they are not
   * used by validation.
   */
  struct SideSearchResult
  {
    Side side = Side::Long;

    /// Accepted patterns, in palExportOrder.
    std::vector<DiscoveredPattern> patterns;

    /// (ranking, delay) hypotheses evaluated in-sample. A shape shared by two templates counts once.
    std::uint64_t tested = 0;

    /// Hypotheses with at least minTrades signal bars, i.e. ones that could possibly pass.
    std::uint64_t eligible = 0;

    /// Distinct rankings evaluated (candidates); tested = rankings * (maxDelay + 1).
    std::uint64_t rankings = 0;

    /// Counts for one search mode (or one delay).
    struct Counts
    {
      std::uint64_t rankings = 0;
      std::uint64_t tested = 0;
      std::uint64_t eligible = 0;
      std::uint64_t patterns = 0;
    };

    /// Per search mode searched (DESIGN.md 4.1 F6c, F7).
    std::map<SearchMode, Counts> perMode;

    /// Per delay 0..maxDelay: hypotheses tested and eligible at that delay, and the patterns whose
    /// chosen delay it is.
    std::vector<Counts> perDelay;
  };

  /// The result of searching every configured side: one SideSearchResult per searched side, and
  /// totals.
  struct SearchResult
  {
    std::optional<SideSearchResult> longResult;
    std::optional<SideSearchResult> shortResult;

    /// Totals over the searched sides (in-sample diagnostics, DESIGN.md 8.8).
    std::uint64_t tested() const;
    std::uint64_t eligible() const;
    std::size_t numPatterns() const;

    /// All patterns: the long side's, then the short side's, each in palExportOrder.
    std::vector<DiscoveredPattern> allPatterns() const;
  };

  /**
   * @brief PAL's export order, as the reference generator sorts: Index Date newest first, then
   *        field family, then Index, then the conditions (field, offset, field, offset; O < H < L < C).
   */
  bool palExportOrder(const DiscoveredPattern& a, const DiscoveredPattern& b);

  /**
   * @brief The pattern search: finds every pattern of the catalog's templates that passes PAL's
   *        filters on the in-sample prices. The entry point of the library.
   *
   * Give it the in-sample prices, the template catalog and the settings, then call search() (or
   * searchSide() for one side). For each template it groups the bars by ranking
   * (RankingSignatures), keeps the rankings that occurred in the candidate window, simulates each
   * at every delay with the side's OutcomeTable (PalTradeSimulator), lets the DelayPolicy pick a
   * delay that passes the AcceptanceFilter, and records the pattern as a DiscoveredPattern. See the
   * file comment for the merge and ordering rules, and libs/palsearch/README.md for an example.
   *
   * Pass an executor (libs/concurrency) to run the templates in parallel; the result is identical
   * for any executor and thread count. The engine keeps references to the prices and the catalog,
   * which must outlive it; search() is const and may be called repeatedly.
   */
  class PatternSearchEngine
  {
  public:
    /**
     * @param prices   in-sample data; must outlive the engine
     * @param catalog  templates; must outlive the engine
     * @param config   search settings
     * @param delayPolicy  defaults to PalCompatibleDelayPolicy
     */
    PatternSearchEngine(const PriceMatrix& prices,
                        const TemplateCatalog& catalog,
                        SearchConfiguration config,
                        std::shared_ptr<const DelayPolicy> delayPolicy = nullptr);

    /**
     * @brief Searches one side.
     * @param executor  runs the templates in parallel; nullptr = on the calling thread
     * @throws std::invalid_argument if that side is not configured
     */
    SideSearchResult searchSide(Side side, IParallelExecutor* executor = nullptr) const;

    /**
     * @brief Searches every configured side. Each template's rankings are computed once and
     *        evaluated for both sides.
     * @param executor  runs the templates in parallel; nullptr = on the calling thread
     */
    SearchResult search(IParallelExecutor* executor = nullptr) const;

    const SearchConfiguration& configuration() const { return mConfig; }

  private:
    SearchResult run(bool searchLong, bool searchShort, IParallelExecutor* executor) const;

    const PriceMatrix& mPrices;
    const TemplateCatalog& mCatalog;
    SearchConfiguration mConfig;
    std::shared_ptr<const DelayPolicy> mDelayPolicy;
  };
} // namespace mkc_palsearch
