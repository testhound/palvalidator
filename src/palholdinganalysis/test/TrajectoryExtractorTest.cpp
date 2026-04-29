// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file TrajectoryExtractorTest.cpp
 *
 * @brief Unit tests for the trajectory-extraction subsystem.
 *
 * Three test areas are covered:
 *
 *   1. Pure helpers (TradeClassification.h): exit-reason classification
 *      and terminal P&L computation. Driven by synthetic prices, no
 *      backtester required.
 *
 *   2. Class invariants (TradeTrajectoryRecord, TrajectoryPool):
 *      constructor validation and immutability after construction.
 *
 *   3. CSV writer round-trip: feed a hand-constructed TrajectoryPool
 *      into writeTrajectoryPoolCsv and verify the output structure and
 *      content by reading the file back.
 *
 * Full extractor integration (TrajectoryExtractor::extract) requires a
 * real ValidatorConfiguration with real historical data and is exercised
 * separately as an integration test against a small canned config.
 */

#include <catch2/catch_test_macros.hpp>  // Adapt to <catch.hpp> for Catch2 v2

#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <filesystem>

#include "TradeClassification.h"
#include "TrajectoryExtractor.h"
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

static bool approxEqual(const Decimal& a, const Decimal& b, double tol = 1e-6)
{
  Decimal diff = (a > b) ? (a - b) : (b - a);
  return num::to_double(diff) <= tol;
}

// ============================================================================
// Section 1: Exit reason classification
// ============================================================================

TEST_CASE("classifyExitReasonFromPrices: long PT hit", "[classification][exit_reason]")
{
  // Entry 100, PT 2%, SL 1%. Exit at 102 → PT threshold exactly hit.
  REQUIRE(classifyExitReasonFromPrices(D(100), D(102), D(0.02), D(0.01), true)
          == ExitReason::ProfitTarget);

  // Exit slightly above threshold: still PT.
  REQUIRE(classifyExitReasonFromPrices(D(100), D(102.5), D(0.02), D(0.01), true)
          == ExitReason::ProfitTarget);

  // Exit at 101.95 → within 5bp tolerance of the 102 threshold; classifier
  // should still report PT.
  REQUIRE(classifyExitReasonFromPrices(D(100), D(101.95), D(0.02), D(0.01), true)
          == ExitReason::ProfitTarget);
}

TEST_CASE("classifyExitReasonFromPrices: long SL hit", "[classification][exit_reason]")
{
  REQUIRE(classifyExitReasonFromPrices(D(100), D(99), D(0.02), D(0.01), true)
          == ExitReason::StopLoss);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(98), D(0.02), D(0.01), true)
          == ExitReason::StopLoss);
}

TEST_CASE("classifyExitReasonFromPrices: long time stop", "[classification][exit_reason]")
{
  REQUIRE(classifyExitReasonFromPrices(D(100), D(101), D(0.02), D(0.01), true)
          == ExitReason::TimeStop);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(99.5), D(0.02), D(0.01), true)
          == ExitReason::TimeStop);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(100), D(0.02), D(0.01), true)
          == ExitReason::TimeStop);
}

TEST_CASE("classifyExitReasonFromPrices: short PT hit", "[classification][exit_reason]")
{
  REQUIRE(classifyExitReasonFromPrices(D(100), D(98), D(0.02), D(0.01), false)
          == ExitReason::ProfitTarget);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(97), D(0.02), D(0.01), false)
          == ExitReason::ProfitTarget);
}

TEST_CASE("classifyExitReasonFromPrices: short SL hit", "[classification][exit_reason]")
{
  REQUIRE(classifyExitReasonFromPrices(D(100), D(101), D(0.02), D(0.01), false)
          == ExitReason::StopLoss);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(102), D(0.02), D(0.01), false)
          == ExitReason::StopLoss);
}

TEST_CASE("classifyExitReasonFromPrices: short time stop", "[classification][exit_reason]")
{
  REQUIRE(classifyExitReasonFromPrices(D(100), D(99.5), D(0.02), D(0.01), false)
          == ExitReason::TimeStop);
  REQUIRE(classifyExitReasonFromPrices(D(100), D(100.5), D(0.02), D(0.01), false)
          == ExitReason::TimeStop);
}

TEST_CASE("classifyExitReasonFromPrices: tolerance band on edge",
          "[classification][exit_reason]")
{
  // Long. PT threshold at 102; tolerance is 5 bp. So 102 * (1 - 0.0005) = 101.949.
  // Exits at or above 101.949 should classify as PT.
  REQUIRE(classifyExitReasonFromPrices(D(100), D(101.95), D(0.02), D(0.01), true)
          == ExitReason::ProfitTarget);
  // 101.90 is below the tolerance band → TimeStop.
  REQUIRE(classifyExitReasonFromPrices(D(100), D(101.90), D(0.02), D(0.01), true)
          == ExitReason::TimeStop);
}

// ============================================================================
// Section 2: Terminal P&L computation
// ============================================================================

TEST_CASE("computeTerminalPnLPercentFromPrices: long winning trade",
          "[classification][terminal_pnl]")
{
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(105), true), D(5.0)));
}

TEST_CASE("computeTerminalPnLPercentFromPrices: long losing trade",
          "[classification][terminal_pnl]")
{
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(95), true), D(-5.0)));
}

TEST_CASE("computeTerminalPnLPercentFromPrices: short winning trade",
          "[classification][terminal_pnl]")
{
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(95), false), D(5.0)));
}

TEST_CASE("computeTerminalPnLPercentFromPrices: short losing trade",
          "[classification][terminal_pnl]")
{
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(105), false), D(-5.0)));
}

TEST_CASE("computeTerminalPnLPercentFromPrices: zero P&L",
          "[classification][terminal_pnl]")
{
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(100), true),
                      DecimalConstants<Decimal>::DecimalZero));
  REQUIRE(approxEqual(computeTerminalPnLPercentFromPrices(D(100), D(100), false),
                      DecimalConstants<Decimal>::DecimalZero));
}

// ============================================================================
// Section 3: ExitReason toString
// ============================================================================

TEST_CASE("ExitReason toString produces expected codes", "[classification][exit_reason]")
{
  REQUIRE(std::string(toString(ExitReason::ProfitTarget)) == "PT");
  REQUIRE(std::string(toString(ExitReason::StopLoss))     == "SL");
  REQUIRE(std::string(toString(ExitReason::TimeStop))     == "TS");
}

// ============================================================================
// Section 4: TradeTrajectoryRecord constructor invariants
// ============================================================================

namespace
{
  /**
   * Build a minimal valid trajectory of N points, monotonic-OK, used as
   * input for record-construction tests. Points have placeholder dates
   * starting at the given base.
   */
  std::vector<ExcursionTrajectoryPoint<Decimal>>
  makeValidTrajectory(unsigned int numBars,
                      const date& baseDate = date(2024, 1, 1))
  {
    std::vector<ExcursionTrajectoryPoint<Decimal>> points;
    points.reserve(numBars);
    for (unsigned int b = 1; b <= numBars; ++b)
    {
      ptime t(baseDate + boost::gregorian::days(b - 1),
              boost::posix_time::time_duration(0, 0, 0));
      // MFE and MAE are zero at bar 1 by purist convention; later bars
      // can carry small positive values.
      const Decimal mfe = (b == 1) ? D(0) : D(0.5);
      const Decimal mae = (b == 1) ? D(0) : D(0.2);
      points.emplace_back(b, t, mfe, mae);
    }
    return points;
  }
}

TEST_CASE("TradeTrajectoryRecord: valid construction succeeds",
          "[trade_record][construction]")
{
  auto traj = makeValidTrajectory(3);
  REQUIRE_NOTHROW(TradeTrajectoryRecord(
      "PATTERN_42", true, std::move(traj), D(2.5), 3, ExitReason::ProfitTarget));
}

TEST_CASE("TradeTrajectoryRecord: empty patternHash throws",
          "[trade_record][construction]")
{
  auto traj = makeValidTrajectory(2);
  REQUIRE_THROWS_AS(
      TradeTrajectoryRecord("", true, std::move(traj), D(1.0), 2, ExitReason::ProfitTarget),
      std::invalid_argument);
}

TEST_CASE("TradeTrajectoryRecord: empty trajectory throws",
          "[trade_record][construction]")
{
  std::vector<ExcursionTrajectoryPoint<Decimal>> emptyTraj;
  REQUIRE_THROWS_AS(
      TradeTrajectoryRecord("P", true, std::move(emptyTraj), D(0.0), 1, ExitReason::TimeStop),
      std::invalid_argument);
}

TEST_CASE("TradeTrajectoryRecord: zero exitBar throws",
          "[trade_record][construction]")
{
  auto traj = makeValidTrajectory(2);
  REQUIRE_THROWS_AS(
      TradeTrajectoryRecord("P", true, std::move(traj), D(0.0), 0, ExitReason::TimeStop),
      std::invalid_argument);
}

TEST_CASE("TradeTrajectoryRecord: exitBar must equal trajectory size",
          "[trade_record][construction]")
{
  auto traj = makeValidTrajectory(3);
  REQUIRE_THROWS_AS(
      TradeTrajectoryRecord("P", true, std::move(traj), D(0.0), 5, ExitReason::TimeStop),
      std::invalid_argument);
}

TEST_CASE("TradeTrajectoryRecord: getters return constructor values",
          "[trade_record][construction]")
{
  auto traj = makeValidTrajectory(3);
  TradeTrajectoryRecord r("PAT", true, std::move(traj), D(2.5), 3, ExitReason::ProfitTarget);

  REQUIRE(r.getPatternHash() == "PAT");
  REQUIRE(r.isLong()         == true);
  REQUIRE(r.getExitBar()     == 3);
  REQUIRE(r.getExitReason()  == ExitReason::ProfitTarget);
  REQUIRE(approxEqual(r.getTerminalPnLPercent(), D(2.5)));
  REQUIRE(r.getTrajectory().size() == 3);
}

// ============================================================================
// Section 5: TrajectoryPool encapsulation
// ============================================================================

TEST_CASE("TrajectoryPool: starts empty",
          "[trajectory_pool]")
{
  TrajectoryPool pool;
  REQUIRE(pool.empty());
  REQUIRE(pool.size() == 0);
  REQUIRE(pool.begin() == pool.end());
}

TEST_CASE("TrajectoryPool: at() throws on out-of-range",
          "[trajectory_pool]")
{
  TrajectoryPool pool;
  REQUIRE_THROWS_AS(pool.at(0), std::out_of_range);
}

// Note: TrajectoryPool's appendRecord and reserveCapacity are private,
// accessible only via friendship from TrajectoryExtractor. Tests verify
// the public surface is read-only; the population side is exercised
// indirectly via TrajectoryExtractor in the integration test.

// ============================================================================
// Section 6: CSV writer round-trip
// ============================================================================

namespace
{
  /**
   * Build a small synthetic pool for CSV testing using the test-only
   * factory TrajectoryPool::buildForTesting. Two records, one with a
   * 3-bar long trajectory, one with a 2-bar short trajectory.
   */
  TrajectoryPool makeSyntheticPool()
  {
    std::vector<TradeTrajectoryRecord> records;

    {
      ptime t1(date(2024, 1, 2), boost::posix_time::time_duration(0,0,0));
      ptime t2(date(2024, 1, 3), boost::posix_time::time_duration(0,0,0));
      ptime t3(date(2024, 1, 4), boost::posix_time::time_duration(0,0,0));
      std::vector<ExcursionTrajectoryPoint<Decimal>> traj{
          {1, t1, D(0.0), D(0.0)},
          {2, t2, D(1.0), D(0.5)},
          {3, t3, D(2.5), D(0.5)}
      };
      records.emplace_back("111", true, std::move(traj), D(2.5), 3, ExitReason::ProfitTarget);
    }

    {
      ptime t1(date(2024, 2, 5), boost::posix_time::time_duration(0,0,0));
      ptime t2(date(2024, 2, 6), boost::posix_time::time_duration(0,0,0));
      std::vector<ExcursionTrajectoryPoint<Decimal>> traj{
          {1, t1, D(0.0), D(0.0)},
          {2, t2, D(0.0), D(1.0)}
      };
      records.emplace_back("222", false, std::move(traj), D(-1.0), 2, ExitReason::StopLoss);
    }

    return TrajectoryPool::buildForTesting(std::move(records));
  }

  std::string makeTempCsvPath(const std::string& tag)
  {
    auto tempDir = std::filesystem::temp_directory_path();
    return (tempDir / ("trajextractor_csv_test_" + tag + ".csv")).string();
  }
}

TEST_CASE("writeTrajectoryPoolCsv: file is written with expected header",
          "[csv]")
{
  const std::string path = makeTempCsvPath("header");
  auto pool = makeSyntheticPool();

  writeTrajectoryPoolCsv(pool, path);

  std::ifstream in(path);
  REQUIRE(in.is_open());

  std::string header;
  std::getline(in, header);
  REQUIRE(header == "patternHash,isLong,tradeIndex,barNumber,barDateTime,"
                    "mfe,mae,terminalPnLPercent,exitBar,exitReason");

  std::filesystem::remove(path);
}

TEST_CASE("writeTrajectoryPoolCsv: row count equals total bars across records",
          "[csv]")
{
  const std::string path = makeTempCsvPath("rowcount");
  auto pool = makeSyntheticPool();

  writeTrajectoryPoolCsv(pool, path);

  std::ifstream in(path);
  std::string line;
  std::getline(in, line);  // header

  size_t dataRows = 0;
  while (std::getline(in, line)) ++dataRows;

  // Record 1 has 3 bars, record 2 has 2 bars, total 5 data rows.
  REQUIRE(dataRows == 5);

  std::filesystem::remove(path);
}

TEST_CASE("writeTrajectoryPoolCsv: tradeIndex increments across records",
          "[csv]")
{
  const std::string path = makeTempCsvPath("tradeindex");
  auto pool = makeSyntheticPool();

  writeTrajectoryPoolCsv(pool, path);

  std::ifstream in(path);
  std::string line;
  std::getline(in, line);  // header

  std::vector<std::string> rows;
  while (std::getline(in, line)) rows.push_back(line);
  REQUIRE(rows.size() == 5);

  // tradeIndex is the 3rd column (0-indexed: 2)
  auto thirdColumn = [](const std::string& row) {
    int commas = 0;
    size_t start = 0;
    for (size_t i = 0; i < row.size(); ++i) {
      if (row[i] == ',') {
        if (commas == 1) start = i + 1;
        if (commas == 2) return row.substr(start, i - start);
        ++commas;
      }
    }
    return std::string();
  };

  REQUIRE(thirdColumn(rows[0]) == "1");
  REQUIRE(thirdColumn(rows[1]) == "1");
  REQUIRE(thirdColumn(rows[2]) == "1");
  REQUIRE(thirdColumn(rows[3]) == "2");
  REQUIRE(thirdColumn(rows[4]) == "2");

  std::filesystem::remove(path);
}

TEST_CASE("writeTrajectoryPoolCsv: empty pool produces header-only file",
          "[csv]")
{
  const std::string path = makeTempCsvPath("empty");
  TrajectoryPool emptyPool;

  writeTrajectoryPoolCsv(emptyPool, path);

  std::ifstream in(path);
  REQUIRE(in.is_open());

  std::string header;
  std::getline(in, header);
  REQUIRE(header == "patternHash,isLong,tradeIndex,barNumber,barDateTime,"
                    "mfe,mae,terminalPnLPercent,exitBar,exitReason");

  std::string nextLine;
  REQUIRE_FALSE(std::getline(in, nextLine));  // no further lines

  std::filesystem::remove(path);
}

TEST_CASE("writeTrajectoryPoolCsv: throws on unwritable path",
          "[csv]")
{
  const std::string badPath = "/nonexistent_directory_csv_test/output.csv";
  TrajectoryPool pool = makeSyntheticPool();
  REQUIRE_THROWS_AS(writeTrajectoryPoolCsv(pool, badPath), std::runtime_error);
}