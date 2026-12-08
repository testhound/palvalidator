// BootstrapSeedingTest.cpp - the seeded streams of the meta-strategy and regime-mix bootstraps
// (DESIGN.md 8.9).

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

#include "filtering/BootstrapSeeding.h"
#include "filtering/ConfigSeeds.h"

namespace seeding = palvalidator::seeding;

TEST_CASE("setIdentity: the same set in any order, and different sets differ", "[BootstrapSeeding]")
{
  const std::uint64_t abc = seeding::setIdentity({11, 22, 33});
  CHECK(seeding::setIdentity({33, 11, 22}) == abc);
  CHECK(seeding::setIdentity({22, 33, 11}) == abc);
  CHECK(seeding::setIdentity({11, 22}) != abc);
  CHECK(seeding::setIdentity({11, 22, 34}) != abc);
  CHECK(seeding::setIdentity({11, 22, 33, 33}) != abc);   // a repeated pattern counts
}

TEST_CASE("makeEngine: the same key gives the same draws, another key other draws", "[BootstrapSeeding]")
{
  const seeding::Key key(palvalidator::config::kDefaultCrnMasterSeed,
                         {seeding::kMetaStrategyDomain, 7, seeding::MetaSite::SELECTION});
  auto a = seeding::makeEngine(key);
  auto b = seeding::makeEngine(key);
  auto c = seeding::makeEngine(key.with_tag(1));
  std::vector<std::size_t> da, db, dc;
  for (int i = 0; i < 20; ++i) {
    da.push_back(a.uniform(std::size_t{0}, std::size_t{1000000}));
    db.push_back(b.uniform(std::size_t{0}, std::size_t{1000000}));
    dc.push_back(c.uniform(std::size_t{0}, std::size_t{1000000}));
  }
  CHECK(da == db);
  CHECK(da != dc);
}

TEST_CASE("seedText: the seed as the reports print it", "[BootstrapSeeding]")
{
  CHECK(palvalidator::config::seedText(palvalidator::config::kDefaultCrnMasterSeed) == "0xbeefbeefc0ffee00");
  CHECK(palvalidator::config::seedText(1) == "0x0000000000000001");
}
