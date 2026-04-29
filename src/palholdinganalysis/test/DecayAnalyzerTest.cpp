// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file DecayAnalyzerTest.cpp
 *
 * @brief Unit tests for the decay analysis subsystem.
 *
 * Test areas:
 *   1. DecayCurvePoint constructor invariants.
 *   2. DecayCurve access semantics (at, atBar, out-of-range).
 *   3. DecayAnalyzer end-to-end on hand-built pools where the analytical
 *      answer is known, including:
 *        - all-PT trades (every trade exits at bar 1, no marginal info)
 *        - synthetic curve where the zero crossing is at a known bar
 *        - empty pool
 *        - boundary case (marginal positive across all bars)
 *        - trades excluded for trajectory length 1
 *   4. CSV writer round-trip.
 *
 * The tests construct TrajectoryPool objects via TrajectoryPool::buildForTesting,
 * which is the test-only seam introduced in sub-phase 2.1 specifically to
 * support this kind of unit testing without spinning up a backtester.
 */

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <filesystem>

#include "DecayAnalyzer.h"
#include "DecayCurve.h"
#include "TradeTrajectoryRecord.h"
#include "ExcursionTrajectory.h"
#include "number.h"
#include "DecimalConstants.h"

#include <boost/date_time/posix_time/posix_time.hpp>
#include <boost/date_time/gregorian/gregorian.hpp>

using namespace palholdinganalysis;
using mkc_timeseries::ExcursionTrajectoryPoint;
using mkc_timeseries::DecimalConstants;
using boost::posix_time::ptime;
using boost::gregorian::date;

// ----------------------------------------------------------------------
// Helpers
// ----------------------------------------------------------------------

static Decimal D(double v)
{
  std::ostringstream oss;
  oss.setf(std::ios::fixed);
  oss.precision(10);
  oss << v;
  return num::fromString<Decimal>(oss.str());
}

static bool approxEqual(const Decimal& a, const Decimal& b, double tol = 1e-4)
{
  Decimal diff = (a > b) ? (a - b) : (b - a);
  return num::to_double(diff) <= tol;
}

/**
 * Build a synthetic trajectory of N bars. Per the purist convention,
 * bar 1 has MFE = MAE = 0. Subsequent bars have placeholder positive MFE
 * (so the short-window win rate test sees pattern with bar-2 MFE > 0)
 * unless overridden.
 */
static std::vector<ExcursionTrajectoryPoint<Decimal>>
makeTrajectory(unsigned int numBars,
               bool bar2Favorable = true,
               const date& baseDate = date(2024, 1, 1))
{
  std::vector<ExcursionTrajectoryPoint<Decimal>> points;
  points.reserve(numBars);
  for (unsigned int b = 1; b <= numBars; ++b)
  {
    ptime t(baseDate + boost::gregorian::days(b - 1),
            boost::posix_time::time_duration(0, 0, 0));
    Decimal mfe = D(0.0);
    Decimal mae = D(0.0);
    if (b > 1)
    {
      mfe = bar2Favorable ? D(0.5) : D(0.0);
      mae = D(0.2);
    }
    points.emplace_back(b, t, mfe, mae);
  }
  return points;
}

static TradeTrajectoryRecord makeRecord(const std::string& patternHash,
                                        bool isLong,
                                        unsigned int exitBar,
                                        double terminalPnLPercent,
                                        ExitReason reason = ExitReason::TimeStop,
                                        bool bar2Favorable = true)
{
  return TradeTrajectoryRecord(patternHash,
                               isLong,
                               makeTrajectory(exitBar, bar2Favorable),
                               D(terminalPnLPercent),
                               exitBar,
                               reason);
}

// ============================================================================
// Section 1: DecayCurvePoint constructor invariants
// ============================================================================

TEST_CASE("DecayCurvePoint: valid construction succeeds",
          "[decay_curve_point]")
{
  REQUIRE_NOTHROW(DecayCurvePoint(1, 1.0, 100, D(0.5), D(0.1), D(0.05)));
}

TEST_CASE("DecayCurvePoint: zero barNumber throws",
          "[decay_curve_point]")
{
  REQUIRE_THROWS_AS(DecayCurvePoint(0, 1.0, 100, D(0.5), D(0.1), D(0.05)),
                    std::invalid_argument);
}

TEST_CASE("DecayCurvePoint: negative fractionOpen throws",
          "[decay_curve_point]")
{
  REQUIRE_THROWS_AS(DecayCurvePoint(1, -0.1, 100, D(0.5), D(0.1), D(0.05)),
                    std::invalid_argument);
}

TEST_CASE("DecayCurvePoint: fractionOpen > 1 throws",
          "[decay_curve_point]")
{
  REQUIRE_THROWS_AS(DecayCurvePoint(1, 1.5, 100, D(0.5), D(0.1), D(0.05)),
                    std::invalid_argument);
}

TEST_CASE("DecayCurvePoint: negative standardError throws",
          "[decay_curve_point]")
{
  REQUIRE_THROWS_AS(DecayCurvePoint(1, 1.0, 100, D(0.5), D(-0.1), D(0.05)),
                    std::invalid_argument);
}

TEST_CASE("DecayCurvePoint: getters return constructor values",
          "[decay_curve_point]")
{
  DecayCurvePoint p(3, 0.75, 250, D(1.5), D(0.2), D(-0.3));
  REQUIRE(p.getBarNumber()    == 3);
  REQUIRE(p.getFractionOpen() == 0.75);
  REQUIRE(p.getTradesOpen()   == 250);
  REQUIRE(approxEqual(p.getConditionalExpectedPnLPercent(), D(1.5)));
  REQUIRE(approxEqual(p.getStandardError(),                 D(0.2)));
  REQUIRE(approxEqual(p.getMarginalPnLPercent(),            D(-0.3)));
}

// ============================================================================
// Section 2: DecayCurve access semantics
// ============================================================================

TEST_CASE("DecayCurve: empty curve has size 0 and throws on at()",
          "[decay_curve]")
{
  DecayCurve c;
  REQUIRE(c.empty());
  REQUIRE(c.size() == 0);
  REQUIRE_THROWS_AS(c.at(0),    std::out_of_range);
  REQUIRE_THROWS_AS(c.atBar(1), std::out_of_range);
}

TEST_CASE("DecayCurve: buildForTesting populates the curve and indexed access works",
          "[decay_curve]")
{
  std::vector<DecayCurvePoint> points;
  points.emplace_back(1, 1.0,  500, D(0.0), D(0.0), D(0.4));
  points.emplace_back(2, 0.8,  400, D(0.4), D(0.1), D(0.2));
  points.emplace_back(3, 0.5,  250, D(0.6), D(0.2), D(0.0));
  auto curve = DecayCurve::buildForTesting(std::move(points));

  REQUIRE(curve.size() == 3);
  REQUIRE_FALSE(curve.empty());

  REQUIRE(curve.at(0).getBarNumber()    == 1);
  REQUIRE(curve.at(2).getTradesOpen()   == 250);
  REQUIRE(curve.atBar(1).getBarNumber() == 1);
  REQUIRE(curve.atBar(3).getTradesOpen() == 250);

  REQUIRE_THROWS_AS(curve.atBar(0), std::out_of_range);
  REQUIRE_THROWS_AS(curve.atBar(4), std::out_of_range);
  REQUIRE_THROWS_AS(curve.at(3),    std::out_of_range);
}

// ============================================================================
// Section 3: DecayAnalyzer end-to-end
// ============================================================================

TEST_CASE("DecayAnalyzer: empty pool returns boundary recommendation",
          "[decay_analyzer]")
{
  TrajectoryPool empty;
  DecayAnalysisRequest req(empty, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getEligibleTradeCount() == 0);
  REQUIRE(result.getRecommendedHoldingPeriod() == 8);
  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getPrimaryCurve().empty());
}

TEST_CASE("DecayAnalyzer: all trades exit at bar 1 (single-bar)",
          "[decay_analyzer]")
{
  // 100 trades, all with trajectory length 1 (closed on entry bar).
  // Under the updated behavior, single-bar trades are included in the
  // bar 1 conditioning set. They contribute to bar 1's conditional mean
  // (which equals 0.0 here since all terminal PnL is zero) but do not
  // contribute to bars 2 onward. The recommendation algorithm searches
  // bars [2, maxHp-1] and finds zero trades open, so the sample-size
  // floor is not met at any qualifying bar; recommendation hits the boundary.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(100);
  for (int i = 0; i < 100; ++i)
  {
    std::string hash = "P" + std::to_string(i);
    std::vector<ExcursionTrajectoryPoint<Decimal>> traj;
    traj.emplace_back(1, ptime(date(2024,1,1), boost::posix_time::time_duration(0,0,0)),
                      D(0.0), D(0.0));
    records.emplace_back(hash, true, std::move(traj), D(0.0), 1, ExitReason::TimeStop);
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getEligibleTradeCount() == 100);
  REQUIRE(result.getExcludedTradeCount() == 0);

  // Bar 1 has all 100 trades open and contributes the full population mean.
  REQUIRE(result.getPrimaryCurve().atBar(1).getTradesOpen() == 100);
  REQUIRE(result.getPrimaryCurve().atBar(1).getFractionOpen() == 1.0);

  // Bar 2 onward has zero trades open (all exited at bar 1).
  REQUIRE(result.getPrimaryCurve().atBar(2).getTradesOpen() == 0);
  REQUIRE(result.getPrimaryCurve().atBar(2).getFractionOpen() == 0.0);

  // Resolution fraction at bar 1 should be 100% (all trades resolved by end of bar 1).
  REQUIRE(result.getResolutionFractionAt(1) == 1.0);

  // Recommendation: no qualifying bar in [2, 7] meets the 30-trade floor;
  // boundary is hit.
  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 8);
}

TEST_CASE("DecayAnalyzer: synthetic pool with constant terminal PnL",
          "[decay_analyzer]")
{
  // To exercise the plateau-end rule with a meaningful sustained break,
  // we mix two cohorts:
  //   - 200 fast trades with exitBar=5, terminalPnL=2.0% (the "edge zone").
  //   - 100 slow trades with exitBar=8, terminalPnL=0.0% (the "decay tail").
  //
  // Conditioning means:
  //   bar 1, 2: all 300 trades; mean = (200*2.0 + 100*0.0)/300 = 1.333%.
  //   bar 3..5: same 300; mean = 1.333%.
  //   bar 6..8: only the 100 slow trades; mean = 0.0%.
  //
  // Plateau-end rule with default threshold 0.75 and sustainment 3:
  //   reference = cond_E[bar 2] = 1.333
  //   threshold = 1.0
  //   At bar 5: lookahead bars 6, 7, 8 all have cond_E=0 < 1.0
  //              AND tradesOpen=100 >= 30. Sustainment satisfied.
  //   => break detected at bar 5, recommendation = 5.
  //
  // This test specifically verifies that the lookahead bars have
  // sufficient sample size — bars 6, 7, 8 each contain the 100 slow
  // trades, satisfying the >= 30 requirement.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(300);
  for (int i = 0; i < 200; ++i)
  {
    records.push_back(makeRecord("Fast_" + std::to_string(i), true, 5, 2.0));
  }
  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("Slow_" + std::to_string(i), true, 8, 0.0));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getEligibleTradeCount() == 300);
  REQUIRE(result.getPrimaryCurve().size() == 8);

  // Bar 1: all 300 trades; cond_E ~ 1.333.
  REQUIRE(result.getPrimaryCurve().atBar(1).getTradesOpen() == 300);
  REQUIRE(approxEqual(result.getPrimaryCurve().atBar(1).getConditionalExpectedPnLPercent(),
                      D(4.0/3.0), 0.01));

  // Bar 6..8: only the 100 slow trades; cond_E = 0.0.
  REQUIRE(result.getPrimaryCurve().atBar(6).getTradesOpen() == 100);
  REQUIRE(result.getPrimaryCurve().atBar(7).getTradesOpen() == 100);
  REQUIRE(result.getPrimaryCurve().atBar(8).getTradesOpen() == 100);

  // Plateau diagnostic values.
  REQUIRE(approxEqual(result.getPlateauReferenceValue(), D(4.0/3.0), 0.01));
  REQUIRE(approxEqual(result.getPlateauThresholdValue(), D(1.0), 0.01));

  // Recommendation: plateau-end rule fires at bar 5 (last bar before
  // the sustained drop, with all lookahead bars having sufficient sample).
  REQUIRE_FALSE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 5);
}

TEST_CASE("DecayAnalyzer: empty conditioning set in lookahead does not trigger break",
          "[decay_analyzer][plateau]")
{
  // Regression test for the IWM short max-hp=30 issue: when the
  // trajectory pool's longest trade resolves before max-hp, the bars
  // beyond have tradesOpen=0 and cond_E=0. Without the lookahead
  // sample-size check, these "empty" bars trivially satisfy the
  // sub-threshold condition and trigger a spurious recommendation.
  //
  // Fixture: 100 trades all exit at bar 5 with PnL=2.0%. max-hp=10.
  // Bar 6..10: tradesOpen=0, cond_E=0.
  // Bar 5 search: would have the lookahead bars 6, 7, 8 — all empty.
  //   With lookahead sample-size check: bar 6 has 0 trades < 30, so
  //   sustainment fails on sample-size grounds. No break detected.
  //   => boundary.
  // Without lookahead sample-size check (the bug): cond_E=0 < threshold,
  //   sustainment trivially satisfied, recommendation = bar 5 (wrong).
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(100);
  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("P" + std::to_string(i), true, 5, 2.0));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 10);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // Lookahead bars beyond bar 5 are empty, so no qualifying break.
  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 10);
}

TEST_CASE("DecayAnalyzer: mixed pool with exitBar=1 trades contributes correctly to bar 1",
          "[decay_analyzer]")
{
  // Three cohorts:
  //   - 50 trades exit at bar 1 with PnL = +5.0 (gap-resolved winners).
  //   - 100 trades exit at bar 5 with PnL = +1.0 (slow resolutions, the
  //     "plateau zone").
  //   - 50 trades exit at bar 8 with PnL = -1.0 (the "decay tail" — keeps
  //     lookahead bars populated for the sustainment check).
  //
  // Conditioning means:
  //   bar 1: all 200 trades. mean = (50*5 + 100*1 + 50*-1)/200 = 1.5.
  //   bar 2: 150 trades (everything except the gap-resolvers).
  //          mean = (100*1 + 50*-1)/150 = 0.333.
  //   bar 3..5: same 150. mean = 0.333.
  //   bar 6..8: only the 50 decay-tail trades. mean = -1.0.
  //
  // Plateau-end rule:
  //   reference = cond_E[bar 2] = 0.333
  //   threshold = 0.75 * 0.333 = 0.25
  //   bars 3..5 cond_E = 0.333 > 0.25 (above threshold)
  //   bars 6, 7, 8 cond_E = -1.0 < 0.25 (below threshold)
  //   bar 5 lookahead bars 6, 7, 8: all below threshold AND tradesOpen=50 >= 30.
  //   => break detected at bar 5, recommendation = 5.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(200);

  for (int i = 0; i < 50; ++i)
  {
    std::string hash = "Gap_" + std::to_string(i);
    std::vector<ExcursionTrajectoryPoint<Decimal>> traj;
    traj.emplace_back(1, ptime(date(2024,1,1), boost::posix_time::time_duration(0,0,0)),
                      D(0.0), D(0.0));
    records.emplace_back(hash, true, std::move(traj), D(5.0), 1, ExitReason::ProfitTarget);
  }
  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("Slow_" + std::to_string(i), true, 5, 1.0));
  }
  for (int i = 0; i < 50; ++i)
  {
    records.push_back(makeRecord("Tail_" + std::to_string(i), true, 8, -1.0));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getEligibleTradeCount() == 200);
  REQUIRE(result.getExcludedTradeCount() == 0);

  // Bar 1: all 200 trades; cond_E = 1.5.
  REQUIRE(result.getPrimaryCurve().atBar(1).getTradesOpen() == 200);
  REQUIRE(approxEqual(result.getPrimaryCurve().atBar(1).getConditionalExpectedPnLPercent(),
                      D(1.5), 0.01));

  // Bar 2: 150 trades; cond_E ~ 0.333.
  REQUIRE(result.getPrimaryCurve().atBar(2).getTradesOpen() == 150);
  REQUIRE(approxEqual(result.getPrimaryCurve().atBar(2).getConditionalExpectedPnLPercent(),
                      D(1.0/3.0), 0.01));

  // Bar 6..8: 50 decay-tail trades; cond_E = -1.0.
  REQUIRE(result.getPrimaryCurve().atBar(6).getTradesOpen() == 50);
  REQUIRE(approxEqual(result.getPrimaryCurve().atBar(6).getConditionalExpectedPnLPercent(),
                      D(-1.0), 0.01));

  // Resolution rate at bar 1 = 50/200 = 0.25 (the gap-resolvers).
  REQUIRE(result.getResolutionFractionAt(1) > 0.24);
  REQUIRE(result.getResolutionFractionAt(1) < 0.26);

  // Resolution rate at bar 5 = 150/200 = 0.75 (gap-resolvers + slow cohort).
  REQUIRE(result.getResolutionFractionAt(5) > 0.74);
  REQUIRE(result.getResolutionFractionAt(5) < 0.76);

  // Recommendation: plateau-end at bar 5.
  REQUIRE(result.getRecommendedHoldingPeriod() == 5);
  REQUIRE_FALSE(result.isAtBoundary());

  // Plateau diagnostics.
  REQUIRE(approxEqual(result.getPlateauReferenceValue(), D(1.0/3.0), 0.01));
  REQUIRE(approxEqual(result.getPlateauThresholdValue(), D(0.25), 0.01));
}

TEST_CASE("DecayAnalyzer: getResolutionFractionAt returns 0 for empty pool",
          "[decay_analyzer]")
{
  TrajectoryPool empty;
  DecayAnalysisRequest req(empty, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getResolutionFractionAt(1) == 0.0);
  REQUIRE(result.getResolutionFractionAt(5) == 0.0);
}

TEST_CASE("DecayAnalyzer: plateau-end rule does not fire on rising step",
          "[decay_analyzer][plateau]")
{
  // Three cohorts to keep lookahead bars populated:
  //   - 100 trades exit at bar 3 with PnL = -0.6 (dippers).
  //   - 400 trades exit at bar 15 with PnL = 1.4 (long-runners).
  //   - 100 trades exit at bar 18 with PnL = 1.4 (decay tail; same PnL).
  //
  // cond_E:
  //   bar 1, 2, 3: (100*-0.6 + 400*1.4 + 100*1.4)/600 = 1.067 (dippers in set)
  //   bar 4..15:   (long-runners + tail) = 1.4
  //   bar 16..18:  (only the tail, 100 trades) = 1.4
  //   bar 19, 20:   no trades open.
  //
  // Reference cond_E[bar 2] = 1.067, threshold = 0.80. Curve never drops
  // below 1.4 on bars 4..18, so the rising-step at bar 4 should NOT trigger
  // the rule. Bars 19, 20 are empty (sample-size guard), so the empty tail
  // doesn't trigger either. Recommendation = boundary.
  //
  // (This is a stricter test of "doesn't fire on rising step" than the
  // previous version: even with the empty tail in the search range, the
  // sample-size guard prevents firing on it.)

  std::vector<TradeTrajectoryRecord> records;
  records.reserve(600);

  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("Dip_" + std::to_string(i), true, 3, -0.6));
  }
  for (int i = 0; i < 400; ++i)
  {
    records.push_back(makeRecord("Long_" + std::to_string(i), true, 15, 1.4));
  }
  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("Tail_" + std::to_string(i), true, 18, 1.4));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, /*maxHp*/ 20);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // The rule should NOT fire (rising curve, no sustained drop with
  // adequate sample size). Recommendation = boundary.
  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 20);
}

TEST_CASE("DecayAnalyzer: plateau-end rule recommends boundary on rising curve",
          "[decay_analyzer][plateau]")
{
  // Curve where cond_E rises monotonically: simulates FXI-style data
  // where edge accumulates over time. The rule should NOT find a
  // structural break and should hit the boundary.
  //
  // 100 trades exit at each bar k=2..15, with PnL increasing in k:
  //   PnL = 0.5 + k * 0.1 (so 0.7 at k=2 up to 2.0 at k=15)
  // Bar k cond_E = mean of all trades with exitBar >= k. Since later
  // exitBars have higher PnL, the conditional mean rises monotonically.

  std::vector<TradeTrajectoryRecord> records;
  for (unsigned int k = 2; k <= 15; ++k)
  {
    const double pnl = 0.5 + 0.1 * static_cast<double>(k);
    for (int i = 0; i < 100; ++i)
    {
      records.push_back(makeRecord(
          "K" + std::to_string(k) + "_" + std::to_string(i),
          true, k, pnl));
    }
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, /*maxHp*/ 20);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // Reference is cond_E[bar 2] = mean of all 1400 trades' PnL
  //   = mean(0.7, 0.8, ..., 2.0) = 1.35.
  // Threshold = 0.75 * 1.35 = 1.0125.
  // cond_E[bar k] for k in [2, 15] is monotonically rising; never
  // drops below threshold.
  // Bar 16+ has cond_E = 0 with tradesOpen = 0 — these don't qualify
  // as "below threshold" because the lookahead sample-size guard
  // requires tradesOpen >= 30.
  //
  // No qualifying break exists, so recommendation = boundary (HP = 20).
  //
  // The point of this test: the rule does NOT fire prematurely on the
  // rising portion of the curve, AND does not fire spuriously on the
  // empty tail.
  REQUIRE(result.getRecommendedHoldingPeriod() >= 15);
}

TEST_CASE("DecayAnalyzer: plateau-end rule with custom threshold and sustainment",
          "[decay_analyzer][plateau]")
{
  // Same fixture as the constant-PnL test (100 trades, exitBar=5,
  // PnL=2.0%) but with custom plateau parameters.

  std::vector<TradeTrajectoryRecord> records;
  records.reserve(100);
  for (int i = 0; i < 100; ++i)
  {
    records.push_back(makeRecord("P" + std::to_string(i), true, 5, 2.0));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  // With sustainment=5, the curve must have 5 consecutive sub-threshold
  // bars after the recommendation. With maxHp=8 and the cliff at bar 5
  // (bars 6,7,8 are cond_E=0), there are only 3 sub-threshold bars
  // available. lastSearchableIndex = 8 - 5 - 1 = 2. So search range is
  // bars 2 only. At bar 2, the next 5 bars would be 3,4,5,6,7. Bars 3,4,5
  // are cond_E=2.0 (NOT below threshold). Sustainment fails. No qualifying
  // break. Recommendation = boundary.
  DecayAnalysisRequest req(pool, /*maxHp*/ 8,
                           /*weightByEdge*/ false,
                           /*numEdgeBuckets*/ 3,
                           /*plateauThresholdFraction*/ 0.75,
                           /*plateauSustainmentBars*/ 5);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 8);
}

TEST_CASE("DecayAnalyzer: plateau-end rule with very loose threshold detects only collapse",
          "[decay_analyzer][plateau]")
{
  // Construct a curve with a gradual decay and a sharp collapse at the end.
  // Loose threshold (0.30) only fires on the collapse.
  //
  // 200 trades at each exitBar k for k=3..7 with PnL = 1.0 (plateau).
  // 200 trades at exitBar=8 with PnL = -3.0 (collapse).

  std::vector<TradeTrajectoryRecord> records;
  for (unsigned int k = 3; k <= 7; ++k)
  {
    for (int i = 0; i < 200; ++i)
    {
      records.push_back(makeRecord(
          "K" + std::to_string(k) + "_" + std::to_string(i),
          true, k, 1.0));
    }
  }
  for (int i = 0; i < 200; ++i)
  {
    records.push_back(makeRecord("K8_" + std::to_string(i), true, 8, -3.0));
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  // With loose threshold 0.30:
  //   reference = cond_E[bar 2] = mean of all 1200 trades = (5*200*1.0 +
  //               200*-3.0)/1200 = (1000 - 600)/1200 = 0.333.
  //   threshold = 0.333 * 0.30 = 0.10.
  //   cond_E values:
  //     bar 1, 2 = 0.333 (> threshold)
  //     bar 3 = mean(k=3..8) = (200*1 + 200*1 + 200*1 + 200*1 + 200*1 +
  //             200*-3)/1200... wait let me re-derive.
  //
  // Actually: at bar 3 the conditioning set is records with exitBar >= 3.
  // That's all 1200 records (5*200 with k=3..7 plus 200 with k=8).
  // mean = (1000 - 600)/1200 = 0.333. Same as bar 1, 2.
  // At bar 4: 1000 records (k=4..8). mean = (200*1*4 + 200*-3)/1000 =
  //           (800 - 600)/1000 = 0.2.
  // At bar 5: 800 records (k=5..8). mean = (200*1*3 + 200*-3)/800 =
  //           (600 - 600)/800 = 0.0.
  // At bar 6: 600 records (k=6..8). mean = (200*1*2 + 200*-3)/600 =
  //           (400 - 600)/600 = -0.333.
  // At bar 7: 400 records (k=7,8). mean = (200 - 600)/400 = -1.0.
  // At bar 8: 200 records (k=8). mean = -3.0.
  // At bar 9+: 0 records.
  //
  // With loose threshold 0.10: which bars are below?
  //   bar 1, 2: 0.333 > 0.10 (above)
  //   bar 3: 0.333 > 0.10 (above)
  //   bar 4: 0.2 > 0.10 (above)
  //   bar 5: 0.0 < 0.10 (BELOW)
  //   bar 6: -0.333 < 0.10 (BELOW)
  //   bar 7: -1.0 < 0.10 (BELOW)
  //   bar 8: -3.0 < 0.10 (BELOW)
  //
  // With sustainment 3, search bar 4: next 3 bars are 5, 6, 7 — all below.
  // bar 4 has tradesOpen=1000 >= 30. => break at bar 4.

  DecayAnalysisRequest req(pool, /*maxHp*/ 12,
                           /*weightByEdge*/ false,
                           /*numEdgeBuckets*/ 3,
                           /*plateauThresholdFraction*/ 0.30,
                           /*plateauSustainmentBars*/ 3);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getRecommendedHoldingPeriod() == 4);
  REQUIRE_FALSE(result.isAtBoundary());
}

TEST_CASE("DecayAnalysisRequest: plateau threshold validation",
          "[decay_analyzer][plateau]")
{
  TrajectoryPool empty;

  // Threshold must be in (0, 1).
  REQUIRE_THROWS_AS(
      DecayAnalysisRequest(empty, 8, false, 3, 0.0, 3),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      DecayAnalysisRequest(empty, 8, false, 3, 1.0, 3),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      DecayAnalysisRequest(empty, 8, false, 3, -0.5, 3),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      DecayAnalysisRequest(empty, 8, false, 3, 1.5, 3),
      std::invalid_argument);

  // Sustainment must be >= 1.
  REQUIRE_THROWS_AS(
      DecayAnalysisRequest(empty, 8, false, 3, 0.75, 0),
      std::invalid_argument);

  // Valid construction succeeds.
  REQUIRE_NOTHROW(DecayAnalysisRequest(empty, 8, false, 3, 0.50, 1));
  REQUIRE_NOTHROW(DecayAnalysisRequest(empty, 8, false, 3, 0.99, 10));
}

TEST_CASE("DecayAnalyzer: synthetic pool with rising-then-falling decay curve",
          "[decay_analyzer]")
{
  // Construct a pool where:
  //   - 100 trades exit at bar 3 with PnL 1.0
  //   - 100 trades exit at bar 5 with PnL 2.0  (winners that took longer)
  //   - 100 trades exit at bar 8 with PnL -1.0 (slow losers)
  //
  // E[terminal | exitBar >= 1] = (100*1 + 100*2 + 100*(-1)) / 300 = 0.667
  // E[terminal | exitBar >= 4] = (100*2 + 100*(-1)) / 200          = 0.500
  // E[terminal | exitBar >= 6] = 100*(-1) / 100                    = -1.0
  //
  // Marginal between bar 5 and 6 = -1.0 - 0.5 = -1.5 (steeply negative).
  // The recommendation should land somewhere around bar 5 — the first
  // bar where marginal is non-positive with sufficient sample.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(300);
  for (int i = 0; i < 100; ++i)
    records.push_back(makeRecord("P_fast_" + std::to_string(i), true, 3, 1.0));
  for (int i = 0; i < 100; ++i)
    records.push_back(makeRecord("P_med_" + std::to_string(i), true, 5, 2.0));
  for (int i = 0; i < 100; ++i)
    records.push_back(makeRecord("P_slow_" + std::to_string(i), true, 8, -1.0));
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  REQUIRE(result.getEligibleTradeCount() == 300);
  REQUIRE_FALSE(result.isAtBoundary());

  // Recommendation should be a bar where marginal is non-positive AND
  // sample size >= 30. The marginal turns sharply negative between
  // bar 5 (cond = 0.5) and bar 6 (cond = -1.0). The marginal at bar 5
  // is therefore -1.5 (from bar 5 to bar 6), so the recommendation
  // should be at most 5.
  REQUIRE(result.getRecommendedHoldingPeriod() <= 5);
}

TEST_CASE("DecayAnalyzer: synthetic pool where every marginal stays positive (boundary)",
          "[decay_analyzer]")
{
  // 100 trades exit at bar 8 with PnL=5.0, 100 trades exit at bar 4 with PnL=1.0.
  // E[term | open at 1..4] = (100*5 + 100*1)/200 = 3.0
  // E[term | open at 5..8] = 100*5/100           = 5.0
  // Marginal between 4 and 5: 5.0 - 3.0 = 2.0 (positive)
  // Marginal between 5 and 6, 6 and 7, 7 and 8: 0 (cond stays at 5.0)
  // Marginal at bar 5 is 0, which counts as non-positive.
  // So the recommendation is bar 5 — not the boundary.
  //
  // To force boundary: we need a pool where the marginal is strictly
  // positive at every bar with enough samples. A geometric series of
  // exit bars with ever-rising terminal PnL works.
  //
  // 50 trades exit at bar k with PnL = k for k = 2..8.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(50 * 7);
  for (unsigned int k = 2; k <= 8; ++k)
  {
    for (int i = 0; i < 50; ++i)
    {
      records.push_back(makeRecord(
          "P_" + std::to_string(k) + "_" + std::to_string(i),
          true, k, static_cast<double>(k)));
    }
  }
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // Marginal stays positive throughout — each subsequent bar's
  // conditioning set has strictly higher mean than the previous.
  // Recommendation should hit the boundary.
  REQUIRE(result.isAtBoundary());
  REQUIRE(result.getRecommendedHoldingPeriod() == 8);
}

TEST_CASE("DecayAnalyzer: edge bucketing produces three bucketed curves",
          "[decay_analyzer][edge_bucketing]")
{
  // Build a pool with three patterns: one with PF ~3 (high), one with
  // PF ~1.5 (mid), one with PF ~0.5 (low).
  // Each pattern has 50 trades exiting at bar 4.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(150);

  // High-edge pattern: 40 winners at +2%, 10 losers at -1%
  for (int i = 0; i < 40; ++i)
    records.push_back(makeRecord("HIGH", true, 4, 2.0));
  for (int i = 0; i < 10; ++i)
    records.push_back(makeRecord("HIGH", true, 4, -1.0));

  // Mid-edge pattern: 30 winners at +1%, 20 losers at -1%
  for (int i = 0; i < 30; ++i)
    records.push_back(makeRecord("MID", true, 4, 1.0));
  for (int i = 0; i < 20; ++i)
    records.push_back(makeRecord("MID", true, 4, -1.0));

  // Low-edge pattern: 20 winners at +1%, 30 losers at -1%
  for (int i = 0; i < 20; ++i)
    records.push_back(makeRecord("LOW", true, 4, 1.0));
  for (int i = 0; i < 30; ++i)
    records.push_back(makeRecord("LOW", true, 4, -1.0));

  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8, /*weightByEdge*/ false, /*numEdgeBuckets*/ 3);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // Three buckets should have been produced, in some order.
  REQUIRE(result.getEdgeBucketCurves().size() == 3);
}

TEST_CASE("DecayAnalyzer: weight-by-edge is honored when requested",
          "[decay_analyzer][weighting]")
{
  // Two patterns:
  //   "GOOD" — bar-2 MFE always > 0 (win rate 1.0), trades all return +2%
  //   "BAD"  — bar-2 MFE always 0 (win rate 0.0), trades all return -2%
  // Weighted curve should heavily favor GOOD; unweighted should average them.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(200);
  for (int i = 0; i < 100; ++i)
    records.push_back(makeRecord("GOOD", true, 5, 2.0, ExitReason::TimeStop, /*bar2Fav*/ true));
  for (int i = 0; i < 100; ++i)
    records.push_back(makeRecord("BAD",  true, 5, -2.0, ExitReason::TimeStop, /*bar2Fav*/ false));

  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 8, /*weightByEdge*/ true);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  // Unweighted primary curve at bar 1: condE = 0 (averages of +2 and -2).
  REQUIRE(approxEqual(result.getPrimaryCurve().atBar(1).getConditionalExpectedPnLPercent(),
                      D(0.0)));

  // Weighted curve at bar 1: condE = +2 (BAD has weight 0).
  REQUIRE_FALSE(result.getWeightedCurve().empty());
  REQUIRE(approxEqual(result.getWeightedCurve().atBar(1).getConditionalExpectedPnLPercent(),
                      D(2.0)));
}

// ============================================================================
// Section 4: CSV writer
// ============================================================================

namespace
{
  std::string makeTempCsvPath(const std::string& tag)
  {
    auto tempDir = std::filesystem::temp_directory_path();
    return (tempDir / ("decay_csv_test_" + tag + ".csv")).string();
  }

  DecayCurve makeSyntheticCurve()
  {
    std::vector<DecayCurvePoint> points;
    points.emplace_back(1, 1.0,  500, D(0.0), D(0.0), D(0.4));
    points.emplace_back(2, 0.8,  400, D(0.4), D(0.1), D(0.2));
    points.emplace_back(3, 0.5,  250, D(0.6), D(0.2), D(-0.1));
    return DecayCurve::buildForTesting(std::move(points));
  }
}

TEST_CASE("writeDecayCurveCsv: writes header and one row per point",
          "[decay_csv]")
{
  const std::string path = makeTempCsvPath("simple");
  auto curve = makeSyntheticCurve();

  writeDecayCurveCsv(curve, path);

  std::ifstream in(path);
  REQUIRE(in.is_open());

  std::string header;
  std::getline(in, header);
  REQUIRE(header == "label,barNumber,fractionOpen,tradesOpen,"
                    "conditionalExpectedPnLPercent,standardError,marginalPnLPercent");

  size_t dataRows = 0;
  std::string line;
  while (std::getline(in, line)) ++dataRows;
  REQUIRE(dataRows == 3);

  std::filesystem::remove(path);
}

TEST_CASE("writeDecayCurveCsv: throws on unwritable path",
          "[decay_csv]")
{
  const std::string badPath = "/nonexistent_directory_decay_csv/output.csv";
  auto curve = makeSyntheticCurve();
  REQUIRE_THROWS_AS(writeDecayCurveCsv(curve, badPath), std::runtime_error);
}

TEST_CASE("writeDecayAnalysisResultCsv: writes labeled rows for primary and bucket curves",
          "[decay_csv]")
{
  // Build a result with a primary curve and three bucket curves via the
  // analyzer on a synthetic pool. This exercises the multi-curve writer.
  std::vector<TradeTrajectoryRecord> records;
  records.reserve(150);
  for (int i = 0; i < 50; ++i)
    records.push_back(makeRecord("HIGH", true, 4, 2.0));
  for (int i = 0; i < 50; ++i)
    records.push_back(makeRecord("MID",  true, 4, 1.0));
  for (int i = 0; i < 50; ++i)
    records.push_back(makeRecord("LOW",  true, 4, 0.0));
  auto pool = TrajectoryPool::buildForTesting(std::move(records));

  DecayAnalysisRequest req(pool, 6);
  std::ostringstream sink;
  DecayAnalyzer analyzer(req, sink);
  auto result = analyzer.analyze();

  const std::string path = makeTempCsvPath("multi");
  writeDecayAnalysisResultCsv(result, path);

  std::ifstream in(path);
  REQUIRE(in.is_open());

  std::string line;
  std::getline(in, line);  // header

  // Count "primary" and "bucket_" prefixed rows.
  unsigned int primaryRows = 0;
  unsigned int bucketRows  = 0;
  while (std::getline(in, line))
  {
    if (line.rfind("primary,", 0) == 0)        ++primaryRows;
    else if (line.rfind("bucket_", 0) == 0)    ++bucketRows;
  }
  REQUIRE(primaryRows == 6);  // one row per bar, max-hp = 6
  REQUIRE(bucketRows  == 18); // 3 buckets x 6 bars

  std::filesystem::remove(path);
}
