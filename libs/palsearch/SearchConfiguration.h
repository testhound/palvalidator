// SearchConfiguration.h
//
// Settings of one search (DESIGN.md 5.7). In production palsetup fills the per-side target, stop
// and minimum profitability; in tests they are set directly.

#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>

#include "DelayBlockingRule.h"
#include "ExitRules.h"
#include "PalSearchTypes.h"
#include "TemplateCatalog.h"
#include "number.h"

namespace mkc_palsearch
{
  /**
   * @brief What one side (long or short) trades with: its target and stop in percent of the entry
   *        price, and the win % a pattern needs (the profitability threshold, AcceptanceFilter).
   *
   * The search does not compute these. In production palsetup bootstraps the target and stop
   * from the in-sample returns and computes the threshold (libs/palsetup), and `palsearch --setup`
   * fills them in; in tests they are set directly. Target and stop are percentages: 1.08 means
   * 1.08%.
   */
  struct SideParameters
  {
    num::DefaultNumber targetPercent;   ///< profit target, percent of entry (printed exactly)
    num::DefaultNumber stopPercent;     ///< stop loss, percent of entry (printed exactly)
    double minProfitabilityPercent = 0; ///< palsetup: 100 * Pf / (Pf + T/S)
  };

  /**
   * @brief All the settings of one search; PatternSearchEngine takes a copy.
   *
   * A side is searched if it has SideParameters. The other fields have defaults:
   * - candidateWindowBars, maxDelay, minTrades, maxConsecutiveLosers, minProfitFactor and
   *   searchModes are PAL's search settings;
   * - delayBlockingRule, exitTickSymbol and the exit rules decide how trades are simulated. Their
   *   defaults are palvalidator's (SignalBar, no same-day exits, 8 bars) except exitTickSymbol,
   *   which is unset (PAL's unrounded prices). The palsearch command sets exitTickSymbol and
   *   PAL's exit rules; usePalTradingRules() sets everything as PAL trades, for comparisons with
   *   PAL's exports.
   * - sourceFile is only copied into each pattern's "File:" field and must not be empty.
   */
  struct SearchConfiguration
  {
    /// The export's "File:" field: the in-sample data file name.
    std::string sourceFile;

    /// Parameters per side; a side without parameters is not searched.
    std::optional<SideParameters> longSide;
    std::optional<SideParameters> shortSide;

    /// Candidate window (PAL "Search Depth", DESIGN.md 5.10): rankings are candidates only if they
    /// occur in the last `candidateWindowBars` bars. 0 = the entire in-sample history (production
    /// default); 500 = PAL-compatible. Evaluation always uses the entire history.
    std::uint32_t candidateWindowBars = 0;

    /// Delays 0..maxDelay are evaluated (0 = delay off).
    std::uint32_t maxDelay = 5;

    /// When a delayed signal may be taken after the previous exit (DESIGN.md 8.6). SignalBar in
    /// production, which is the backtester's rule; PalFormationBar reproduces PAL
    /// (--pal-compatible).
    mkc_palsearch::DelayBlockingRule delayBlockingRule = mkc_palsearch::defaultDelayBlockingRule;

    /// If set, each trade's target and stop are rounded to this security's execution tick exactly
    /// as the backtester rounds them (ExitPriceRounding; production). Unset: PAL's unrounded prices
    /// (--pal-compatible, the reference generator, the PAL fixtures). The palsearch command sets it
    /// from the symbol unless --pal-compatible or --exit-prices unrounded is given.
    std::optional<std::string> exitTickSymbol;

    /// Exit rules (ExitRules.h, DESIGN.md 8.6), palvalidator's "same day exits" and "max holding
    /// period" answers. These library defaults are palvalidator's (no same-day exits, 8 bars per
    /// side); the palsearch command defaults to PAL's (same-day exits, no holding period, 0).
    bool sameDayExits = false;
    std::uint32_t maxHoldingPeriodLong = kDefaultMaxHoldingPeriod;
    std::uint32_t maxHoldingPeriodShort = kDefaultMaxHoldingPeriod;

    /// The exit rules of one side.
    ExitRules exitRules(Side side) const
    {
      return ExitRules{sameDayExits, side == Side::Long ? maxHoldingPeriodLong : maxHoldingPeriodShort};
    }

    /// PAL's trading rules (--pal-compatible, the reference and the PAL fixtures): PalFormationBar,
    /// unrounded prices, same-day exits, no holding period. The candidate window is separate.
    void usePalTradingRules()
    {
      delayBlockingRule = mkc_palsearch::DelayBlockingRule::PalFormationBar;
      exitTickSymbol.reset();
      sameDayExits = true;
      maxHoldingPeriodLong = 0;
      maxHoldingPeriodShort = 0;
    }

    std::uint32_t minTrades = 9;
    std::uint32_t maxConsecutiveLosers = 4;

    /// Minimum profit factor, 0 = off (PAL setting; does not bind at or below 2).
    double minProfitFactor = 0.0;

    /// Search modes to run (PAL Deep search = all four).
    std::set<SearchMode> searchModes = allSearchModes();

    /// The parameters of `side`. @throws std::invalid_argument if that side is not configured.
    const SideParameters& sideParameters(Side side) const
    {
      const auto& p = (side == Side::Long) ? longSide : shortSide;
      if (!p)
        throw std::invalid_argument(std::string("SearchConfiguration: no parameters for the ") +
                                    (side == Side::Long ? "long" : "short") + " side");
      return *p;
    }
  };
} // namespace mkc_palsearch
