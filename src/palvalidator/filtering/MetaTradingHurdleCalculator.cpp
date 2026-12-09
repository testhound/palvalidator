#include "filtering/MetaTradingHurdleCalculator.h"

#include "DecimalConstants.h"

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      void MetaCostHurdles::print(std::ostream& os, const Num& lbAnnualized, const char* context) const
      {
        const auto pct = [](const Num& v) { return v * mkc_timeseries::DecimalConstants<Num>::DecimalOneHundred; };
        os << "      [CostHurdle/" << (context ? context : "Run") << "]\n"
           << "         Trades/yr: " << mAnnualizedTrades << ", mean round trip: " << pct(mMeanRoundTripCost)
           << "% (returns are net of it)\n"
           << "         Hurdles (%): Base (RF + premium)=" << pct(mBaseHurdle)
           << "%, Stress (+ costs again)=" << pct(mStressHurdle) << "%\n"
           << "         LB (%):     " << pct(lbAnnualized) << "%\n"
           << "         Gate:       "
           << (passes(lbAnnualized) ? "PASS (LB > Base and > Stress)" : "FAIL (LB ≤ Base or ≤ Stress)") << "\n";
      }

      MetaTradingHurdleCalculator::MetaTradingHurdleCalculator(const RiskParameters& riskParams)
        : mRiskParams(riskParams)
      {}

      Num MetaTradingHurdleCalculator::calculateRiskFreeHurdle() const
      {
        return mRiskParams.riskFreeRate + mRiskParams.riskPremium;
      }

      MetaCostHurdles MetaTradingHurdleCalculator::calculateHurdles(const Num& annualizedTrades,
                                                                    const Num& meanRoundTripCost) const
      {
        const Num base = calculateRiskFreeHurdle();
        return MetaCostHurdles(base, base + annualizedTrades * meanRoundTripCost, annualizedTrades,
                               meanRoundTripCost);
      }
    } // namespace meta
  } // namespace filtering
} // namespace palvalidator
