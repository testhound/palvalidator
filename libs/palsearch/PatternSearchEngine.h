// PatternSearchEngine.h
//
// The pattern search (DESIGN.md 3.4, 5.2). For one side:
//
//   for each template of the configured search modes, in (mode, Index) order:
//     group the bars by ranking (RankingSignatures);
//     for each ranking whose latest occurrence is in the candidate window:
//       skip it if an earlier template already produced the same chain (shared shapes: the
//         lower Index wins; the ranking is evaluated once);
//       simulate it at every delay 0..maxDelay over the entire history;
//       choose a delay with the DelayPolicy; keep the pattern if one passes the filters.
//
// The Index Date is the ranking's latest occurrence. The result is sorted into PAL's export
// order (palExportOrder).
//
// Single-threaded for now (parallelism is DESIGN.md 9 step 6).

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "DelayPolicy.h"
#include "DiscoveredPattern.h"
#include "PriceMatrix.h"
#include "SearchConfiguration.h"
#include "TemplateCatalog.h"

namespace mkc_palsearch
{
  struct SideSearchResult
  {
    Side side = Side::Long;

    /// Accepted patterns, in palExportOrder.
    std::vector<DiscoveredPattern> patterns;

    /// (ranking, delay) hypotheses evaluated in-sample. A shape shared by two templates counts once.
    std::uint64_t tested = 0;

    /// Hypotheses with at least minTrades signal bars, i.e. ones that could possibly pass.
    std::uint64_t eligible = 0;
  };

  /// The result of searching every configured side.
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

    /// Searches one side. @throws std::invalid_argument if that side is not configured.
    SideSearchResult searchSide(Side side) const;

    /// Searches every configured side (long first).
    SearchResult search() const;

    const SearchConfiguration& configuration() const { return mConfig; }

  private:
    const PriceMatrix& mPrices;
    const TemplateCatalog& mCatalog;
    SearchConfiguration mConfig;
    std::shared_ptr<const DelayPolicy> mDelayPolicy;
  };
} // namespace mkc_palsearch
