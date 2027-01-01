// PermutationDiagnosticsTest.cpp - the permutation stage's diagnostics: the p-value summary
// against no edge, the detectable edge and the power summary by trade count.
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "diagnostics/DetectableEdge.h"
#include "diagnostics/PermutationPValueSummary.h"
#include "diagnostics/PermutationPowerSummary.h"

using Catch::Approx;
using palvalidator::diagnostics::DetectableEdge;
using palvalidator::diagnostics::PatternPower;
using palvalidator::diagnostics::PermutationPowerSummary;
using palvalidator::diagnostics::PermutationPValueSummary;

// ---------------------------------------------------------------------------------------------
// PermutationPValueSummary
// ---------------------------------------------------------------------------------------------

TEST_CASE("PermutationPValueSummary: survivors, the no-edge expectation and pi0", "[PermutationDiagnostics]")
{
  // 20 p-values: 0.05 (at the threshold, included), 0.001, 0.2, 0.6 x 10, 0.9 x 7.
  std::vector<double> p = {0.05, 0.001, 0.2};
  p.insert(p.end(), 10, 0.6);
  p.insert(p.end(), 7, 0.9);
  const PermutationPValueSummary s(p, 0.05);

  CHECK(s.getTestedCount() == 20);
  CHECK(s.getSurvivorCount() == 2);
  CHECK(s.getExpectedSurvivorsUnderNull() == Approx(1.0));
  CHECK(s.countAtOrBelow(0.001) == 1);
  // 17 of 20 above 0.5: pi0 = 0.85 / 0.5 = 1.7 (not capped).
  CHECK(s.getPi0() == Approx(1.7));
}

TEST_CASE("PermutationPValueSummary: the histogram's bins and no-edge counts", "[PermutationDiagnostics]")
{
  const PermutationPValueSummary s({0.0, 0.001, 0.0011, 0.05, 0.96, 1.0}, 0.05);
  const auto bins = s.getHistogram();
  REQUIRE(bins.size() == 14);
  CHECK(bins.front().getLower() == 0.0);
  CHECK(bins.front().getUpper() == Approx(0.001));
  CHECK(bins[0].getCount() == 2);    // [0, 0.001]: 0 and 0.001
  CHECK(bins[1].getCount() == 1);    // (0.001, 0.01]
  CHECK(bins[2].getCount() == 1);    // (0.01, 0.05]
  CHECK(bins.back().getCount() == 2); // (0.95, 1]
  CHECK(bins[2].getExpectedUnderNull() == Approx(0.04 * 6));
  std::size_t total = 0;
  double expected = 0.0;
  for (const auto& b : bins)
    {
      total += b.getCount();
      expected += b.getExpectedUnderNull();
    }
  CHECK(total == 6);
  CHECK(expected == Approx(6.0));
}

TEST_CASE("PermutationPValueSummary: uniform p-values look like no edge", "[PermutationDiagnostics]")
{
  std::mt19937_64 rng(7);
  std::uniform_real_distribution<double> u(0.0, 1.0);
  std::vector<double> p(20000);
  for (auto& x : p)
    x = u(rng);
  const PermutationPValueSummary s(p, 0.05);
  CHECK(static_cast<double>(s.getSurvivorCount()) == Approx(s.getExpectedSurvivorsUnderNull()).epsilon(0.1));
  CHECK(s.getPi0() == Approx(1.0).epsilon(0.03));
  for (const auto& b : s.getHistogram())
    if (b.getExpectedUnderNull() >= 100.0)
      CHECK(static_cast<double>(b.getCount()) == Approx(b.getExpectedUnderNull()).epsilon(0.15));
}

TEST_CASE("PermutationPValueSummary: invalid input is refused; no patterns is reported", "[PermutationDiagnostics]")
{
  CHECK_THROWS_AS(PermutationPValueSummary({0.5}, 0.0), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary({0.5}, 1.0), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary({1.5}, 0.05), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary({-0.1}, 0.05), std::invalid_argument);

  const PermutationPValueSummary empty({}, 0.05);
  CHECK(empty.getPi0() == 1.0);
  std::ostringstream os;
  empty.write(os);
  CHECK(os.str().find("No tested patterns") != std::string::npos);
}

TEST_CASE("PermutationPValueSummary: the report names survivors, the expectation and pi0", "[PermutationDiagnostics]")
{
  const PermutationPValueSummary s({0.01, 0.3, 0.7, 0.9}, 0.05);
  std::ostringstream os;
  s.write(os);
  const std::string text = os.str();
  CHECK(text.find("Tested patterns: 4") != std::string::npos);
  CHECK(text.find("Survivors (p <= 0.050): 1") != std::string::npos);
  CHECK(text.find("expected with no edge: 0.2") != std::string::npos);
  CHECK(text.find("pi0") != std::string::npos);
  CHECK(text.find("(0.950, 1.000]") != std::string::npos);
}

// ---------------------------------------------------------------------------------------------
// DetectableEdge
// ---------------------------------------------------------------------------------------------

TEST_CASE("DetectableEdge: (z(1 - alpha) + z(power)) s / sqrt(n), annualized", "[PermutationDiagnostics]")
{
  // Trade log returns +-0.02 alternating, 16 trades: s = 0.02 * sqrt(16 / 15).
  std::vector<double> x;
  for (int i = 0; i < 16; ++i)
    x.push_back(i % 2 == 0 ? 0.02 : -0.02);
  const double s = 0.02 * std::sqrt(16.0 / 15.0);
  const double z = 1.6448536269514722 + 0.8416212335729143;   // alpha 0.05, power 0.8
  const DetectableEdge edge(x, 8.0, 0.05, 0.80);

  REQUIRE(edge.isDefined());
  CHECK(edge.getTradeCount() == 16);
  CHECK(edge.getTradeLogReturnStdDev() == Approx(s));
  CHECK(edge.getPerTradeLogEdge() == Approx(z * s / 4.0).epsilon(1e-6));
  CHECK(edge.getPerTradeEdge() == Approx(std::expm1(z * s / 4.0)).epsilon(1e-6));
  CHECK(edge.getAnnualizedEdge() == Approx(std::expm1(8.0 * z * s / 4.0)).epsilon(1e-6));
}

TEST_CASE("DetectableEdge: more trades detect a smaller edge; a lower alpha needs a larger one",
          "[PermutationDiagnostics]")
{
  std::mt19937_64 rng(3);
  std::normal_distribution<double> n(0.0, 0.02);
  std::vector<double> x(100);
  for (auto& v : x)
    v = n(rng);
  const std::vector<double> few(x.begin(), x.begin() + 10);
  const double fewTrades = DetectableEdge(few, 10.0, 0.05, 0.8).getPerTradeLogEdge();
  const double manyTrades = DetectableEdge(x, 10.0, 0.05, 0.8).getPerTradeLogEdge();
  CHECK(manyTrades < fewTrades);
  CHECK(DetectableEdge(x, 10.0, 0.001, 0.8).getPerTradeLogEdge() > manyTrades);
  CHECK(DetectableEdge(x, 10.0, 0.05, 0.9).getPerTradeLogEdge() > manyTrades);
}

TEST_CASE("DetectableEdge: undefined without two trades, a spread or trades; invalid settings refused",
          "[PermutationDiagnostics]")
{
  CHECK_FALSE(DetectableEdge({0.01}, 5.0, 0.05, 0.8).isDefined());
  CHECK_FALSE(DetectableEdge({0.01, 0.01, 0.01}, 5.0, 0.05, 0.8).isDefined());
  CHECK_FALSE(DetectableEdge({0.01, -0.01}, 0.0, 0.05, 0.8).isDefined());
  CHECK_THROWS_AS(DetectableEdge({0.01}, 5.0, 0.05, 0.8).getAnnualizedEdge(), std::logic_error);

  CHECK_THROWS_AS(DetectableEdge({0.01, -0.01}, 5.0, 0.0, 0.8), std::invalid_argument);
  CHECK_THROWS_AS(DetectableEdge({0.01, -0.01}, 5.0, 0.05, 1.0), std::invalid_argument);
  CHECK_THROWS_AS(DetectableEdge({0.01, -0.01}, -1.0, 0.05, 0.8), std::invalid_argument);
}

// ---------------------------------------------------------------------------------------------
// PermutationPowerSummary
// ---------------------------------------------------------------------------------------------

TEST_CASE("PatternPower: the edge as a share of the profit target", "[PermutationDiagnostics]")
{
  const PatternPower half(12, 0.01, 0.05, 0.02);
  REQUIRE(half.getEdgeToTarget().has_value());
  CHECK(*half.getEdgeToTarget() == Approx(0.5));
  CHECK_FALSE(half.isBeyondTarget());

  CHECK(PatternPower(12, 0.02, 0.05, 0.02).isBeyondTarget());         // exactly the target
  CHECK(PatternPower(12, 0.03, 0.05, 0.02).isBeyondTarget());
  CHECK(PatternPower(12, std::nullopt, std::nullopt, 0.02).isBeyondTarget());   // undefined
  CHECK_FALSE(PatternPower(12, std::nullopt, std::nullopt, 0.02).getEdgeToTarget().has_value());

  CHECK_THROWS_AS(PatternPower(12, 0.01, 0.05, 0.0), std::invalid_argument);
}

TEST_CASE("PermutationPowerSummary: rows by trade count and their medians", "[PermutationDiagnostics]")
{
  std::vector<PatternPower> patterns = {
    PatternPower(9, 0.030, 0.06, 0.02),                 // 9-11, ratio 1.5, beyond
    PatternPower(10, 0.010, 0.02, 0.02),                // 9-11, ratio 0.5
    PatternPower(11, std::nullopt, std::nullopt, 0.02), // 9-11, undefined: beyond
    PatternPower(40, 0.004, 0.03, 0.01),                // 31-50, ratio 0.4
    PatternPower(60, 0.002, 0.04, 0.01),                // 51+, ratio 0.2
  };
  const PermutationPowerSummary s(patterns, 95, 0.05, 0.8);
  const auto rows = s.getRows();
  REQUIRE(rows.size() == 4);   // 9-11, 31-50, 51+, all

  CHECK(rows[0].getLabel() == "9-11");
  CHECK(rows[0].getCount() == 3);
  CHECK(*rows[0].getMedianPerTradeEdge() == Approx(0.02));   // median of the two defined edges
  CHECK(*rows[0].getMedianProfitTarget() == Approx(0.02));
  CHECK(*rows[0].getMedianEdgeToTarget() == Approx(1.0));    // median of 1.5 and 0.5
  CHECK(*rows[0].getMedianAnnualizedEdge() == Approx(0.04));
  CHECK(rows[0].getBeyondTargetCount() == 2);

  CHECK(rows[1].getLabel() == "31-50");
  CHECK(rows[1].getBeyondTargetCount() == 0);
  CHECK(rows[2].getLabel() == "51+");
  CHECK(*rows[2].getMedianEdgeToTarget() == Approx(0.2));

  CHECK(rows[3].getLabel() == "all");
  CHECK(rows[3].getCount() == 5);
  CHECK(*rows[3].getMedianEdgeToTarget() == Approx(0.45));   // median of 1.5, 0.5, 0.4, 0.2
  CHECK(*rows[3].getMedianProfitTarget() == Approx(0.02));
  CHECK(rows[3].getBeyondTargetCount() == 2);

  std::ostringstream os;
  s.write(os);
  CHECK(os.str().find("Tested patterns: 5 of 100 (5.0%); not tested: 95") != std::string::npos);
  CHECK(os.str().find("80% power at alpha 0.050") != std::string::npos);
  CHECK(os.str().find("Beyond target") != std::string::npos);
}

TEST_CASE("PermutationPowerSummary: no tested patterns gives only the 'all' row", "[PermutationDiagnostics]")
{
  const PermutationPowerSummary s({}, 12, 0.05, 0.8);
  const auto rows = s.getRows();
  REQUIRE(rows.size() == 1);
  CHECK(rows[0].getCount() == 0);
  CHECK_FALSE(rows[0].getMedianPerTradeEdge().has_value());
  CHECK_FALSE(rows[0].getMedianProfitTarget().has_value());
  std::ostringstream os;
  s.write(os);
  CHECK(os.str().find("n/a") != std::string::npos);
}
