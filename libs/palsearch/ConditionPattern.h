// ConditionPattern.h
//
// A PAL pattern reduced to what the search engine needs: a conjunction of strict greater-than
// conditions between price points, a side, and percentage target and stop.
//
// It is read from the existing priceactionlab AST (fromAst) so that patterns parsed from a PAL
// export can be evaluated and simulated with the engine's own code (DESIGN.md 6, tests 2 and 3).

#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "PalSearchTypes.h"
#include "PriceMatrix.h"

class PriceActionLabPattern;

namespace mkc_palsearch
{
  /**
   * @brief A pattern evaluated condition by condition: a test and verification aid, not part of
   *        the search.
   *
   * The search never evaluates conditions bar by bar; it works from ranking groups. This class
   * does it the direct way, so patterns from PAL's own exports (read with fromAst()) can be run
   * through the search's simulator and compared with what PAL printed (acceptance tests 2 and 3),
   * and so tests can cross-check the ranking groups. formationBars() gives what
   * PalTradeSimulator takes.
   *
   * It is the only class that reads the priceactionlab AST. The search core must not depend on it.
   */
  class ConditionPattern
  {
  public:
    /**
     * @throws std::invalid_argument if there are no conditions or a percentage is not positive.
     */
    ConditionPattern(Side side,
                     double targetPct,
                     double stopPct,
                     std::vector<GreaterThanCondition> conditions);

    /**
     * @brief Reads a parsed PAL pattern.
     *
     * Conditions are taken in their textual order (the parser nests AND to the left).
     * @throws std::invalid_argument if the pattern references anything other than
     *         OPEN, HIGH, LOW or CLOSE, or uses an unsupported expression type.
     */
    static ConditionPattern fromAst(const PriceActionLabPattern& pattern);

    Side side() const { return mSide; }
    double targetPercent() const { return mTargetPct; }
    double stopPercent() const { return mStopPct; }
    const std::vector<GreaterThanCondition>& conditions() const { return mConditions; }

    /// Smallest offset of any point: PAL's delay (DESIGN.md 3.4).
    std::uint32_t delay() const { return mMinOffset; }

    /// Largest offset of any point: the first bar the pattern can be evaluated on.
    std::uint32_t maxOffset() const { return mMaxOffset; }

    /// True if each condition's right-hand side is the next condition's left-hand side.
    bool isChain() const;

    /// The same pattern with every offset reduced by delay() (the undelayed ranking).
    ConditionPattern withoutDelay() const;

    /// True if every condition holds at `bar` with strict '>' (false before maxOffset()).
    bool holdsAt(const PriceMatrix& prices, std::size_t bar) const;

    /// All bars on which the pattern holds, ascending.
    std::vector<std::uint32_t> firingBars(const PriceMatrix& prices) const;

    /// Firing bars minus delay(): the bars on which the undelayed ranking formed.
    std::vector<std::uint32_t> formationBars(const PriceMatrix& prices) const;

  private:
    Side mSide;
    double mTargetPct;
    double mStopPct;
    std::vector<GreaterThanCondition> mConditions;
    std::uint32_t mMinOffset;
    std::uint32_t mMaxOffset;
  };
} // namespace mkc_palsearch
