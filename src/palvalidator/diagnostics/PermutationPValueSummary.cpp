#include "PermutationPValueSummary.h"

#include <algorithm>
#include <iomanip>
#include <stdexcept>

namespace palvalidator::diagnostics
{
  namespace
  {
    /// Tolerance for comparing decimal p-values with bin edges and the threshold.
    constexpr double kEdgeTolerance = 1e-9;
    /// Storey's lambda.
    constexpr double kStoreyLambda = 0.5;
    /// The histogram's bin edges.
    const std::vector<double> kBinEdges = {0.0, 0.001, 0.01, 0.05, 0.1, 0.2, 0.3, 0.4,
                                           0.5, 0.6,   0.7,  0.8,  0.9, 0.95, 1.0};
  }

  PermutationPValueSummary::PermutationPValueSummary(std::vector<TestedPValue> testedPValues, double threshold)
    : mPValues(std::move(testedPValues)), mThreshold(threshold)
  {
    if (!(threshold > 0.0 && threshold < 1.0))
      throw std::invalid_argument("PermutationPValueSummary: the threshold must be in (0, 1)");
    for (const auto& t : mPValues)
      if (!(t.getPValue() >= 0.0 && t.getPValue() <= 1.0))
        throw std::invalid_argument("PermutationPValueSummary: every p-value must be in [0, 1]");
  }

  double PermutationPValueSummary::expectedAtOrBelowUnderNull(double x) const
  {
    double expected = 0.0;
    for (const auto& t : mPValues)
      expected += t.getNull().probabilityAtOrBelow(x);
    return expected;
  }

  std::size_t PermutationPValueSummary::countAtOrBelow(double x) const
  {
    return static_cast<std::size_t>(std::count_if(mPValues.begin(), mPValues.end(), [x](const TestedPValue& t) {
      return t.getPValue() <= x + kEdgeTolerance;
    }));
  }

  double PermutationPValueSummary::getPi0() const
  {
    const double expectedAbove = static_cast<double>(mPValues.size()) - expectedAtOrBelowUnderNull(kStoreyLambda);
    if (mPValues.empty() || expectedAbove <= 0.0)
      return 1.0;
    return static_cast<double>(mPValues.size() - countAtOrBelow(kStoreyLambda)) / expectedAbove;
  }

  std::vector<PValueBin> PermutationPValueSummary::getHistogram() const
  {
    std::vector<PValueBin> bins;
    for (std::size_t i = 1; i < kBinEdges.size(); ++i)
      {
        const double lower = kBinEdges[i - 1], upper = kBinEdges[i];
        const std::size_t below = i == 1 ? 0 : countAtOrBelow(lower);
        const double expectedBelow = i == 1 ? 0.0 : expectedAtOrBelowUnderNull(lower);
        bins.emplace_back(lower, upper, countAtOrBelow(upper) - below,
                          expectedAtOrBelowUnderNull(upper) - expectedBelow);
      }
    return bins;
  }

  void PermutationPValueSummary::write(std::ostream& os) const
  {
    const auto flags = os.flags();
    const auto precision = os.precision();
    os << std::fixed;
    os << "=== Permutation p-values against no edge ===\n";
    if (mPValues.empty())
      {
        os << "No tested patterns.\n";
        os.flags(flags);
        os.precision(precision);
        return;
      }
    const double n = static_cast<double>(mPValues.size());
    os << "Tested patterns: " << mPValues.size() << "\n";
    os << "Survivors (p <= " << std::setprecision(3) << mThreshold
       << "): " << getSurvivorCount() << " (" << std::setprecision(2)
       << 100.0 * static_cast<double>(getSurvivorCount()) / n << "%); expected with no edge: " << std::setprecision(1)
       << getExpectedSurvivorsUnderNull() << "\n";
    os << "p <= 0.001: " << countAtOrBelow(0.001) << "; expected with no edge: " << std::setprecision(1)
       << expectedAtOrBelowUnderNull(0.001) << "\n";
    os << "pi0 (Storey, lambda 0.5): " << std::setprecision(3) << getPi0()
       << " (about 1 or above: no sign of patterns with an edge)\n";
    os << "Histogram (observed / expected with no edge; expectations exact for the sequential test):\n";
    for (const auto& bin : getHistogram())
      {
        os << "  " << (bin.getLower() == 0.0 ? "[" : "(") << std::setprecision(3) << bin.getLower() << ", "
           << bin.getUpper() << "]  " << std::setw(8) << bin.getCount() << "  " << std::setw(10)
           << std::setprecision(1) << bin.getExpectedUnderNull() << "  ";
        if (bin.getExpectedUnderNull() > 0.0)
          os << std::setprecision(2) << static_cast<double>(bin.getCount()) / bin.getExpectedUnderNull();
        os << "\n";
      }
    os << "Only the counts relative to the no-edge expectation carry information: survivors near the "
          "expected count are what chance alone gives.\n";
    os.flags(flags);
    os.precision(precision);
  }
}
