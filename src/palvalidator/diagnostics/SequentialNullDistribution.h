#pragma once

#include <cstdint>

namespace palvalidator::diagnostics
{
  /**
   * @brief The exact distribution of a sequential permutation test's p-value for a pattern with no
   *        edge (SequentialStoppingPolicy: Besag-Clifford, target and cap stops).
   *
   * With h the Besag-Clifford count of extremes and n the accepted permutations available to the
   * pattern (the target, or the accepted count at the cap), the real statistic's rank among the
   * accepted permutations is uniform when the pattern has no edge, and:
   *
   *   - sampling stops at the h-th extreme after l accepted permutations, p = h / l, with
   *     probability h / (l (l + 1)), for l = h..n;
   *   - otherwise it reaches n accepted with k < h extremes, p = (k + 1) / (n + 1), with
   *     probability 1 / (n + 1) each, for k = 0..min(h - 1, n).
   *
   * So P(p <= h / l) = h / l exactly at the Besag-Clifford values, P(p = 1) = 1 / (h + 1) (about
   * 9% for h = 10, where a uniform p-value would put 5% above 0.95), and P(p > 0.5) = 0.5. Ties
   * are taken as absent (continuous statistics).
   *
   * A pattern whose n is below the minimum accepted at the cap is untestable if it reaches the
   * cap, so it is tested only if it stops by Besag-Clifford, which favors large p-values. For such
   * a pattern the distribution is conditioned on a Besag-Clifford stop.
   *
   * Usage: construct for one tested pattern and read probabilityAtOrBelow(); sum over the tested
   * patterns for the counts expected with no edge.
   *
   * @param besagCliffordExtremes h, >= 1.
   * @param availableAccepted n, the accepted permutations the pattern can reach (the target, or
   *        the accepted count at the cap), >= 1.
   * @param testedWithoutBesagClifford Whether the pattern is tested when it reaches n without h
   *        extremes: true at the target, or at the cap with at least the minimum accepted.
   */
  class SequentialNullDistribution
  {
  public:
    /**
     * @brief The distribution for one pattern.
     * @param besagCliffordExtremes h.
     * @param availableAccepted n.
     * @param testedWithoutBesagClifford Whether a stop at n without h extremes is tested.
     * @throws std::invalid_argument if h or n is 0, or if n < h and stops at n are not tested
     *         (the pattern could not be tested at all).
     */
    SequentialNullDistribution(std::uint32_t besagCliffordExtremes, std::uint32_t availableAccepted,
                               bool testedWithoutBesagClifford = true);

    /**
     * @brief The distribution for a tested pattern, from its stop and the stopping rule.
     *
     * n is the target for a target stop and the accepted count for a cap stop. For a
     * Besag-Clifford stop n is estimated from the pattern's acceptance rate: the accepted count
     * times cap / draws, at most the target.
     *
     * @param besagCliffordExtremes h.
     * @param targetAccepted The stopping rule's target.
     * @param minAcceptedAtCap The fewest accepted permutations at the cap for a tested pattern.
     * @param maxDraws The cap on draws.
     * @param stoppedByBesagClifford Whether the pattern stopped by Besag-Clifford.
     * @param stoppedAtCap Whether the pattern stopped at the cap.
     * @param accepted The pattern's accepted permutations.
     * @param draws The pattern's permutations drawn.
     * @return The distribution.
     * @throws std::invalid_argument as the constructor.
     */
    static SequentialNullDistribution forTestedPattern(std::uint32_t besagCliffordExtremes,
                                                       std::uint32_t targetAccepted,
                                                       std::uint32_t minAcceptedAtCap, std::uint32_t maxDraws,
                                                       bool stoppedByBesagClifford, bool stoppedAtCap,
                                                       std::uint32_t accepted, std::uint32_t draws);

    /**
     * @brief The probability that the p-value is at or below x when the pattern has no edge.
     * @param x The level.
     * @return P(p <= x), in [0, 1].
     */
    double probabilityAtOrBelow(double x) const;

    /**
     * @brief h.
     * @return The Besag-Clifford count of extremes.
     */
    std::uint32_t getBesagCliffordExtremes() const { return mH; }

    /**
     * @brief n.
     * @return The accepted permutations available.
     */
    std::uint32_t getAvailableAccepted() const { return mN; }

    /**
     * @brief Whether a stop at n without h extremes is tested.
     * @return false if the distribution is conditioned on a Besag-Clifford stop.
     */
    bool isTestedWithoutBesagClifford() const { return mTestedWithoutBesagClifford; }

  private:
    std::uint32_t mH;
    std::uint32_t mN;
    bool mTestedWithoutBesagClifford;
  };
}
