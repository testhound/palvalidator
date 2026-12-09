#include <catch2/catch_test_macros.hpp>
#include <string>
#include <vector>
#include <stdexcept>
#include "number.h"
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

TEST_CASE("GateOutcome labels and pass", "[MetaVerdict]")
{
  REQUIRE(std::string(GateOutcome::passOrFail("Regular", true).getLabel()) == "PASS");
  REQUIRE(GateOutcome::passOrFail("Regular", true).passed());
  REQUIRE(std::string(GateOutcome::passOrFail("Regular", false).getLabel()) == "FAIL");
  const auto s = GateOutcome::skipped("MetaSel", "no component series available");
  REQUIRE(std::string(s.getLabel()) == "SKIP");
  REQUIRE_FALSE(s.passed());
  REQUIRE(s.getReason() == "no component series available");
}

TEST_CASE("LevelVerdict: a skipped gate is not a pass", "[MetaVerdict]")
{
  const auto pass = [](const char* n) { return GateOutcome::passOrFail(n, true); };
  const auto fail = [](const char* n) { return GateOutcome::passOrFail(n, false); };

  SECTION("every gate passed")
  {
    const LevelVerdict v({pass("Regular"), pass("Multi-split"), pass("MetaSel"), pass("RegimeMix")});
    REQUIRE(v.passed());
    REQUIRE(v.getKind() == VerdictKind::Passed);
    REQUIRE(std::string(v.getLabel()) == "PASS");
    REQUIRE(v.getReason().empty());
    REQUIRE(v.getGates().size() == 4);
  }
  SECTION("one skip, no failure: insufficient data, with the reason")
  {
    const LevelVerdict v({pass("Regular"), GateOutcome::skipped("Multi-split", "series too short to slice"),
                          pass("MetaSel"), pass("RegimeMix")});
    REQUIRE_FALSE(v.passed());
    REQUIRE(v.getKind() == VerdictKind::InsufficientData);
    REQUIRE(std::string(v.getLabel()) == "INSUFFICIENT DATA");
    REQUIRE(v.getReason() == "skipped: Multi-split (series too short to slice)");
  }
  SECTION("a failure outweighs a skip; both are named")
  {
    const LevelVerdict v({fail("Regular"), GateOutcome::skipped("RegimeMix", "fewer than 2 volatility regimes present"),
                          pass("MetaSel"), fail("Multi-split")});
    REQUIRE(v.getKind() == VerdictKind::Failed);
    REQUIRE(v.getReason() == "failed: Regular, Multi-split; skipped: RegimeMix (fewer than 2 volatility regimes present)");
  }
  SECTION("verdicts without gates")
  {
    const auto i = LevelVerdict::insufficientData("fewer than 2 closed trades");
    REQUIRE(i.getKind() == VerdictKind::InsufficientData);
    REQUIRE_FALSE(i.passed());
    REQUIRE(i.getReason() == "fewer than 2 closed trades");
    REQUIRE(i.getGates().empty());
    const auto f = LevelVerdict::failed("error: boom");
    REQUIRE(f.getKind() == VerdictKind::Failed);
    REQUIRE(std::string(f.getLabel()) == "FAIL");
  }
}

TEST_CASE("medianOf: middle value, or the mean of the two middle values", "[MetaVerdict]")
{
  using Num = num::DefaultNumber;
  REQUIRE(medianOf(std::vector<Num>{Num("0.30"), Num("0.10"), Num("0.20")}) == Num("0.20"));
  // Even count: the mean of the middle two, not the upper one
  REQUIRE(medianOf(std::vector<Num>{Num("0.40"), Num("0.10"), Num("0.30"), Num("0.20")}) == Num("0.25"));
  REQUIRE(medianOf(std::vector<Num>{Num("-0.05")}) == Num("-0.05"));
  REQUIRE(medianOf(std::vector<double>{4.0, 1.0}) == 2.5);
  REQUIRE_THROWS_AS(medianOf(std::vector<Num>{}), std::invalid_argument);
}
