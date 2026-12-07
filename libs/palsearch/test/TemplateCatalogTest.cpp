// TemplateCatalogTest.cpp - loading pal_template_catalog.json and search-mode classification.

#include <catch2/catch_test_macros.hpp>

#include <map>
#include <stdexcept>
#include <string>

#include "TemplateCatalog.h"

using namespace mkc_palsearch;

namespace
{
  const std::string kCatalogFile = PALSEARCH_CATALOG_FILE;

  PricePoint P(PriceField f, std::uint32_t o) { return PricePoint{f, o}; }
  constexpr PriceField O = PriceField::Open, H = PriceField::High, L = PriceField::Low, C = PriceField::Close;
}

TEST_CASE("The authoritative catalog loads", "[TemplateCatalog]")
{
  const auto catalog = TemplateCatalog::loadFromFile(kCatalogFile);
  REQUIRE(catalog.size() == 521);

  std::map<SearchMode, int> perMode;
  for (const auto& t : catalog.templates())
    ++perMode[t.mode];
  REQUIRE(perMode[SearchMode::Close] == 58);
  REQUIRE(perMode[SearchMode::HighLow] == 153);
  REQUIRE(perMode[SearchMode::Mixed] == 157);
  REQUIRE(perMode[SearchMode::OpenClose] == 153);

  SECTION("ordered by mode, then Index")
  {
    const auto& ts = catalog.templates();
    for (std::size_t i = 1; i < ts.size(); ++i)
      {
        INFO(searchModeName(ts[i].mode) << " " << ts[i].index);
        REQUIRE((ts[i - 1].mode < ts[i].mode ||
                 (ts[i - 1].mode == ts[i].mode && ts[i - 1].index < ts[i].index)));
      }
    REQUIRE(ts.front().mode == SearchMode::Close);
    REQUIRE(ts.front().index == 2);
    REQUIRE(ts.front().points == std::vector<PricePoint>{P(C, 0), P(C, 1), P(C, 2), P(C, 3)});
    REQUIRE(ts.front().maxOffset == 3);
  }

  SECTION("every template's fields identify its mode (DESIGN.md 3.3)")
  {
    for (const auto& t : catalog.templates())
      {
        INFO(searchModeName(t.mode) << " " << t.index);
        REQUIRE(classifySearchMode(t.points) == t.mode);
      }
  }

  SECTION("restricting to modes")
  {
    const auto closeOnly = catalog.restrictedTo({SearchMode::Close});
    REQUIRE(closeOnly.size() == 58);
    for (const auto& t : closeOnly.templates())
      REQUIRE(t.mode == SearchMode::Close);
  }
}

TEST_CASE("Search-mode classification", "[TemplateCatalog]")
{
  REQUIRE(classifySearchMode({P(C, 0), P(C, 1), P(C, 3)}) == SearchMode::Close);
  REQUIRE(classifySearchMode({P(H, 0), P(L, 0), P(H, 2), P(L, 2)}) == SearchMode::HighLow);
  REQUIRE(classifySearchMode({P(O, 0), P(C, 0), P(O, 1), P(C, 1)}) == SearchMode::OpenClose);
  REQUIRE(classifySearchMode({P(H, 0), P(L, 0), P(H, 1)}) == SearchMode::Mixed);   // bar 1 lacks L
  REQUIRE(classifySearchMode({P(H, 0), P(L, 0), P(C, 1)}) == SearchMode::Mixed);
  REQUIRE(classifySearchMode({P(O, 0), P(H, 0), P(L, 0), P(C, 0)}) == SearchMode::Mixed);
}

TEST_CASE("Search-mode names", "[TemplateCatalog]")
{
  for (SearchMode m : allSearchModes())
    REQUIRE(searchModeFromName(searchModeName(m)) == m);
  REQUIRE_THROWS_AS(searchModeFromName("Deep"), std::invalid_argument);
}

TEST_CASE("Invalid catalogs are rejected", "[TemplateCatalog]")
{
  auto json = [](const std::string& templates) { return "{\"templates\": [" + templates + "]}"; };

  REQUIRE(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":3,"points":[["C",0],["C",1]]})")).size() == 1);

  REQUIRE_THROWS_AS(TemplateCatalog::fromJson("not json"), std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson("{}"), std::runtime_error);
  // unknown mode, unknown field, malformed point
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Deep","index":1,"points":[["C",0],["C",1]]})")),
                    std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["V",0],["C",1]]})")),
                    std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["C"],["C",1]]})")),
                    std::runtime_error);
  // one point, repeated point, smallest offset not 0
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["C",0]]})")),
                    std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["C",0],["C",0]]})")),
                    std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["C",1],["C",2]]})")),
                    std::runtime_error);
  // duplicate (mode, Index)
  REQUIRE_THROWS_AS(TemplateCatalog::fromJson(json(R"({"mode":"Close","index":1,"points":[["C",0],["C",1]]},)"
                                                   R"({"mode":"Close","index":1,"points":[["C",0],["C",2]]})")),
                    std::runtime_error);
  REQUIRE_THROWS_AS(TemplateCatalog::loadFromFile("/nonexistent/catalog.json"), std::runtime_error);
}
