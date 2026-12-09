#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <limits>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include <boost/date_time/gregorian/gregorian.hpp>
#include "randutils.hpp"
#include "filtering/MetaSelectionOptimism.h"

using namespace palvalidator::filtering;
using boost::gregorian::date;
using meta::CandidateTrade;

namespace
{
  long day(int y, int m, int d)
  {
    return static_cast<long>(date(y, m, d).day_number());
  }
}

TEST_CASE("selectionScores is the 95% normal lower bound of the mean log trade return", "[MetaSelectionOptimism]")
{
  std::vector<CandidateTrade> trades;
  // Candidate 0: five trades 0.01..0.05 -> mean 0.03, sd 0.0158114
  for (int i = 1; i <= 5; ++i)
    trades.emplace_back(0, true, i, i, 0.01 * i);
  // Candidate 1: only four trades
  for (int i = 1; i <= 4; ++i)
    trades.emplace_back(1, true, i, i, 0.05);
  // Candidate 2: five trades but PF < 1
  for (int i = 1; i <= 5; ++i)
    trades.emplace_back(2, true, i, i, i == 1 ? 0.02 : -0.01);

  const auto scores = meta::selectionScores(trades, 4);
  const double expected = 0.03 - meta::kOptimismZ * std::sqrt(0.00025 / 5.0);
  CHECK(scores[0] == Catch::Approx(expected).epsilon(1e-12));
  CHECK(std::isinf(scores[1]));
  CHECK(std::isinf(scores[2]));
  CHECK(std::isinf(scores[3]));   // no trades
  CHECK_THROWS_AS(meta::selectionScores(trades, 2), std::invalid_argument);
}

TEST_CASE("selectTopK keeps the k best selectable candidates, lower position first on ties", "[MetaSelectionOptimism]")
{
  const double ninf = -std::numeric_limits<double>::infinity();
  const std::vector<double> scores{0.1, 0.3, ninf, 0.3, 0.2};
  CHECK(meta::selectTopK(scores, 2) == std::vector<bool>{false, true, false, true, false});
  CHECK(meta::selectTopK(scores, 3) == std::vector<bool>{false, true, false, true, true});
  // More requested than selectable: -infinity is never selected
  CHECK(meta::selectTopK(scores, 10) == std::vector<bool>{true, true, false, true, true});
}

TEST_CASE("mergeLevelZero holds one position at a time and stands aside when both sides fire", "[MetaSelectionOptimism]")
{
  const std::vector<CandidateTrade> trades{
    CandidateTrade(1, true, 10, 14, 0.01),    // 0: taken
    CandidateTrade(0, true, 14, 16, 0.02),    // 1: enters on the exit day -> not flat, skipped
    CandidateTrade(2, true, 15, 18, 0.03),    // 2: flat from the day after the exit -> taken
    CandidateTrade(1, true, 20, 21, 0.04),    // 3: same day as 4, higher candidate -> loses
    CandidateTrade(0, true, 20, 22, 0.05),    // 4: first pattern wins -> taken
    CandidateTrade(0, true, 30, 31, 0.06),    // 5: long and short the same day -> both skipped
    CandidateTrade(2, false, 30, 32, 0.07),   // 6
    CandidateTrade(3, true, 40, 41, 0.08),    // 7: candidate not selected
  };
  const std::vector<bool> selected{true, true, true, false};

  CHECK(meta::mergeLevelZero(trades, selected) == std::vector<std::size_t>{0, 2, 4});
  CHECK(meta::annualizedGeoMean(trades, {0, 2, 4}, 2.0) == Catch::Approx(std::expm1(0.09 / 2.0)));
  CHECK_THROWS_AS(meta::annualizedGeoMean(0.1, 0.0), std::invalid_argument);
}

TEST_CASE("CalendarBlocks cuts the period at every third month", "[MetaSelectionOptimism]")
{
  const meta::CalendarBlocks blocks(date(2023, 1, 3), date(2023, 8, 15), 3);
  REQUIRE(blocks.size() == 3);
  CHECK(blocks.getStart(0) == day(2023, 1, 3));
  CHECK(blocks.getEnd(0) == day(2023, 3, 31));
  CHECK(blocks.getStart(1) == day(2023, 4, 1));
  CHECK(blocks.getEnd(1) == day(2023, 6, 30));
  CHECK(blocks.getStart(2) == day(2023, 7, 1));
  CHECK(blocks.getEnd(2) == day(2023, 8, 15));
  CHECK(blocks.blockOf(day(2023, 5, 17)) == 1);
  CHECK(blocks.blockOf(day(2023, 1, 2)) == 3);   // outside
  CHECK_THROWS_AS(meta::CalendarBlocks(date(2023, 2, 1), date(2023, 1, 1), 3), std::invalid_argument);
}

TEST_CASE("OptimismDistribution summarizes the replicates", "[MetaSelectionOptimism]")
{
  const meta::OptimismDistribution d({0.04, 0.01, 0.03, 0.02, 0.05});
  CHECK(d.getReplicates() == 5);
  CHECK(d.getMean() == Catch::Approx(0.03));
  CHECK(d.getStdDev() == Catch::Approx(std::sqrt(0.00025)));
  CHECK(d.getQuantile(0.5) == Catch::Approx(0.03));
  CHECK(d.getQuantile(0.05) == Catch::Approx(0.012));
  CHECK_THROWS_AS(meta::OptimismDistribution({}), std::invalid_argument);
}

TEST_CASE("SelectionOptimismEstimator: one block reproduces the data, so the optimism is zero", "[MetaSelectionOptimism]")
{
  using Rng = randutils::mt19937_rng;
  std::vector<CandidateTrade> trades;
  for (std::size_t c = 0; c < 4; ++c)
    for (int i = 0; i < 8; ++i)
      trades.emplace_back(c, true, day(2023, 1, 3) + 5 * i + static_cast<long>(c), day(2023, 1, 3) + 5 * i + 2 + static_cast<long>(c),
                          0.001 * static_cast<double>(c + 1) * (i % 3 == 0 ? -1.0 : 1.0));
  const meta::SelectionOptimismEstimator<Rng> estimator(50, 3);
  Rng rng(3u);
  // The period fits in one 3-month block: every replicate is the original data.
  const auto d = estimator.estimate(trades, 4, 2, date(2023, 1, 3), date(2023, 2, 28), 0.15, rng);
  CHECK(d.getMean() == Catch::Approx(0.0).margin(1e-15));
  CHECK(d.getStdDev() == Catch::Approx(0.0).margin(1e-15));
}

TEST_CASE("SelectionOptimismEstimator: picking the best of pure-noise candidates is optimistic", "[MetaSelectionOptimism]")
{
  using Rng = randutils::mt19937_rng;
  // 40 candidates, each a trade every 9 days for two years, returns pure noise around zero.
  std::mt19937_64 gen(9);
  std::normal_distribution<double> noise(0.0, 0.01);
  std::vector<CandidateTrade> trades;
  const long first = day(2022, 1, 3);
  for (std::size_t c = 0; c < 40; ++c)
    for (long t = 0; t < 720; t += 9)
      trades.emplace_back(c, c % 2 == 0, first + t + static_cast<long>(c % 9),
                          first + t + static_cast<long>(c % 9) + 3, noise(gen));

  const meta::SelectionOptimismEstimator<Rng> estimator(200, 3);
  auto run = [&](unsigned seed) {
    Rng rng(seed);
    return estimator.estimate(trades, 40, 3, date(2022, 1, 3), date(2023, 12, 29), 2.0, rng);
  };
  const auto d = run(5u);
  CHECK(d.getReplicates() == 200);
  CHECK(d.getMean() > 3.0 * d.getStdDev() / std::sqrt(200.0));   // clearly positive
  CHECK(run(5u).getMean() == d.getMean());                        // same seed, same estimate
}

TEST_CASE("writeSelectionOptimism labels the figure and compares the corrected bound with the hurdle",
          "[MetaSelectionOptimism]")
{
  const meta::SelectionOptimism s(meta::OptimismDistribution({0.05}), 560, 6046, 111, 3, 0.20, 0.087);
  std::ostringstream os;
  os << std::setprecision(6);
  meta::writeSelectionOptimism(s, os, "");
  const std::string text = os.str();
  CHECK(text.find("a lower limit on the selection bias, excluding the permutation stage") != std::string::npos);
  CHECK(text.find("reported, not a gate") != std::string::npos);
  CHECK(text.find("560 permutation survivors (6046 out-of-sample trades); each replicate selects 111") != std::string::npos);
  CHECK(text.find("Corrected level-0 bound: 20.00% - 5.00 = 15.00% vs hurdle 8.70% (above)") != std::string::npos);
  CHECK(s.getCorrectedBound() == Catch::Approx(0.15));
  CHECK_FALSE(os.flags() & std::ios::fixed);
  CHECK(os.precision() == 6);

  const auto skipped = meta::SelectionOptimism::skipped("no permutation survivors supplied");
  CHECK(skipped.isSkipped());
  std::ostringstream os2;
  meta::writeSelectionOptimism(skipped, os2, "");
  CHECK(os2.str().find("Not estimated: no permutation survivors supplied") != std::string::npos);
}
