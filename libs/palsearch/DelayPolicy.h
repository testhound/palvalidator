// DelayPolicy.h
//
// Choosing one delay per ranking (DESIGN.md 3.8, 5.5). PAL's rule is not known exactly, so the
// policy is pluggable.

#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "AcceptanceFilter.h"
#include "PalTradeSimulator.h"

namespace mkc_palsearch
{
  /**
   * @brief Chooses which delay of a ranking to report.
   *
   * Each ranking is simulated at every delay 0 .. maxDelay, and several delays may pass the
   * filter, but PAL reports at most one pattern per ranking and side. PAL does not document how it
   * chooses; PalCompatibleDelayPolicy is the rule measured to match it best and is the default.
   *
   * To try another rule, implement choose() and pass the policy to PatternSearchEngine's
   * constructor. choose() is called from every search task at once, so an implementation must be
   * stateless (or otherwise thread-safe).
   */
  class DelayPolicy
  {
  public:
    virtual ~DelayPolicy() = default;

    /**
     * @param perDelay  statistics of the ranking at delay 0, 1, ..., maxDelay
     * @return the chosen delay, or nothing if no delay passes the filter
     */
    virtual std::optional<std::uint32_t> choose(const std::vector<TradeStatistics>& perDelay,
                                                const AcceptanceFilter& filter) const = 0;
  };

  /**
   * @brief The best-matching hypothesis for PAL (about 95% of DIA): scan d = 0, 1, ..., keep the
   *        first delay that passes, and replace it only with a later delay whose nominal win % is
   *        strictly higher. "Strictly higher" uses the reference generator's tolerance
   *        (> best + 1e-9). The nominal win % is the one the profitability threshold tests
   *        (TradeStatistics::nominalWinPercent, DESIGN.md 3.7); without time exits it is the win %,
   *        bit for bit, so under PAL's trading rules this is PAL's rule.
   */
  class PalCompatibleDelayPolicy : public DelayPolicy
  {
  public:
    std::optional<std::uint32_t> choose(const std::vector<TradeStatistics>& perDelay,
                                        const AcceptanceFilter& filter) const override
    {
      std::optional<std::uint32_t> best;
      for (std::uint32_t d = 0; d < perDelay.size(); ++d)
        {
          if (!filter.passes(perDelay[d]))
            continue;
          if (!best || perDelay[d].nominalWinPercent() >
                         perDelay[*best].nominalWinPercent() + AcceptanceFilter::kTolerance)
            best = d;
        }
      return best;
    }
  };

  /**
   * @brief An alternative policy: the smallest delay that passes (DESIGN.md 3.8, "delay 0 if it
   *        passes"). It matches PAL less often than PalCompatibleDelayPolicy.
   *
   * (PalCompatibleDelayPolicy is itself "the highest nominal win %, the smallest delay on a tie",
   * so no separate maximum-win % policy exists.)
   */
  class FirstPassingDelayPolicy : public DelayPolicy
  {
  public:
    std::optional<std::uint32_t> choose(const std::vector<TradeStatistics>& perDelay,
                                        const AcceptanceFilter& filter) const override
    {
      for (std::uint32_t d = 0; d < perDelay.size(); ++d)
        {
          if (filter.passes(perDelay[d]))
            return d;
        }
      return std::nullopt;
    }
  };
} // namespace mkc_palsearch
