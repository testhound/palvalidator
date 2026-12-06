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
  /// PAL Deep search modes. The order is the order templates are searched in, which matches
  /// the reference generator (it sorts by mode name).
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

  struct Template
  {
    SearchMode mode;
    std::uint32_t index;               ///< per-mode Index
    std::vector<PricePoint> points;    ///< as listed in the catalog
    std::uint32_t maxOffset;
  };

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
