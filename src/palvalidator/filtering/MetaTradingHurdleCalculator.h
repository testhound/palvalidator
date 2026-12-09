#pragma once

#include <ostream>

#include "number.h"
#include "filtering/FilteringTypes.h"

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      using Num = num::DefaultNumber;

      /**
       * @brief The meta-strategy's two hurdles (DESIGN.md 9.7), with what they were built from.
       *
       * The meta-strategy's returns are net of the trade cost model. Its annualized lower bound
       * must exceed the base hurdle, the risk-free rate plus the premium, and the stress hurdle,
       * that plus the annualized cost of its trades once more: twice the model's costs in all.
       *
       * @param baseHurdle The risk-free rate plus the premium.
       * @param stressHurdle The base hurdle plus annualizedTrades × meanRoundTripCost.
       * @param annualizedTrades The meta-strategy's trades per year.
       * @param meanRoundTripCost The mean round-trip cost of its trades under the model.
       */
      class MetaCostHurdles
      {
      public:
        /**
         * @brief Holds the hurdles.
         * @param baseHurdle The risk-free rate plus the premium.
         * @param stressHurdle The base hurdle plus the annualized costs once more.
         * @param annualizedTrades Trades per year.
         * @param meanRoundTripCost The mean round-trip cost, a fraction.
         */
        MetaCostHurdles(const Num& baseHurdle, const Num& stressHurdle, const Num& annualizedTrades,
                        const Num& meanRoundTripCost)
          : mBaseHurdle(baseHurdle),
            mStressHurdle(stressHurdle),
            mAnnualizedTrades(annualizedTrades),
            mMeanRoundTripCost(meanRoundTripCost)
        {}

        /**
         * @brief The risk-free rate plus the premium.
         * @return The base hurdle, annualized.
         */
        const Num& getBaseHurdle() const { return mBaseHurdle; }

        /**
         * @brief The base hurdle plus the annualized cost of the trades once more.
         * @return The stress hurdle, annualized.
         */
        const Num& getStressHurdle() const { return mStressHurdle; }

        /**
         * @brief The trades per year the stress hurdle was built from.
         * @return λ.
         */
        const Num& getAnnualizedTrades() const { return mAnnualizedTrades; }

        /**
         * @brief The mean round-trip cost the stress hurdle was built from.
         * @return A fraction.
         */
        const Num& getMeanRoundTripCost() const { return mMeanRoundTripCost; }

        /**
         * @brief Whether a lower bound clears both hurdles.
         * @param lbAnnualized The annualized lower bound, net of costs.
         * @return lbAnnualized > base and > stress.
         */
        bool passes(const Num& lbAnnualized) const
        {
          return lbAnnualized > mBaseHurdle && lbAnnualized > mStressHurdle;
        }

        /**
         * @brief The single hurdle equivalent to passes(): a bound clears both hurdles exactly
         *        when it exceeds the larger one.
         * @return max(base, stress).
         */
        const Num& getBindingHurdle() const
        {
          return (mStressHurdle > mBaseHurdle) ? mStressHurdle : mBaseHurdle;
        }

        /**
         * @brief Logs the hurdles, the lower bound and the decision.
         * @param os The stream.
         * @param lbAnnualized The annualized lower bound, net of costs.
         * @param context A label: "Meta", "Slices".
         */
        void print(std::ostream& os, const Num& lbAnnualized, const char* context) const;

      private:
        Num mBaseHurdle;
        Num mStressHurdle;
        Num mAnnualizedTrades;
        Num mMeanRoundTripCost;
      };

      /**
       * @brief The meta-strategy's hurdles from the risk parameters and the trade costs
       *        (DESIGN.md 9.7).
       *
       * @param riskParams The risk-free rate and the risk premium.
       */
      class MetaTradingHurdleCalculator
      {
      public:
        /**
         * @brief Creates the calculator.
         * @param riskParams The risk-free rate and the risk premium.
         */
        explicit MetaTradingHurdleCalculator(const RiskParameters& riskParams);

        /**
         * @brief The risk-free rate plus the premium.
         * @return The base hurdle (0.08 with the defaults).
         */
        Num calculateRiskFreeHurdle() const;

        /**
         * @brief The base and stress hurdles for a meta-strategy.
         * @param annualizedTrades Its trades per year.
         * @param meanRoundTripCost The mean round-trip cost of its trades under the cost model.
         * @return Base: risk-free + premium. Stress: that + annualizedTrades × meanRoundTripCost.
         */
        MetaCostHurdles calculateHurdles(const Num& annualizedTrades, const Num& meanRoundTripCost) const;

        /**
         * @brief The risk-free rate.
         * @return A fraction.
         */
        const Num& getRiskFreeRate() const { return mRiskParams.riskFreeRate; }

        /**
         * @brief The risk premium.
         * @return A fraction.
         */
        const Num& getRiskPremium() const { return mRiskParams.riskPremium; }

      private:
        RiskParameters mRiskParams;
      };
    } // namespace meta
  } // namespace filtering
} // namespace palvalidator
