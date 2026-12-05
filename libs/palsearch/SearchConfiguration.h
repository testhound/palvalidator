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
#include "PalSearchTypes.h"
#include "TemplateCatalog.h"
#include "number.h"

namespace mkc_palsearch
{
  /// The base target/stop and minimum profitability of one side.
  struct SideParameters
  {
    num::DefaultNumber targetPercent;   ///< profit target, percent of entry (printed exactly)
    num::DefaultNumber stopPercent;     ///< stop loss, percent of entry (printed exactly)
    double minProfitabilityPercent = 0; ///< palsetup: 100 * Pf / (Pf + T/S)
  };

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

    /// When a delayed signal may be taken after the previous exit; the backtester takes the same
    /// setting (StrategyOptions), so both report the same statistics (DESIGN.md 8.6).
    /// SignalBar in production; PalFormationBar reproduces PAL (--pal-compatible).
    mkc_palsearch::DelayBlockingRule delayBlockingRule = mkc_palsearch::defaultDelayBlockingRule;

    /// If set, each trade's target and stop are rounded to this security's execution tick exactly
    /// as the backtester rounds them (ExitPriceRounding; production). Unset: PAL's unrounded prices
    /// (--pal-compatible, the reference generator, the PAL fixtures). The palsearch command sets it
    /// from the symbol unless --pal-compatible or --exit-prices unrounded is given.
    std::optional<std::string> exitTickSymbol;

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
