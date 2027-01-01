#include "SequentialNullDistribution.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace palvalidator::diagnostics
{
  namespace
  {
    /// Tolerance for p-values stored to 8 decimal places, compared with exact fractions.
    constexpr double kTolerance = 1e-8;
  }

  SequentialNullDistribution::SequentialNullDistribution(std::uint32_t besagCliffordExtremes,
                                                         std::uint32_t availableAccepted,
                                                         bool testedWithoutBesagClifford)
    : mH(besagCliffordExtremes), mN(availableAccepted), mTestedWithoutBesagClifford(testedWithoutBesagClifford)
  {
    if (mH == 0)
      throw std::invalid_argument("SequentialNullDistribution: the Besag-Clifford count must be positive");
    if (mN == 0)
      throw std::invalid_argument("SequentialNullDistribution: the accepted permutations must be positive");
    if (!mTestedWithoutBesagClifford && mN < mH)
      throw std::invalid_argument("SequentialNullDistribution: a pattern with n < h and no tested stop at n "
                                  "cannot be tested");
  }

  SequentialNullDistribution SequentialNullDistribution::forTestedPattern(
    std::uint32_t besagCliffordExtremes, std::uint32_t targetAccepted, std::uint32_t minAcceptedAtCap,
    std::uint32_t maxDraws, bool stoppedByBesagClifford, bool stoppedAtCap, std::uint32_t accepted,
    std::uint32_t draws)
  {
    if (stoppedAtCap)
      return SequentialNullDistribution(besagCliffordExtremes, accepted, accepted >= minAcceptedAtCap);
    if (!stoppedByBesagClifford || draws == 0)
      return SequentialNullDistribution(besagCliffordExtremes, targetAccepted, true);
    // Besag-Clifford stop: the accepted count the pattern would have had at the cap, at its rate.
    const double atCap = static_cast<double>(accepted) * static_cast<double>(maxDraws) / static_cast<double>(draws);
    if (atCap >= static_cast<double>(targetAccepted))
      return SequentialNullDistribution(besagCliffordExtremes, targetAccepted, true);
    const auto n = std::max(accepted, static_cast<std::uint32_t>(std::floor(atCap)));
    return SequentialNullDistribution(besagCliffordExtremes, n, n >= minAcceptedAtCap);
  }

  double SequentialNullDistribution::probabilityAtOrBelow(double x) const
  {
    if (x < 0.0)
      return 0.0;
    if (x >= 1.0)
      return 1.0;
    const double h = static_cast<double>(mH);
    const double n = static_cast<double>(mN);
    const double level = x + kTolerance;

    // Besag-Clifford stops: p = h / l <= level for l >= l0; probabilities h / (l (l + 1)) sum to
    // h (1 / l0 - 1 / (n + 1)) over l = l0..n.
    double probability = 0.0;
    const double l0 = std::max(h, std::ceil(h / level - kTolerance));
    if (l0 <= n)
      probability += h * (1.0 / l0 - 1.0 / (n + 1.0));

    // Tested only after a Besag-Clifford stop: condition on one (probability 1 - h / (n + 1)).
    if (!mTestedWithoutBesagClifford)
      return std::min(1.0, probability / (1.0 - h / (n + 1.0)));

    // Target or cap stops: p = (k + 1) / (n + 1) <= level for k + 1 <= level (n + 1), k < min(h, n + 1).
    const double reachable = std::min(h, n + 1.0);
    const double atOrBelow = std::min(reachable, std::floor(level * (n + 1.0)));
    probability += std::max(0.0, atOrBelow) / (n + 1.0);

    return std::min(1.0, probability);
  }
}
