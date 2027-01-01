#pragma once

#include <utility>
#include <vector>

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      /**
       * @brief The level-0 meta-strategy's closed trades over one date range, net of the run's cost
       *        model, with the hurdles its gates would use there.
       *
       * Made by MetaStrategyAnalyzer::backTestLevelZero() for the holdout decision
       * (pal-validation-pipeline-assessment.md, section 3.1): once over the out-of-sample period
       * for the decision's power, once over the reserved period for the decision. Built once, then
       * only read.
       *
       * @param tradeLogReturns Each closed trade's log return, net of costs, in order.
       * @param tradesPerYear The backtester's estimated trades per year.
       * @param years The backtested period's length in years.
       * @param baseHurdle The risk-free rate plus the premium.
       * @param stressHurdle The base hurdle plus the trades' annualized costs once more.
       */
      class MetaLevelZeroTrades
      {
      public:
        /**
         * @brief Holds the trades and hurdles.
         * @param tradeLogReturns The trades' net log returns.
         * @param tradesPerYear Trades per year.
         * @param years The period in years.
         * @param baseHurdle The base hurdle.
         * @param stressHurdle The stress hurdle.
         */
        MetaLevelZeroTrades(std::vector<double> tradeLogReturns, double tradesPerYear, double years,
                            double baseHurdle, double stressHurdle)
          : mTradeLogReturns(std::move(tradeLogReturns)),
            mTradesPerYear(tradesPerYear),
            mYears(years),
            mBaseHurdle(baseHurdle),
            mStressHurdle(stressHurdle)
        {
        }

        /**
         * @brief Each closed trade's log return, net of costs.
         * @return The returns, in order.
         */
        const std::vector<double>& getTradeLogReturns() const { return mTradeLogReturns; }

        /**
         * @brief The estimated trades per year.
         * @return lambda.
         */
        double getTradesPerYear() const { return mTradesPerYear; }

        /**
         * @brief The backtested period's length.
         * @return Years.
         */
        double getYears() const { return mYears; }

        /**
         * @brief The risk-free rate plus the premium.
         * @return The base hurdle, a fraction.
         */
        double getBaseHurdle() const { return mBaseHurdle; }

        /**
         * @brief The base hurdle plus the annualized costs once more.
         * @return The stress hurdle, a fraction.
         */
        double getStressHurdle() const { return mStressHurdle; }

        /**
         * @brief The hurdle a return must beat to clear both (as MetaCostHurdles::getBindingHurdle).
         * @return max(base, stress).
         */
        double getBindingHurdle() const { return mStressHurdle > mBaseHurdle ? mStressHurdle : mBaseHurdle; }

      private:
        std::vector<double> mTradeLogReturns;
        double mTradesPerYear;
        double mYears;
        double mBaseHurdle;
        double mStressHurdle;
      };
    }
  }
}
