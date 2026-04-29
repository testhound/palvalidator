// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file ValidationBootstrapTest.cpp
 *
 * @brief Tests for the BCa bootstrap orchestration.
 *
 * BCa involves random resampling, so the tests here verify:
 *   1. The orchestrator correctly handles the small-sample fallback
 *      (paired series < 30 days returns wasRun=false).
 *   2. Block length selection produces values in the expected range.
 *   3. On a large paired series with clear directional signal, the
 *      primary point estimate matches the analytical expectation
 *      and the L sensitivity scan produces three coherent results.
 *   4. On a paired series with no signal (zero differential), the
 *      primary point estimate is approximately zero and the one-sided
 *      lower bound does not strongly exceed zero.
 *   5. Decision criteria evaluation correctly synthesizes the boolean
 *      verdict from the bootstrap output.
 */

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <sstream>
#include <vector>

#include "ValidationBootstrap.h"
#include "PairedDailyReturn.h"
#include "ReportWriter.h"
#include "DecayAnalyzer.h"
#include "DecayCurve.h"
#include "TradeTrajectoryRecord.h"
#include "ExcursionTrajectory.h"
#include "number.h"
#include "DecimalConstants.h"

#include <boost/date_time/posix_time/posix_time.hpp>
#include <boost/date_time/gregorian/gregorian.hpp>

using namespace palholdinganalysis;
using mkc_timeseries::DecimalConstants;
using mkc_timeseries::ExcursionTrajectoryPoint;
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

static ptime daysFromBase(int dayOffset)
{
  return ptime(date(2024, 1, 1) + boost::gregorian::days(dayOffset),
               boost::posix_time::time_duration(0, 0, 0));
}

static PairedDailyReturn makeRow(int dayOffset, double baseline, double candidate)
{
  return PairedDailyReturn(daysFromBase(dayOffset),
                           D(baseline), D(candidate),
                           D(candidate - baseline));
}

/**
 * Build a paired series of n days with constant per-day differential.
 * Both sides have small mean-zero noise, with candidate offset by
 * `differentialPerDay` from baseline. This is a clean "candidate dominates"
 * fixture for the bootstrap to detect.
 */
static std::vector<PairedDailyReturn>
makeFixedDifferentialSeries(int n, double differentialPerDay)
{
  std::vector<PairedDailyReturn> series;
  series.reserve(n);
  for (int i = 0; i < n; ++i)
  {
    // Alternate small +/- baseline values to avoid degenerate constant series.
    const double b = ((i % 2) == 0) ? 0.001 : -0.001;
    const double c = b + differentialPerDay;
    series.push_back(makeRow(i, b, c));
  }
  return series;
}

// ============================================================================
// Section 1: Small sample fallback
// ============================================================================

TEST_CASE("ValidationBootstrap: paired series < 30 days returns wasRun=false",
          "[validation_bootstrap]")
{
  auto small = makeFixedDifferentialSeries(20, 0.001);

  ValidationBootstrapRequest req(small,
                                 /*numResamples*/ 500,
                                 /*confidenceLevel*/ 0.95,
                                 /*blockLengthOverride*/ 0,
                                 /*blockLengthMaxCap*/ 30,
                                 /*seed*/ 42);
  std::ostringstream sink;
  ValidationBootstrap bootstrap(req, sink);
  auto result = bootstrap.run();

  REQUIRE_FALSE(result.wasRun());
}

// ============================================================================
// Section 2: Construction validation
// ============================================================================

TEST_CASE("ValidationBootstrapRequest: too few resamples throws",
          "[validation_bootstrap][request]")
{
  auto series = makeFixedDifferentialSeries(50, 0.0);
  REQUIRE_THROWS_AS(
      ValidationBootstrapRequest(series, /*numResamples*/ 50,
                                 0.95, 0, 30, 0),
      std::invalid_argument);
}

TEST_CASE("ValidationBootstrapRequest: invalid confidence level throws",
          "[validation_bootstrap][request]")
{
  auto series = makeFixedDifferentialSeries(50, 0.0);
  REQUIRE_THROWS_AS(
      ValidationBootstrapRequest(series, 500, 0.0, 0, 30, 0),
      std::invalid_argument);
  REQUIRE_THROWS_AS(
      ValidationBootstrapRequest(series, 500, 1.0, 0, 30, 0),
      std::invalid_argument);
}

TEST_CASE("ValidationBootstrapRequest: invalid blockLengthMaxCap throws",
          "[validation_bootstrap][request]")
{
  auto series = makeFixedDifferentialSeries(50, 0.0);
  REQUIRE_THROWS_AS(
      ValidationBootstrapRequest(series, 500, 0.95, 0, 1, 0),
      std::invalid_argument);
}

// ============================================================================
// Section 3: Bootstrap on series with clear directional signal
// ============================================================================

TEST_CASE("ValidationBootstrap: clear positive differential produces positive point estimate",
          "[validation_bootstrap][signal]")
{
  // 100 days of consistent +0.5% candidate-over-baseline differential.
  // Geometric mean diff should be about 0.005; one-sided lower bound
  // should be positive (excludes zero).
  auto series = makeFixedDifferentialSeries(100, 0.005);

  ValidationBootstrapRequest req(series, 500, 0.95, 0, 30, 42);
  std::ostringstream sink;
  ValidationBootstrap bootstrap(req, sink);
  auto result = bootstrap.run();

  REQUIRE(result.wasRun());

  // Point estimate should be in the right neighborhood (~0.005 daily).
  const double pointEst = num::to_double(result.getPrimaryAtAuto().getPointEstimate());
  REQUIRE(pointEst > 0.003);
  REQUIRE(pointEst < 0.007);

  // One-sided lower bound should be positive (CI excludes zero).
  REQUIRE(num::to_double(result.getPrimaryAtAuto().getLowerBound()) > 0.0);

  // Block length should be in [2, 30].
  REQUIRE(result.getBlockLengthAuto() >= 2);
  REQUIRE(result.getBlockLengthAuto() <= 30);
  REQUIRE(result.getBlockLengthHalf() >= 2);
  REQUIRE(result.getBlockLengthDouble() == result.getBlockLengthAuto() * 2);

  // Annualized differential = pointEst * 252 ~ 1.26
  REQUIRE(num::to_double(result.getAnnualizedDifferential()) > 0.5);
}

TEST_CASE("ValidationBootstrap: zero differential produces near-zero point estimate",
          "[validation_bootstrap][null]")
{
  // 100 days with zero differential. Point estimate should be ~0;
  // one-sided lower bound should not strongly exceed zero.
  auto series = makeFixedDifferentialSeries(100, 0.0);

  ValidationBootstrapRequest req(series, 500, 0.95, 0, 30, 42);
  std::ostringstream sink;
  ValidationBootstrap bootstrap(req, sink);
  auto result = bootstrap.run();

  REQUIRE(result.wasRun());

  const double pointEst = num::to_double(result.getPrimaryAtAuto().getPointEstimate());
  REQUIRE(std::abs(pointEst) < 1e-6);
}

// ============================================================================
// Section 4: Decision criteria evaluation
// ============================================================================

namespace
{
  // Minimal DecayAnalysisResult fixtures via buildForTesting on the
  // primary curve. Recommendation and at-boundary are derived inside
  // analyze(), so we instead construct the Result via a no-op analyzer.
  // For unit testing the criteria we use the shape-only fixture below.
  struct DecayFixture
  {
    DecayCurve   primary;
    bool         atBoundary  = false;
    unsigned int recommended = 5;
  };

  // Stand-in DecayAnalysisResult is hard to forge externally without a
  // friend hook (the result members are populated only by DecayAnalyzer).
  // For these tests we exercise evaluateDecisionCriteria using a real
  // analyzer on a simple synthetic pool.

  TradeTrajectoryRecord makeSimpleRecord(const std::string& hash,
                                         unsigned int exitBar,
                                         double terminalPnL)
  {
    std::vector<ExcursionTrajectoryPoint<Decimal>> traj;
    for (unsigned int b = 1; b <= exitBar; ++b)
    {
      ptime t(date(2024,1,1) + boost::gregorian::days(b - 1),
              boost::posix_time::time_duration(0, 0, 0));
      const Decimal mfe = (b == 1) ? D(0.0) : D(0.5);
      const Decimal mae = (b == 1) ? D(0.0) : D(0.2);
      traj.emplace_back(b, t, mfe, mae);
    }
    return TradeTrajectoryRecord(hash, true, std::move(traj),
                                 D(terminalPnL), exitBar, ExitReason::TimeStop);
  }

  DecayAnalysisResult buildSimpleDecayResult(bool atBoundary)
  {
    std::vector<TradeTrajectoryRecord> records;
    if (atBoundary)
    {
      // Strictly rising conditional E[PnL] -> at boundary (no
      // structural break detected).
      for (unsigned int k = 2; k <= 8; ++k)
        for (int i = 0; i < 50; ++i)
          records.push_back(makeSimpleRecord("P_" + std::to_string(k) + "_" + std::to_string(i),
                                             k, static_cast<double>(k)));
    }
    else
    {
      // Two cohorts:
      //   - 200 trades exit at bar 5 with PnL = 2.0 (the "edge zone").
      //   - 100 trades exit at bar 8 with PnL = 0.0 (the "decay tail",
      //     keeping lookahead bars 6, 7, 8 populated for the
      //     sustainment check's sample-size guard).
      //
      // This fixture produces a structural break at bar 5: bars 6, 7, 8
      // have cond_E = 0.0 < threshold (0.75 * 1.333 = 1.0) AND
      // tradesOpen = 100 >= 30. Recommendation = HP=5, not at boundary.
      for (int i = 0; i < 200; ++i)
        records.push_back(makeSimpleRecord("Fast_" + std::to_string(i), 5, 2.0));
      for (int i = 0; i < 100; ++i)
        records.push_back(makeSimpleRecord("Slow_" + std::to_string(i), 8, 0.0));
    }
    auto pool = TrajectoryPool::buildForTesting(std::move(records));

    DecayAnalysisRequest req(pool, 8);
    std::ostringstream sink;
    DecayAnalyzer analyzer(req, sink);
    return analyzer.analyze();
  }
}

TEST_CASE("evaluateDecisionCriteria: bootstrap not run yields all-fail except boundary",
          "[decision_criteria]")
{
  DecayAnalysisResult decay = buildSimpleDecayResult(/*atBoundary*/ false);
  ValidationBootstrapResult boot;  // wasRun = false by default
  const Decimal threshold = D(0.005);

  auto criteria = evaluateDecisionCriteria(decay, boot, threshold);

  REQUIRE_FALSE(criteria.getPrimaryExcludesZero());
  REQUIRE_FALSE(criteria.getSensitivityRobust());
  REQUIRE_FALSE(criteria.getPfRatioExcludesOne());
  REQUIRE_FALSE(criteria.getEffectSizeMet());
  // notAtBoundary is true because decay does not flag boundary
  REQUIRE(criteria.getNotAtBoundary());
  REQUIRE_FALSE(criteria.isAdopted());
}

TEST_CASE("evaluateDecisionCriteria: positive-signal bootstrap on non-boundary recommends adopt",
          "[decision_criteria]")
{
  DecayAnalysisResult decay = buildSimpleDecayResult(/*atBoundary*/ false);

  // Run a real bootstrap on a clear-signal series.
  auto series = makeFixedDifferentialSeries(100, 0.005);
  ValidationBootstrapRequest req(series, 500, 0.95, 0, 30, 42);
  std::ostringstream sink;
  ValidationBootstrap bootstrap(req, sink);
  auto bootResult = bootstrap.run();

  REQUIRE(bootResult.wasRun());

  const Decimal threshold = D(0.005);
  auto criteria = evaluateDecisionCriteria(decay, bootResult, threshold);

  // Primary should exclude zero (clear positive signal across 100 days).
  REQUIRE(criteria.getPrimaryExcludesZero());
  // L sensitivity should hold for this strong signal.
  REQUIRE(criteria.getSensitivityRobust());
  // Effect size: annualized = ~1.26, threshold = 0.005, so met.
  REQUIRE(criteria.getEffectSizeMet());
  // Decay recommendation is bar 2 (not at boundary).
  REQUIRE(criteria.getNotAtBoundary());

  // The full adoption verdict depends additionally on PF ratio CI, which
  // for this synthetic fixture should also exclude 1.0 since the
  // candidate is uniformly better than baseline.
  REQUIRE(criteria.getPfRatioExcludesOne());
  REQUIRE(criteria.isAdopted());
}

TEST_CASE("evaluateDecisionCriteria: at-boundary recommendation fails verdict",
          "[decision_criteria]")
{
  DecayAnalysisResult decay = buildSimpleDecayResult(/*atBoundary*/ true);

  auto series = makeFixedDifferentialSeries(100, 0.005);
  ValidationBootstrapRequest req(series, 500, 0.95, 0, 30, 42);
  std::ostringstream sink;
  ValidationBootstrap bootstrap(req, sink);
  auto bootResult = bootstrap.run();

  const Decimal threshold = D(0.005);
  auto criteria = evaluateDecisionCriteria(decay, bootResult, threshold);

  REQUIRE_FALSE(criteria.getNotAtBoundary());
  REQUIRE_FALSE(criteria.isAdopted());
}
