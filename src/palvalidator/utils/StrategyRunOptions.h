#pragma once

#include <string>

#include "BacktesterStrategy.h"

namespace palvalidator
{
namespace utils
{

/**
 * @brief Bundles strategy-construction parameters that are determined per
 *        validation run.
 *
 * Carries:
 *   - sameDayExits           (passed alongside StrategyOptions at strategy ctor)
 *   - maxHoldingPeriodLong   (long-side time exit, in bars; 0 = unlimited)
 *   - maxHoldingPeriodShort  (short-side time exit, in bars; 0 = unlimited)
 *
 * Defaults reproduce the legacy behavior of mkc_timeseries::defaultStrategyOptions:
 * symmetric 8-bar holding period on both sides, no same-day exits, no pyramiding.
 *
 * Instances are immutable once constructed: pass all values to the constructor,
 * read them via getters, and convert to a mkc_timeseries::StrategyOptions at the
 * strategy-construction site via toStrategyOptions().
 */
class StrategyRunOptions
{
public:
  /**
   * @brief Construct with all parameters explicit.
   *
   * All parameters have defaults so a default-constructed instance reproduces
   * the legacy symmetric 8-bar configuration.
   *
   * @param sameDayExits           Enable same-day stop/limit evaluation on the entry bar.
   * @param maxHoldingPeriodLong   Maximum bars to hold a long position. 0 = unlimited.
   * @param maxHoldingPeriodShort  Maximum bars to hold a short position. 0 = unlimited.
   */
  explicit StrategyRunOptions(bool         sameDayExits          = false,
                              unsigned int maxHoldingPeriodLong  = 8u,
                              unsigned int maxHoldingPeriodShort = 8u)
    : mSameDayExits(sameDayExits),
      mMaxHoldingPeriodLong(maxHoldingPeriodLong),
      mMaxHoldingPeriodShort(maxHoldingPeriodShort)
  {}

  /** @brief Whether same-day stop/limit exits are enabled. */
  bool getSameDayExits() const
  {
    return mSameDayExits;
  }

  /** @brief Maximum bars to hold a long position; 0 means unlimited. */
  unsigned int getMaxHoldingPeriodLong() const
  {
    return mMaxHoldingPeriodLong;
  }

  /** @brief Maximum bars to hold a short position; 0 means unlimited. */
  unsigned int getMaxHoldingPeriodShort() const
  {
    return mMaxHoldingPeriodShort;
  }

  /** @brief True when the long and short max holding periods are equal. */
  bool isHoldingPeriodSymmetric() const
  {
    return mMaxHoldingPeriodLong == mMaxHoldingPeriodShort;
  }

  /**
   * @brief The exit rules as one line of text, as the reports print them:
   *        "same-day exits no, max hold long 8, short 8" (0 bars is printed as "none").
   */
  std::string describeExitRules() const
  {
    auto bars = [](unsigned int n) { return n == 0 ? std::string("none") : std::to_string(n); };
    return std::string("same-day exits ") + (mSameDayExits ? "yes" : "no") + ", max hold long " +
           bars(mMaxHoldingPeriodLong) + ", short " + bars(mMaxHoldingPeriodShort);
  }

  /**
   * @brief Build a mkc_timeseries::StrategyOptions for use at strategy
   *        construction sites.
   *
   * Selects the asymmetric (4-arg) StrategyOptions constructor when the long
   * and short values differ, the symmetric (3-arg) constructor otherwise.
   * The two are interchangeable when the values are equal — this just keeps
   * intent clear at the call site.
   */
  mkc_timeseries::StrategyOptions toStrategyOptions() const
  {
    if (isHoldingPeriodSymmetric())
    {
      return mkc_timeseries::StrategyOptions(/*pyramidingEnabled=*/false,
                                             /*maxPyramidPositions=*/0,
                                             mMaxHoldingPeriodLong);
    }
    return mkc_timeseries::StrategyOptions(/*pyramidingEnabled=*/false,
                                           /*maxPyramidPositions=*/0,
                                           mMaxHoldingPeriodLong,
                                           mMaxHoldingPeriodShort);
  }

private:
  bool         mSameDayExits;
  unsigned int mMaxHoldingPeriodLong;
  unsigned int mMaxHoldingPeriodShort;
};

}  // namespace utils
}  // namespace palvalidator