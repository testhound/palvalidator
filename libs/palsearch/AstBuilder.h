// AstBuilder.h
//
// Builds priceactionlab AST objects from DiscoveredPatterns (DESIGN.md 5.6), so the search's
// results can be handed straight to validation without writing and re-parsing text.
//
// The result is indistinguishable from what the PAL parser builds for the same pattern's export
// text (acceptance test 5): the same node types, AND chains nested to the left
// (And(And(c1, c2), c3)), values from the same AstResourceManager caches, and the same
// description fields. A PriceActionLabSystem is built as PalParseDriver builds one (tie-breaker
// off), with the patterns in the order given.

#pragma once

#include <memory>
#include <vector>

#include "DiscoveredPattern.h"

class PriceActionLabPattern;
class PriceActionLabSystem;

namespace mkc_palast
{
  class AstResourceManager;
}

namespace mkc_palsearch
{
  class AstBuilder
  {
  public:
    /// Uses a new AstResourceManager.
    AstBuilder();

    /// Shares a resource manager (and its caches) with other code, e.g. a PalParseDriver.
    explicit AstBuilder(std::shared_ptr<mkc_palast::AstResourceManager> resourceManager);

    /// @throws std::invalid_argument if p.validate() fails.
    std::shared_ptr<PriceActionLabPattern> build(const DiscoveredPattern& p) const;

    /// All patterns, in order, in a system configured as the parser configures one.
    std::shared_ptr<PriceActionLabSystem> buildSystem(const std::vector<DiscoveredPattern>& patterns) const;

    std::shared_ptr<mkc_palast::AstResourceManager> resourceManager() const { return mResourceManager; }

  private:
    std::shared_ptr<mkc_palast::AstResourceManager> mResourceManager;
  };
} // namespace mkc_palsearch
