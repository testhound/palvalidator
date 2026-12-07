// TemplateCatalog.h
//
// PAL's catalog of templates (DESIGN.md 3.3), loaded from
// docs/pal-replacement/reference/pal_template_catalog.json, the authoritative catalog.
//
// A template is a set of (field, offset) price points with smallest offset 0; the ordering of
// the points is not part of the template. Templates are identified by (search mode, per-mode
// Index). Two templates may share the same points (e.g. Close 5 and 24); the search evaluates
// such a shape once and reports the lower Index.

#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "PalSearchTypes.h"

namespace mkc_palsearch
{
  /**
   * @brief PAL's four families of templates, by the price fields they use (classifySearchMode()).
   *
   * Close: closes only. HighLow: the high and the low of each bar used. OpenClose: the open and
   * the close of each bar used. Mixed: anything else. A "Deep" search in PAL runs all four. The
   * enum's order is the order templates are searched in, which matches the reference generator
   * (it sorts by mode name).
   */
  enum class SearchMode : std::uint8_t
  {
    Close,
    HighLow,
    Mixed,
    OpenClose
  };

  /// "Close", "HighLow", "Mixed", "OpenClose" (the catalog's spelling).
  const char* searchModeName(SearchMode mode);

  /// @throws std::invalid_argument for an unknown name.
  SearchMode searchModeFromName(const std::string& name);

  /// All four modes.
  const std::set<SearchMode>& allSearchModes();

  /**
   * @brief The search mode a set of points belongs to (DESIGN.md 3.3): closes only -> Close;
   *        High and Low on every bar -> HighLow; Open and Close on every bar -> OpenClose;
   *        anything else -> Mixed.
   */
  SearchMode classifySearchMode(const std::vector<PricePoint>& points);

  /**
   * @brief One of PAL's templates: a set of price points whose possible orderings PAL searches.
   *
   * PAL does not search arbitrary conditions. It has a fixed catalog of templates, each a set of
   * 2-16 price points over recent bars, and a pattern is one strict ordering of a template's
   * points. A template of the closes of the last three bars, {C0, C1, C2}, has 3! = 6 possible
   * patterns; one is C0 > C1 > C2, three rising closes.
   *
   * A template is identified by its search mode and its Index within that mode ("Close 5"); the
   * Index is what PAL prints as "Index:" in its export. The points are undelayed: the smallest
   * offset is 0 (delays are added by the search). The order of `points` is the catalog's and
   * means nothing for the patterns.
   */
  struct Template
  {
    SearchMode mode;
    std::uint32_t index;               ///< per-mode Index
    std::vector<PricePoint> points;    ///< as listed in the catalog
    std::uint32_t maxOffset;
  };

  /**
   * @brief The templates a search tries, in (mode, Index) order.
   *
   * Loaded from pal_template_catalog.json (docs/pal-replacement/reference), the authoritative list
   * of PAL's templates (521 of PAL's 545 are known). The catalog bounds what the search can find:
   * a pattern whose template is missing can never be reported. The golden tests record the file's
   * fingerprint, so a change to it is noticed.
   *
   * Load it with loadFromFile(); the palsearch command finds the installed copy with
   * locateCatalog() (SearchCommandLine.h). Immutable; it can be shared between threads, and it must
   * outlive the PatternSearchEngine that uses it.
   */
  class TemplateCatalog
  {
  public:
    /// Maximum points per template (the ranking key packs 4 bits per point).
    static constexpr std::size_t kMaxPoints = 16;

    /**
     * @brief Validates and orders the templates by (mode, Index).
     * @throws std::invalid_argument if a template has fewer than 2 or more than kMaxPoints points,
     *         a repeated point, a smallest offset other than 0, or if (mode, Index) is repeated.
     */
    explicit TemplateCatalog(std::vector<Template> templates);

    /// Loads pal_template_catalog.json. @throws std::runtime_error on I/O or format errors.
    static TemplateCatalog loadFromFile(const std::string& path);

    /// Parses the JSON text of a catalog. @throws std::runtime_error on format errors.
    static TemplateCatalog fromJson(const std::string& json);

    /// Templates in search order: by mode, then per-mode Index.
    const std::vector<Template>& templates() const { return mTemplates; }

    std::size_t size() const { return mTemplates.size(); }

    /// The templates of the given modes only.
    TemplateCatalog restrictedTo(const std::set<SearchMode>& modes) const;

  private:
    std::vector<Template> mTemplates;
  };
} // namespace mkc_palsearch
