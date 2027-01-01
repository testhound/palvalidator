// PermutationDiagnosticsTest.cpp - the permutation stage's diagnostics: the p-value summary
// against no edge, the detectable edge and the power summary by trade count.
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_approx.hpp>
#include <cmath>
#include <cstdint>
#include <random>
#include <sstream>
#include <stdexcept>
#include <vector>

#include "diagnostics/DetectableEdge.h"
#include "diagnostics/PermutationPValueSummary.h"
#include "diagnostics/PermutationPowerSummary.h"
#include "diagnostics/SequentialNullDistribution.h"
#include "SequentialStoppingPolicy.h"

using Catch::Approx;
using palvalidator::diagnostics::DetectableEdge;
using palvalidator::diagnostics::PatternPower;
using palvalidator::diagnostics::PermutationPowerSummary;
using palvalidator::diagnostics::PermutationPValueSummary;
using palvalidator::diagnostics::SequentialNullDistribution;
using palvalidator::diagnostics::TestedPValue;

// ---------------------------------------------------------------------------------------------
// SequentialNullDistribution
// ---------------------------------------------------------------------------------------------

TEST_CASE("SequentialNullDistribution: exact at the Besag-Clifford values, P(p = 1) = 1/(h + 1)",
          "[PermutationDiagnostics]")
{
  const SequentialNullDistribution d(10, 1000);
  for (std::uint32_t l : {10u, 11u, 20u, 200u, 500u, 1000u})
    CHECK(d.probabilityAtOrBelow(10.0 / l) == Approx(10.0 / l).epsilon(1e-9));
  CHECK(d.probabilityAtOrBelow(1.0) == 1.0);
  CHECK(1.0 - d.probabilityAtOrBelow(0.999) == Approx(1.0 / 11.0));   // P(p = 1)
  CHECK(d.probabilityAtOrBelow(0.5) == Approx(0.5));
  // Below h / n only the target stops: p = (k + 1) / 1001, k < 10.
  CHECK(d.probabilityAtOrBelow(0.0009) == 0.0);
  CHECK(d.probabilityAtOrBelow(1.0 / 1001.0) == Approx(1.0 / 1001.0));
  CHECK(d.probabilityAtOrBelow(0.001) == Approx(1.0 / 1001.0));
  CHECK(d.probabilityAtOrBelow(0.0099) == Approx(9.0 / 1001.0));
  CHECK(d.probabilityAtOrBelow(0.00999) == Approx(10.0 / 1001.0));   // all 10 target values
  // P(p <= 0.05): Besag-Clifford l = 200..1000 plus the 10 target values.
  CHECK(d.probabilityAtOrBelow(0.05) == Approx(10.0 * (1.0 / 200 - 1.0 / 1001) + 10.0 / 1001));
  // Between attainable values the probability stays at the value below.
  CHECK(d.probabilityAtOrBelow(0.0499) == Approx(d.probabilityAtOrBelow(10.0 / 201)));
  CHECK(d.probabilityAtOrBelow(-0.1) == 0.0);
}

TEST_CASE("SequentialNullDistribution: fewer accepted permutations than h (a cap stop)", "[PermutationDiagnostics]")
{
  // n = 5 < h = 10: every outcome is a cap stop with p = (k + 1) / 6, k = 0..5.
  const SequentialNullDistribution d(10, 5);
  CHECK(d.probabilityAtOrBelow(1.0 / 6.0) == Approx(1.0 / 6.0));
  CHECK(d.probabilityAtOrBelow(0.5) == Approx(0.5));
  CHECK(d.probabilityAtOrBelow(0.99) == Approx(5.0 / 6.0));
  CHECK_THROWS_AS(SequentialNullDistribution(0, 5), std::invalid_argument);
  CHECK_THROWS_AS(SequentialNullDistribution(10, 0), std::invalid_argument);
}

TEST_CASE("SequentialNullDistribution: a pattern too rarely accepted is conditioned on a Besag-Clifford stop",
          "[PermutationDiagnostics]")
{
  // n = 30 below a minimum of 40 at the cap: tested only after 10 extremes among l <= 30 accepted.
  const SequentialNullDistribution d(10, 30, false);
  const double bcStop = 1.0 - 10.0 / 31.0;
  CHECK(d.probabilityAtOrBelow(10.0 / 30.0) == Approx(10.0 * (1.0 / 30 - 1.0 / 31) / bcStop));
  CHECK(d.probabilityAtOrBelow(0.3) == 0.0);   // below h / n: no tested outcome
  CHECK(1.0 - d.probabilityAtOrBelow(0.999) == Approx((1.0 / 11.0) / bcStop));
  CHECK_THROWS_AS(SequentialNullDistribution(10, 5, false), std::invalid_argument);

  // From a stop: a Besag-Clifford stop after 12 accepted of 4,000 draws would have had 60 at a
  // 20,000 cap (tested); after 12 of 8,000 draws, 30 (conditioned).
  const auto tested = SequentialNullDistribution::forTestedPattern(10, 1000, 40, 20000, true, false, 12, 4000);
  CHECK(tested.getAvailableAccepted() == 60);
  CHECK(tested.isTestedWithoutBesagClifford());
  const auto conditioned = SequentialNullDistribution::forTestedPattern(10, 1000, 40, 20000, true, false, 12, 8000);
  CHECK(conditioned.getAvailableAccepted() == 30);
  CHECK_FALSE(conditioned.isTestedWithoutBesagClifford());
  // Fast acceptance, target and cap stops.
  CHECK(SequentialNullDistribution::forTestedPattern(10, 1000, 40, 20000, true, false, 15, 20).getAvailableAccepted() ==
        1000);
  CHECK(SequentialNullDistribution::forTestedPattern(10, 1000, 40, 20000, false, false, 1000, 1500)
          .getAvailableAccepted() == 1000);
  const auto cap = SequentialNullDistribution::forTestedPattern(10, 1000, 40, 20000, false, true, 55, 20000);
  CHECK(cap.getAvailableAccepted() == 55);
  CHECK(cap.isTestedWithoutBesagClifford());
}

TEST_CASE("SequentialNullDistribution: matches the stopping rule run on simulated patterns with no edge",
          "[PermutationDiagnostics]")
{
  // Simulated null patterns through the production tally: the real statistic and every accepted
  // permutation's are i.i.d. continuous. Three acceptance rates give Besag-Clifford and target
  // stops, tested cap stops, and patterns too rarely accepted to be tested at the cap (tested
  // only after an early Besag-Clifford stop, which favors large p-values).
  constexpr std::uint32_t h = 10, target = 200, cap = 2000, minAtCap = 20;
  const double acceptance[3] = {1.0, 0.05, 0.005};
  const mkc_timeseries::SequentialStoppingPolicy stopping(h, target, minAtCap);
  std::mt19937_64 rng(20270102);
  std::uniform_real_distribution<double> u(0.0, 1.0);
  std::vector<TestedPValue> tested;
  for (int i = 0; i < 9000; ++i)
    {
      const double real = u(rng);
      mkc_timeseries::SequentialPermutationTally t(stopping, cap);
      while (!t.isStopped())
        {
          const bool accepted = u(rng) < acceptance[i % 3];
          t.record(accepted, u(rng) > real, false);
        }
      const auto o = t.makeOutcome<double>(9, real);
      if (!o.isTested())
        continue;
      tested.emplace_back(o.getPValue(),
                          SequentialNullDistribution::forTestedPattern(
                            h, target, minAtCap, cap,
                            o.getStopReason() == mkc_timeseries::PermutationStopReason::kBesagClifford,
                            o.getStopReason() == mkc_timeseries::PermutationStopReason::kCap, o.getAccepted(),
                            o.getDraws()));
    }
  const PermutationPValueSummary s(tested, 0.05);
  REQUIRE(s.getTestedCount() > 5000);
  for (double x : {0.005, 0.01, 0.05, 0.1, 0.5, 0.9, 0.95, 0.999})
    {
      const double expected = s.expectedAtOrBelowUnderNull(x);
      const double observed = static_cast<double>(s.countAtOrBelow(x));
      const double n = static_cast<double>(s.getTestedCount());
      const double sd = std::sqrt(expected * (1.0 - expected / n));
      INFO("x = " << x << ": observed " << observed << ", expected " << expected);
      CHECK(std::fabs(observed - expected) <= 4.0 * sd + 1.0);
    }
  CHECK(s.getPi0() == Approx(1.0).epsilon(0.05));
  // The uniform expectation is wrong at the top: about 1/11 of the p-values are 1.
  const double top = static_cast<double>(s.getTestedCount() - s.countAtOrBelow(0.95)) / s.getTestedCount();
  CHECK(top > 0.08);
}

// ---------------------------------------------------------------------------------------------
// PermutationPValueSummary
// ---------------------------------------------------------------------------------------------

namespace
{
  // The p-values with the production defaults' null (h = 10, target 1,000) for every pattern.
  std::vector<TestedPValue> withDefaultNull(const std::vector<double>& pValues)
  {
    std::vector<TestedPValue> tested;
    for (double p : pValues)
      tested.emplace_back(p, SequentialNullDistribution(10, 1000));
    return tested;
  }
}

TEST_CASE("PermutationPValueSummary: survivors, the no-edge expectation and pi0", "[PermutationDiagnostics]")
{
  // 20 p-values: 0.05 (at the threshold, included), 0.001, 0.2, 0.6 x 10, 0.9 x 7.
  std::vector<double> p = {0.05, 0.001, 0.2};
  p.insert(p.end(), 10, 0.6);
  p.insert(p.end(), 7, 0.9);
  const PermutationPValueSummary s(withDefaultNull(p), 0.05);
  const SequentialNullDistribution null(10, 1000);

  CHECK(s.getTestedCount() == 20);
  CHECK(s.getSurvivorCount() == 2);
  CHECK(s.getExpectedSurvivorsUnderNull() == Approx(20.0 * null.probabilityAtOrBelow(0.05)));
  CHECK(s.countAtOrBelow(0.001) == 1);
  // 17 of 20 above 0.5, against 10 expected: pi0 = 1.7 (not capped).
  CHECK(s.getPi0() == Approx(1.7));
}

TEST_CASE("PermutationPValueSummary: the histogram's bins and no-edge counts", "[PermutationDiagnostics]")
{
  const PermutationPValueSummary s(withDefaultNull({0.0, 0.001, 0.0011, 0.05, 0.96, 1.0}), 0.05);
  const SequentialNullDistribution null(10, 1000);
  const auto bins = s.getHistogram();
  REQUIRE(bins.size() == 14);
  CHECK(bins.front().getLower() == 0.0);
  CHECK(bins.front().getUpper() == Approx(0.001));
  CHECK(bins[0].getCount() == 2);     // [0, 0.001]: 0 and 0.001
  CHECK(bins[1].getCount() == 1);     // (0.001, 0.01]
  CHECK(bins[2].getCount() == 1);     // (0.01, 0.05]
  CHECK(bins.back().getCount() == 2); // (0.95, 1]
  CHECK(bins[2].getExpectedUnderNull() ==
        Approx(6.0 * (null.probabilityAtOrBelow(0.05) - null.probabilityAtOrBelow(0.01))));
  CHECK(bins.back().getExpectedUnderNull() == Approx(6.0 / 11.0));   // p = 1 with probability 1/11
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

TEST_CASE("PermutationPValueSummary: invalid input is refused; no patterns is reported", "[PermutationDiagnostics]")
{
  CHECK_THROWS_AS(PermutationPValueSummary(withDefaultNull({0.5}), 0.0), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary(withDefaultNull({0.5}), 1.0), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary(withDefaultNull({1.5}), 0.05), std::invalid_argument);
  CHECK_THROWS_AS(PermutationPValueSummary(withDefaultNull({-0.1}), 0.05), std::invalid_argument);

  const PermutationPValueSummary empty({}, 0.05);
  CHECK(empty.getPi0() == 1.0);
  std::ostringstream os;
  empty.write(os);
  CHECK(os.str().find("No tested patterns") != std::string::npos);
}

TEST_CASE("PermutationPValueSummary: the report names survivors, the expectation and pi0", "[PermutationDiagnostics]")
{
  const PermutationPValueSummary s(withDefaultNull({0.01, 0.3, 0.7, 0.9}), 0.05);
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
