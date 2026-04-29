// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file MetastrategyComposerTest.cpp
 *
 * @brief Unit tests for the metastrategy composition and pairing logic.
 *
 * Test areas:
 *   1. PairedDailyReturn constructor invariant (differential consistency).
 *   2. DailyMetastrategySeries access semantics.
 *   3. MetastrategyComposer::compose on hand-built per-pattern inputs:
 *      empty input, single pattern, multi-pattern with disjoint dates,
 *      multi-pattern with overlapping dates (the equal-weight-average
 *      core case), per-day pattern count tracking.
 *   4. pairSeries: matching-date pairing, baseline-only days,
 *      candidate-only days, fully-disjoint date sets.
 *   5. CSV writer: header, row count, ordering, error path.
 *
 * The tests construct DailyMetastrategySeries values via the test-only
 * factory buildForTesting, mirroring the convention used elsewhere in
 * this project for unit-testing without spinning up a backtester.
 */

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <filesystem>

#include "MetastrategyComposer.h"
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

static bool approxEqual(const Decimal& a, const Decimal& b, double tol = 1e-6)
{
  Decimal diff = (a > b) ? (a - b) : (b - a);
  return num::to_double(diff) <= tol;
}

static ptime dt(int year, int month, int day)
{
  return ptime(date(year, month, day), boost::posix_time::time_duration(0, 0, 0));
}

// ============================================================================
// Section 1: PairedDailyReturn constructor invariant
// ============================================================================

TEST_CASE("PairedDailyReturn: valid construction with matching differential succeeds",
          "[paired_daily_return]")
{
  REQUIRE_NOTHROW(PairedDailyReturn(dt(2024, 1, 2), D(0.001), D(0.0015), D(0.0005)));
}

TEST_CASE("PairedDailyReturn: zero returns and zero differential succeed",
          "[paired_daily_return]")
{
  REQUIRE_NOTHROW(PairedDailyReturn(dt(2024, 1, 2), D(0.0), D(0.0), D(0.0)));
}

TEST_CASE("PairedDailyReturn: differential mismatch throws",
          "[paired_daily_return]")
{
  // candidate - baseline = 0.0005, but we pass 0.0010 as the differential.
  REQUIRE_THROWS_AS(
      PairedDailyReturn(dt(2024, 1, 2), D(0.001), D(0.0015), D(0.0010)),
      std::invalid_argument);
}

TEST_CASE("PairedDailyReturn: getters return constructor values",
          "[paired_daily_return]")
{
  PairedDailyReturn r(dt(2024, 6, 17), D(0.002), D(0.0025), D(0.0005));
  REQUIRE(r.getDate()           == dt(2024, 6, 17));
  REQUIRE(approxEqual(r.getBaselineReturn(),  D(0.002)));
  REQUIRE(approxEqual(r.getCandidateReturn(), D(0.0025)));
  REQUIRE(approxEqual(r.getDifferential(),    D(0.0005)));
}

// ============================================================================
// Section 2: DailyMetastrategySeries access semantics
// ============================================================================

TEST_CASE("DailyMetastrategySeries: empty series",
          "[daily_metastrategy_series]")
{
  DailyMetastrategySeries s;
  REQUIRE(s.empty());
  REQUIRE(s.size() == 0);
  REQUIRE_THROWS_AS(s.at(0), std::out_of_range);
}

TEST_CASE("DailyMetastrategySeries: buildForTesting populates and at() works",
          "[daily_metastrategy_series]")
{
  std::vector<DailyMetastrategySeries::Entry> entries;
  entries.emplace_back(dt(2024, 1, 2), D(0.001), 3);
  entries.emplace_back(dt(2024, 1, 3), D(0.0),   0);
  entries.emplace_back(dt(2024, 1, 4), D(-0.002), 5);

  auto series = DailyMetastrategySeries::buildForTesting(std::move(entries));

  REQUIRE(series.size() == 3);
  REQUIRE(series.at(0).getDate() == dt(2024, 1, 2));
  REQUIRE(series.at(0).getPatternsInPosition() == 3);
  REQUIRE(approxEqual(series.at(2).getMetastrategyReturn(), D(-0.002)));
  REQUIRE(series.at(1).getPatternsInPosition() == 0);
  REQUIRE_THROWS_AS(series.at(3), std::out_of_range);
}

// ============================================================================
// Section 3: MetastrategyComposer::compose
// ============================================================================

TEST_CASE("MetastrategyComposer: empty input produces empty series",
          "[composer]")
{
  MetastrategyComposer composer({});
  auto series = composer.compose();
  REQUIRE(series.empty());
}

TEST_CASE("MetastrategyComposer: single pattern with single day",
          "[composer]")
{
  std::vector<PatternDatedReturns> input;
  input.push_back({{dt(2024, 1, 2), D(0.005)}});

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 1);
  REQUIRE(series.at(0).getDate() == dt(2024, 1, 2));
  REQUIRE(series.at(0).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(0).getMetastrategyReturn(), D(0.005)));
}

TEST_CASE("MetastrategyComposer: two patterns with disjoint dates",
          "[composer]")
{
  // Pattern A is in position only on day 1 with return 0.01.
  // Pattern B is in position only on day 2 with return -0.005.
  // Output should have two days, each with patternsInPosition=1.
  std::vector<PatternDatedReturns> input;
  input.push_back({{dt(2024, 1, 2), D(0.01)}});
  input.push_back({{dt(2024, 1, 3), D(-0.005)}});

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 2);

  REQUIRE(series.at(0).getDate() == dt(2024, 1, 2));
  REQUIRE(series.at(0).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(0).getMetastrategyReturn(), D(0.01)));

  REQUIRE(series.at(1).getDate() == dt(2024, 1, 3));
  REQUIRE(series.at(1).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(1).getMetastrategyReturn(), D(-0.005)));
}

TEST_CASE("MetastrategyComposer: two patterns overlapping on same day average",
          "[composer]")
{
  // Pattern A: day 1 return 0.01, day 2 return 0.02.
  // Pattern B: day 1 return 0.03 (overlaps with A), day 3 return -0.01.
  // Day 1: average of (0.01, 0.03) = 0.02, patternsInPosition=2
  // Day 2: A only, return 0.02, patternsInPosition=1
  // Day 3: B only, return -0.01, patternsInPosition=1
  std::vector<PatternDatedReturns> input;
  input.push_back({
    {dt(2024, 1, 2), D(0.01)},
    {dt(2024, 1, 3), D(0.02)}
  });
  input.push_back({
    {dt(2024, 1, 2), D(0.03)},
    {dt(2024, 1, 4), D(-0.01)}
  });

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 3);

  REQUIRE(series.at(0).getDate() == dt(2024, 1, 2));
  REQUIRE(series.at(0).getPatternsInPosition() == 2);
  REQUIRE(approxEqual(series.at(0).getMetastrategyReturn(), D(0.02)));

  REQUIRE(series.at(1).getDate() == dt(2024, 1, 3));
  REQUIRE(series.at(1).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(1).getMetastrategyReturn(), D(0.02)));

  REQUIRE(series.at(2).getDate() == dt(2024, 1, 4));
  REQUIRE(series.at(2).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(2).getMetastrategyReturn(), D(-0.01)));
}

TEST_CASE("MetastrategyComposer: many patterns same day, average over many",
          "[composer]")
{
  // 10 patterns, all in position on the same day, with returns 1, 2, ..., 10.
  // Average should be (1+2+...+10)/10 = 5.5.
  std::vector<PatternDatedReturns> input;
  for (int i = 1; i <= 10; ++i)
  {
    input.push_back({{dt(2024, 1, 2), D(static_cast<double>(i))}});
  }

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 1);
  REQUIRE(series.at(0).getPatternsInPosition() == 10);
  REQUIRE(approxEqual(series.at(0).getMetastrategyReturn(), D(5.5)));
}

TEST_CASE("MetastrategyComposer: patterns with empty dated returns are excluded",
          "[composer]")
{
  // Pattern A has trades on day 1; pattern B has none.
  std::vector<PatternDatedReturns> input;
  input.push_back({{dt(2024, 1, 2), D(0.01)}});
  input.push_back({});  // no trades

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 1);
  REQUIRE(series.at(0).getPatternsInPosition() == 1);
  REQUIRE(approxEqual(series.at(0).getMetastrategyReturn(), D(0.01)));
}

TEST_CASE("MetastrategyComposer: output is sorted by date even when input is not",
          "[composer]")
{
  std::vector<PatternDatedReturns> input;
  // Input out-of-order: day 4, day 2, day 3.
  input.push_back({{dt(2024, 1, 5), D(0.01)}});
  input.push_back({{dt(2024, 1, 3), D(0.02)}});
  input.push_back({{dt(2024, 1, 4), D(0.03)}});

  MetastrategyComposer composer(std::move(input));
  auto series = composer.compose();

  REQUIRE(series.size() == 3);
  REQUIRE(series.at(0).getDate() == dt(2024, 1, 3));
  REQUIRE(series.at(1).getDate() == dt(2024, 1, 4));
  REQUIRE(series.at(2).getDate() == dt(2024, 1, 5));
}

// ============================================================================
// Section 4: pairSeries
// ============================================================================

TEST_CASE("pairSeries: empty inputs produce empty output",
          "[pair_series]")
{
  DailyMetastrategySeries baseline;
  DailyMetastrategySeries candidate;
  auto paired = pairSeries(baseline, candidate);
  REQUIRE(paired.empty());
}

TEST_CASE("pairSeries: identical date sets pair correctly",
          "[pair_series]")
{
  std::vector<DailyMetastrategySeries::Entry> bEntries;
  bEntries.emplace_back(dt(2024, 1, 2), D(0.001),  3);
  bEntries.emplace_back(dt(2024, 1, 3), D(0.002),  5);
  auto baseline = DailyMetastrategySeries::buildForTesting(std::move(bEntries));

  std::vector<DailyMetastrategySeries::Entry> cEntries;
  cEntries.emplace_back(dt(2024, 1, 2), D(0.0015), 3);
  cEntries.emplace_back(dt(2024, 1, 3), D(0.0025), 5);
  auto candidate = DailyMetastrategySeries::buildForTesting(std::move(cEntries));

  auto paired = pairSeries(baseline, candidate);

  REQUIRE(paired.size() == 2);

  REQUIRE(paired[0].getDate() == dt(2024, 1, 2));
  REQUIRE(approxEqual(paired[0].getBaselineReturn(),  D(0.001)));
  REQUIRE(approxEqual(paired[0].getCandidateReturn(), D(0.0015)));
  REQUIRE(approxEqual(paired[0].getDifferential(),    D(0.0005)));

  REQUIRE(paired[1].getDate() == dt(2024, 1, 3));
  REQUIRE(approxEqual(paired[1].getDifferential(), D(0.0005)));
}

TEST_CASE("pairSeries: baseline-only date treats candidate as zero",
          "[pair_series]")
{
  std::vector<DailyMetastrategySeries::Entry> bEntries;
  bEntries.emplace_back(dt(2024, 1, 2), D(0.001), 3);
  auto baseline = DailyMetastrategySeries::buildForTesting(std::move(bEntries));

  DailyMetastrategySeries candidate;  // empty

  auto paired = pairSeries(baseline, candidate);

  REQUIRE(paired.size() == 1);
  REQUIRE(paired[0].getDate() == dt(2024, 1, 2));
  REQUIRE(approxEqual(paired[0].getBaselineReturn(),  D(0.001)));
  REQUIRE(approxEqual(paired[0].getCandidateReturn(), D(0.0)));
  REQUIRE(approxEqual(paired[0].getDifferential(),    D(-0.001)));
}

TEST_CASE("pairSeries: candidate-only date treats baseline as zero",
          "[pair_series]")
{
  DailyMetastrategySeries baseline;  // empty

  std::vector<DailyMetastrategySeries::Entry> cEntries;
  cEntries.emplace_back(dt(2024, 1, 2), D(0.001), 3);
  auto candidate = DailyMetastrategySeries::buildForTesting(std::move(cEntries));

  auto paired = pairSeries(baseline, candidate);

  REQUIRE(paired.size() == 1);
  REQUIRE(paired[0].getDate() == dt(2024, 1, 2));
  REQUIRE(approxEqual(paired[0].getBaselineReturn(),  D(0.0)));
  REQUIRE(approxEqual(paired[0].getCandidateReturn(), D(0.001)));
  REQUIRE(approxEqual(paired[0].getDifferential(),    D(0.001)));
}

TEST_CASE("pairSeries: interleaved date sets",
          "[pair_series]")
{
  // Baseline has days 1, 3, 5.
  // Candidate has days 2, 3, 4.
  // Day 1: baseline-only
  // Day 2: candidate-only
  // Day 3: matched
  // Day 4: candidate-only
  // Day 5: baseline-only
  std::vector<DailyMetastrategySeries::Entry> bEntries;
  bEntries.emplace_back(dt(2024, 1, 1), D(0.10), 1);
  bEntries.emplace_back(dt(2024, 1, 3), D(0.30), 1);
  bEntries.emplace_back(dt(2024, 1, 5), D(0.50), 1);
  auto baseline = DailyMetastrategySeries::buildForTesting(std::move(bEntries));

  std::vector<DailyMetastrategySeries::Entry> cEntries;
  cEntries.emplace_back(dt(2024, 1, 2), D(0.20), 1);
  cEntries.emplace_back(dt(2024, 1, 3), D(0.35), 1);
  cEntries.emplace_back(dt(2024, 1, 4), D(0.40), 1);
  auto candidate = DailyMetastrategySeries::buildForTesting(std::move(cEntries));

  auto paired = pairSeries(baseline, candidate);

  REQUIRE(paired.size() == 5);

  REQUIRE(paired[0].getDate() == dt(2024, 1, 1));
  REQUIRE(approxEqual(paired[0].getBaselineReturn(),  D(0.10)));
  REQUIRE(approxEqual(paired[0].getCandidateReturn(), D(0.0)));

  REQUIRE(paired[1].getDate() == dt(2024, 1, 2));
  REQUIRE(approxEqual(paired[1].getBaselineReturn(),  D(0.0)));
  REQUIRE(approxEqual(paired[1].getCandidateReturn(), D(0.20)));

  REQUIRE(paired[2].getDate() == dt(2024, 1, 3));
  REQUIRE(approxEqual(paired[2].getBaselineReturn(),  D(0.30)));
  REQUIRE(approxEqual(paired[2].getCandidateReturn(), D(0.35)));
  REQUIRE(approxEqual(paired[2].getDifferential(),    D(0.05)));

  REQUIRE(paired[3].getDate() == dt(2024, 1, 4));
  REQUIRE(approxEqual(paired[3].getBaselineReturn(),  D(0.0)));
  REQUIRE(approxEqual(paired[3].getCandidateReturn(), D(0.40)));

  REQUIRE(paired[4].getDate() == dt(2024, 1, 5));
  REQUIRE(approxEqual(paired[4].getBaselineReturn(),  D(0.50)));
  REQUIRE(approxEqual(paired[4].getCandidateReturn(), D(0.0)));
}

// ============================================================================
// Section 5: CSV writer
// ============================================================================

namespace
{
  std::string makeTempCsvPath(const std::string& tag)
  {
    auto tempDir = std::filesystem::temp_directory_path();
    return (tempDir / ("paired_csv_test_" + tag + ".csv")).string();
  }
}

TEST_CASE("writePairedSeriesCsv: writes header and one row per entry",
          "[csv]")
{
  std::vector<PairedDailyReturn> paired;
  paired.emplace_back(dt(2024, 1, 2), D(0.001), D(0.002),  D(0.001));
  paired.emplace_back(dt(2024, 1, 3), D(0.0),   D(0.0),    D(0.0));
  paired.emplace_back(dt(2024, 1, 4), D(-0.001),D(-0.0005),D(0.0005));

  const std::string path = makeTempCsvPath("simple");
  writePairedSeriesCsv(paired, path);

  std::ifstream in(path);
  REQUIRE(in.is_open());

  std::string header;
  std::getline(in, header);
  REQUIRE(header == "date,baseline_return,candidate_return,differential");

  size_t dataRows = 0;
  std::string line;
  while (std::getline(in, line)) ++dataRows;
  REQUIRE(dataRows == 3);

  std::filesystem::remove(path);
}

TEST_CASE("writePairedSeriesCsv: empty paired produces header-only file",
          "[csv]")
{
  std::vector<PairedDailyReturn> paired;
  const std::string path = makeTempCsvPath("empty");
  writePairedSeriesCsv(paired, path);

  std::ifstream in(path);
  std::string line;
  size_t totalLines = 0;
  while (std::getline(in, line)) ++totalLines;
  REQUIRE(totalLines == 1);  // header only

  std::filesystem::remove(path);
}

TEST_CASE("writePairedSeriesCsv: throws on unwritable path",
          "[csv]")
{
  std::vector<PairedDailyReturn> paired;
  paired.emplace_back(dt(2024, 1, 2), D(0.0), D(0.0), D(0.0));
  const std::string badPath = "/nonexistent_directory_paired_csv/output.csv";
  REQUIRE_THROWS_AS(writePairedSeriesCsv(paired, badPath), std::runtime_error);
}
