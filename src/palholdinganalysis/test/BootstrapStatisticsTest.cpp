// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file BootstrapStatisticsTest.cpp
 *
 * @brief Unit tests for the three bootstrap statistic functors.
 *
 * Each statistic is a pure function of a vector<PairedDailyReturn> so
 * the tests construct hand-built fixtures where the analytical answer
 * is computable and verify the implementation produces it.
 */

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <sstream>
#include <vector>

#include "BootstrapStatistics.h"
#include "PairedDailyReturn.h"
#include "number.h"
#include "DecimalConstants.h"

#include <boost/date_time/posix_time/posix_time.hpp>
#include <boost/date_time/gregorian/gregorian.hpp>

using namespace palholdinganalysis;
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

static bool approxEqual(const Decimal& a, const Decimal& b, double tol = 1e-5)
{
  Decimal diff = (a > b) ? (a - b) : (b - a);
  return num::to_double(diff) <= tol;
}

static ptime dt(int year, int month, int day)
{
  return ptime(date(year, month, day), boost::posix_time::time_duration(0, 0, 0));
}

static PairedDailyReturn makeRow(int day, double baseline, double candidate)
{
  return PairedDailyReturn(dt(2024, 1, day), D(baseline), D(candidate),
                           D(candidate - baseline));
}

// ============================================================================
// GeometricMeanDifferenceStat
// ============================================================================

TEST_CASE("GeometricMeanDifferenceStat: empty sample returns zero",
          "[bootstrap_stats][geomean]")
{
  GeometricMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> empty;
  REQUIRE(approxEqual(stat(empty), D(0.0)));
}

TEST_CASE("GeometricMeanDifferenceStat: identical baseline and candidate yields zero",
          "[bootstrap_stats][geomean]")
{
  GeometricMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> sample;
  for (int day = 1; day <= 10; ++day)
    sample.push_back(makeRow(day, 0.001, 0.001));
  REQUIRE(approxEqual(stat(sample), D(0.0)));
}

TEST_CASE("GeometricMeanDifferenceStat: candidate compounds faster yields positive",
          "[bootstrap_stats][geomean]")
{
  // Baseline 0% per day, candidate 1% per day.
  // geomean(1+candidate) = 1.01, geomean(1+baseline) = 1.0.
  // Difference = 0.01.
  GeometricMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> sample;
  for (int day = 1; day <= 10; ++day)
    sample.push_back(makeRow(day, 0.0, 0.01));
  REQUIRE(approxEqual(stat(sample), D(0.01), 1e-4));
}

TEST_CASE("GeometricMeanDifferenceStat: candidate worse yields negative",
          "[bootstrap_stats][geomean]")
{
  // Baseline 1% per day, candidate 0% per day. Diff is negative.
  GeometricMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> sample;
  for (int day = 1; day <= 10; ++day)
    sample.push_back(makeRow(day, 0.01, 0.0));
  const Decimal result = stat(sample);
  REQUIRE(result < D(0.0));
  REQUIRE(approxEqual(result, D(-0.01), 1e-4));
}

TEST_CASE("GeometricMeanDifferenceStat: handles mixed positive and negative returns",
          "[bootstrap_stats][geomean]")
{
  // Alternating +1% / -1% on baseline; +2% / -2% on candidate.
  // geomean(1.01 * 0.99) ^ 0.5 = sqrt(0.9999) ~ 0.99995
  // geomean(1.02 * 0.98) ^ 0.5 = sqrt(0.9996) ~ 0.99980
  // Difference is small and negative (volatility drag).
  GeometricMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> sample;
  sample.push_back(makeRow(1,  0.01,  0.02));
  sample.push_back(makeRow(2, -0.01, -0.02));

  const Decimal result = stat(sample);
  // Expected analytical: sqrt(1.02*0.98) - sqrt(1.01*0.99)
  // = 0.99980... - 0.99995... ~ -0.00015
  REQUIRE(num::to_double(result) < 0.0);
  REQUIRE(num::to_double(result) > -0.001);
}

// ============================================================================
// ProfitFactorRatioStat
// ============================================================================

TEST_CASE("ProfitFactorRatioStat: empty sample returns 1",
          "[bootstrap_stats][pf_ratio]")
{
  ProfitFactorRatioStat stat;
  std::vector<PairedDailyReturn> empty;
  REQUIRE(approxEqual(stat(empty), D(1.0)));
}

TEST_CASE("ProfitFactorRatioStat: identical sides yield ratio = 1",
          "[bootstrap_stats][pf_ratio]")
{
  ProfitFactorRatioStat stat;
  std::vector<PairedDailyReturn> sample;
  sample.push_back(makeRow(1,  0.01,  0.01));
  sample.push_back(makeRow(2, -0.005, -0.005));
  sample.push_back(makeRow(3,  0.02,  0.02));
  REQUIRE(approxEqual(stat(sample), D(1.0), 1e-5));
}

TEST_CASE("ProfitFactorRatioStat: candidate has better PF yields ratio > 1",
          "[bootstrap_stats][pf_ratio]")
{
  // Baseline: pos sum = 0.02, neg sum = 0.02 -> PF = 1.0
  // Candidate: pos sum = 0.04, neg sum = 0.02 -> PF = 2.0
  // Ratio = 2.0
  ProfitFactorRatioStat stat;
  std::vector<PairedDailyReturn> sample;
  sample.push_back(makeRow(1,  0.02,  0.04));
  sample.push_back(makeRow(2, -0.02, -0.02));
  REQUIRE(approxEqual(stat(sample), D(2.0), 1e-4));
}

TEST_CASE("ProfitFactorRatioStat: candidate has worse PF yields ratio < 1",
          "[bootstrap_stats][pf_ratio]")
{
  // Baseline: pos = 0.04, neg = 0.02 -> PF = 2.0
  // Candidate: pos = 0.02, neg = 0.02 -> PF = 1.0
  // Ratio = 0.5
  ProfitFactorRatioStat stat;
  std::vector<PairedDailyReturn> sample;
  sample.push_back(makeRow(1,  0.04,  0.02));
  sample.push_back(makeRow(2, -0.02, -0.02));
  REQUIRE(approxEqual(stat(sample), D(0.5), 1e-4));
}

TEST_CASE("ProfitFactorRatioStat: candidate with no losers yields large ratio",
          "[bootstrap_stats][pf_ratio]")
{
  // Baseline: pos = 0.02, neg = 0.02 -> PF = 1.0
  // Candidate: pos = 0.04, neg = 0.0  -> PF = 100 (sentinel)
  // Ratio = 100.0
  ProfitFactorRatioStat stat;
  std::vector<PairedDailyReturn> sample;
  sample.push_back(makeRow(1,  0.02,  0.02));
  sample.push_back(makeRow(2, -0.02,  0.02));
  REQUIRE(approxEqual(stat(sample), D(100.0), 1e-3));
}

// ============================================================================
// ArithmeticMeanDifferenceStat
// ============================================================================

TEST_CASE("ArithmeticMeanDifferenceStat: empty sample returns zero",
          "[bootstrap_stats][arith_mean]")
{
  ArithmeticMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> empty;
  REQUIRE(approxEqual(stat(empty), D(0.0)));
}

TEST_CASE("ArithmeticMeanDifferenceStat: matches mean of differential column",
          "[bootstrap_stats][arith_mean]")
{
  ArithmeticMeanDifferenceStat stat;
  std::vector<PairedDailyReturn> sample;
  // Differentials: 0.001, 0.002, -0.001, 0.0
  // Mean: (0.001 + 0.002 - 0.001 + 0) / 4 = 0.0005
  sample.push_back(makeRow(1, 0.0,    0.001));
  sample.push_back(makeRow(2, 0.001,  0.003));
  sample.push_back(makeRow(3, 0.002,  0.001));
  sample.push_back(makeRow(4, 0.0,    0.0));

  REQUIRE(approxEqual(stat(sample), D(0.0005), 1e-6));
}

TEST_CASE("ArithmeticMeanDifferenceStat: linear in the sample",
          "[bootstrap_stats][arith_mean]")
{
  // Doubling every entry doubles the mean.
  ArithmeticMeanDifferenceStat stat;

  std::vector<PairedDailyReturn> small;
  small.push_back(makeRow(1, 0.0,  0.001));
  small.push_back(makeRow(2, 0.0,  0.002));
  const Decimal smallResult = stat(small);

  std::vector<PairedDailyReturn> doubled;
  doubled.push_back(makeRow(1, 0.0,  0.002));
  doubled.push_back(makeRow(2, 0.0,  0.004));
  const Decimal doubledResult = stat(doubled);

  REQUIRE(approxEqual(doubledResult, smallResult * D(2.0), 1e-6));
}
