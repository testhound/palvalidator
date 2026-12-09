#include <catch2/catch_test_macros.hpp>
#include <vector>
#include "filtering/MetaVerdict.h"

using namespace palvalidator::filtering::meta;

namespace
{
  /** @brief A per-level result carrying only what findDecisiveLevel reads. */
  class FakeLevelResult
  {
  public:
    /**
     * @param level The pyramid level.
     * @param passed Whether the level passed.
     */
    FakeLevelResult(unsigned int level, bool passed) : mLevel(level), mPassed(passed) {}
    unsigned int getPyramidLevel() const { return mLevel; }
    bool getPassed() const { return mPassed; }

  private:
    unsigned int mLevel;
    bool mPassed;
  };
}

TEST_CASE("findDecisiveLevel returns level 0 whatever the other levels did", "[MetaVerdict]")
{
  SECTION("level 0 fails while levels 1-3 pass: the decisive result is the failing level 0")
  {
    const std::vector<FakeLevelResult> results{{0, false}, {1, true}, {2, true}, {3, true}};
    const auto* d = findDecisiveLevel(results);
    REQUIRE(d != nullptr);
    REQUIRE(d->getPyramidLevel() == 0);
    REQUIRE_FALSE(d->getPassed());
  }
  SECTION("order does not matter")
  {
    const std::vector<FakeLevelResult> results{{3, true}, {2, false}, {0, true}, {1, false}};
    const auto* d = findDecisiveLevel(results);
    REQUIRE(d == &results[2]);
  }
  SECTION("no level 0: nullptr")
  {
    const std::vector<FakeLevelResult> results{{1, true}, {2, true}};
    REQUIRE(findDecisiveLevel(results) == nullptr);
    REQUIRE(findDecisiveLevel(std::vector<FakeLevelResult>{}) == nullptr);
  }
}
