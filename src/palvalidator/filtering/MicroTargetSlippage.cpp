#include "filtering/MicroTargetSlippage.h"

#include "DecimalConstants.h"
#include "PalAst.h"
#include "PalStrategy.h"

namespace palvalidator
{
  namespace filtering
  {
    std::optional<Num> averageProfitTargetPercent(const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies)
    {
      Num sumTargets = mkc_timeseries::DecimalConstants<Num>::DecimalZero;
      std::size_t count = 0;
      for (const auto& strat : strategies)
        {
          if (strat && strat->getPalPattern())
            {
              sumTargets = sumTargets + strat->getPalPattern()->getProfitTargetAsDecimal();
              ++count;
            }
        }
      if (count == 0)
        return std::nullopt;
      return sumTargets / Num(count);
    }

    std::optional<Num> effectiveSlippageFloor(const std::optional<Num>& averageTargetPercent,
                                              const std::optional<Num>& configuredSlippage,
                                              const std::optional<OOSSpreadStats>& oosSpreadStats,
                                              std::ostream& out)
    {
      using mkc_timeseries::DecimalConstants;

      if (!averageTargetPercent || !(*averageTargetPercent < kMicroTargetThresholdPercent))
        return configuredSlippage;   // not a micro-target strategy: usually 10 bps

      // The average target is already in percent: printed as it is.
      if (oosSpreadStats.has_value())
        {
          out << "      [Auto-Tune] Detected Micro-Target Strategy (Avg Target: " << *averageTargetPercent
              << "%).\n"
              << "      [Auto-Tune] Policy: Removing 10bps fixed floor. Using actual OOS spread statistics ("
              << (oosSpreadStats->mean * DecimalConstants<Num>::DecimalOneHundred) << "%).\n";
          // 0 makes makeCostStressHurdles use max(0, actual spread / 2): the actual spread drives
          // the cost.
          return Num("0.0");
        }

      const Num lowVolFallback = Num("0.0002");   // 2 bps
      out << "      [Auto-Tune] Detected Micro-Target Strategy (Avg Target: " << *averageTargetPercent << "%).\n"
          << "      [Auto-Tune] Warning: No OOS spread stats available. Lowering floor to 2 bps ("
          << (lowVolFallback * DecimalConstants<Num>::DecimalOneHundred) << "%).\n";
      return lowVolFallback;
    }
  }
}
