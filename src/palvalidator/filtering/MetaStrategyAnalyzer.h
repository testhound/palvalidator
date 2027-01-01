#pragma once

#include <vector>
#include <memory>
#include <iostream>
#include <optional>
#include "number.h"
#include "Security.h"
#include "DateRange.h"
#include "PalStrategy.h"
#include "PortfolioFilter.h"
#include "BackTester.h"
#include "TimeFrame.h"
#include "BacktesterStrategy.h"   // mkc_timeseries::StrategyOptions, defaultStrategyOptions
#include "filtering/FilteringTypes.h"
#include "filtering/MetaTradingHurdleCalculator.h"
#include "utils/ValidationTypes.h"
#include "filtering/BootstrapSeeding.h"
#include "filtering/ConfigSeeds.h"
#include "filtering/MetaSelectionOptimism.h"
#include "filtering/MetaVerdict.h"
#include "filtering/MetaLevelZeroTrades.h"

// Forward declarations for external types
namespace mkc_timeseries {
  template<typename Decimal> class BackTester;
  template<typename Decimal> class ClosedPositionHistory;
  template<typename Decimal> class Trade;
}

namespace palvalidator
{
  namespace filtering
  {
    using namespace mkc_timeseries;
    using Num = num::DefaultNumber;
    using ValidationMethod = palvalidator::utils::ValidationMethod;

    // Drawdown analysis results class
      class DrawdownResults {
      public:
          DrawdownResults(bool hasResults, const Num& pointEstimate, const Num& lowerBound,
                         const Num& upperBound, const std::string& errorMessage = "")
              : mHasResults(hasResults), mPointEstimate(pointEstimate), mLowerBound(lowerBound),
                mUpperBound(upperBound), mErrorMessage(errorMessage) {}
          
          // Default constructor for failed analysis
          DrawdownResults() : mHasResults(false), mPointEstimate(DecimalConstants<Num>::DecimalZero),
                             mLowerBound(DecimalConstants<Num>::DecimalZero),
                             mUpperBound(DecimalConstants<Num>::DecimalZero), mErrorMessage("No analysis performed") {}
          
          // Getters
          bool hasResults() const { return mHasResults; }
          const Num& getPointEstimate() const { return mPointEstimate; }
          const Num& getLowerBound() const { return mLowerBound; }
          const Num& getUpperBound() const { return mUpperBound; }
          const std::string& getErrorMessage() const { return mErrorMessage; }
          
      private:
          bool mHasResults;
          Num mPointEstimate;
          Num mLowerBound;
          Num mUpperBound;
          std::string mErrorMessage;
      };

    // Pyramiding analysis results class
      class PyramidResults
      {
      public:
	PyramidResults(unsigned int pyramidLevel, const std::string& description,
		       const Num& annualizedLowerBound, const Num& requiredReturn,
		       const meta::LevelVerdict& verdict, const Num& annualizedTrades, uint32_t numTrades,
		       std::shared_ptr<BackTester<Num>> backTester, const DrawdownResults& drawdownResults,
		       const Num& futureReturnsLowerBound,
		       int observedLosingStreak,
		       int losingStreakUpperBound)
	  : mPyramidLevel(pyramidLevel), mDescription(description),
	    mAnnualizedLowerBound(annualizedLowerBound), mRequiredReturn(requiredReturn),
	    mVerdict(verdict), mAnnualizedTrades(annualizedTrades), mNumTrades(numTrades),
	    mBackTester(backTester),
	    mDrawdownResults(drawdownResults),
	    mFutureReturnsLowerBound(futureReturnsLowerBound),
	    mObservedLosingStreak(observedLosingStreak),
	    mLosingStreakUpperBound(losingStreakUpperBound)
	{}
          
	// Getters
	unsigned int getPyramidLevel() const { return mPyramidLevel; }
	const std::string& getDescription() const { return mDescription; }
	const Num& getAnnualizedLowerBound() const { return mAnnualizedLowerBound; }
	const Num& getRequiredReturn() const { return mRequiredReturn; }
	/// Whether every gate of the level ran and passed (DESIGN.md 9.10).
	bool getPassed() const { return mVerdict.passed(); }
	/// The level's verdict: PASS, FAIL or INSUFFICIENT DATA, with the reason.
	const meta::LevelVerdict& getVerdict() const { return mVerdict; }
	const Num& getAnnualizedTrades() const { return mAnnualizedTrades; }
	uint32_t getNumTrades() const { return mNumTrades; }
	std::shared_ptr<BackTester<Num>> getBackTester() const { return mBackTester; }
	const DrawdownResults& getDrawdownResults() const { return mDrawdownResults; }
	const Num& getFutureReturnsLowerBound() const { return mFutureReturnsLowerBound; }
	int getObservedLosingStreak() const { return mObservedLosingStreak; }
	int getLosingStreakUpperBound() const { return mLosingStreakUpperBound; }
          
      private:
	unsigned int mPyramidLevel;
	std::string mDescription;
	Num mAnnualizedLowerBound;
	Num mRequiredReturn;
	meta::LevelVerdict mVerdict;
	Num mAnnualizedTrades;
	uint32_t mNumTrades;
	std::shared_ptr<BackTester<Num>> mBackTester;
	DrawdownResults mDrawdownResults;
	Num mFutureReturnsLowerBound;
	int mObservedLosingStreak{0};
	int mLosingStreakUpperBound{0};
      };

    /**
     * @brief Analyzer for meta-strategy performance using unified PalMetaStrategy approach
     *
     * This class implements meta-strategy analysis that:
     * - Combines multiple surviving strategies into a unified PalMetaStrategy
     * - Performs BCa bootstrap analysis on the unified strategy returns
     * - Calculates strategy-level cost hurdles and risk-adjusted returns
     * - Determines if the meta-strategy passes performance criteria
     */
    class MetaStrategyAnalyzer
    {
    public:
      /**
       * @brief Constructor with risk parameters and bootstrap configuration
       * @param riskParams Risk parameters including risk-free rate and premium
       * @param confidenceLevel Confidence level for BCa bootstrap analysis (e.g., 0.95)
       * @param numResamples Number of bootstrap resamples (e.g., 2000)
       * @param costModel The trade cost model every meta-strategy return is net of (DESIGN.md 9.7)
       * @param masterSeed Every bootstrap's random stream comes from this seed, the meta-strategy's
       *                   patterns and the place in the analysis (DESIGN.md 8.9)
       */
      MetaStrategyAnalyzer(const RiskParameters& riskParams,
			   const Num& confidenceLevel,
			   unsigned int numResamples,
			   std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel,
			   bool performTradeLevelBootstrapping = false,
			   std::uint64_t masterSeed = palvalidator::config::kDefaultCrnMasterSeed);

      /**
       * @brief Analyze meta-strategy performance using unified PalMetaStrategy approach
       *
       * CRITICAL CONTRACT: This method performs OUT-OF-SAMPLE validation ONLY.
       * The oosBacktestingDates parameter MUST represent a time period that occurs
       * AFTER the inSampleDates period. This is enforced at runtime to prevent
       * accidental use of in-sample data in the validation pipeline.
       *
       * @param survivingStrategies Vector of strategies that survived individual filtering
       * @param baseSecurity Security to test strategies against
       * @param oosBacktestingDates OUT-OF-SAMPLE date range for meta-strategy analysis
       *                            MUST occur after inSampleDates
       * @param timeFrame Time frame for analysis
       * @param outputStream Output stream for logging (typically a TeeStream)
       * @param validationMethod Validation method for reporting purposes
       * @param inSampleDates In-sample date range (for reference and regime mix baseline)
       * @param sameDayExits Whether same-day stop/limit exits are enabled
       * @param metaStrategyOptions Strategy options carrying the user's max-holding-period
       *                            configuration (long and short). These values are folded
       *                            into every PyramidConfiguration's StrategyOptions, so
       *                            every PalMetaStrategy constructed during the analysis
       *                            honors the user's asymmetric holding-period settings.
       *                            Defaults to mkc_timeseries::defaultStrategyOptions, which
       *                            preserves the legacy symmetric 8-bar configuration for
       *                            callers that don't explicitly pass a value.
       * @throws std::invalid_argument if oosBacktestingDates does not occur after inSampleDates
       */
      void analyzeMetaStrategy(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const DateRange& oosBacktestingDates,
          TimeFrame::Duration timeFrame,
          std::ostream& outputStream,
          ValidationMethod validationMethod,
          const DateRange& inSampleDates,
          bool sameDayExits = false,
          const StrategyOptions& metaStrategyOptions = defaultStrategyOptions,
          mkc_timeseries::SyntheticNullModel nullModel = mkc_timeseries::SyntheticNullModel::N1_MaxDestruction,
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& selectionCandidates = {});

      /**
       * @brief The selection-optimism figure of the last analysis (DESIGN.md 9.12): reported, not
       *        a gate; empty when level 0 was not analyzed.
       * @return The figure, or nothing.
       */
      const std::optional<meta::SelectionOptimism>& getSelectionOptimism() const
      {
        return mSelectionOptimism;
      }

      /**
       * @brief Whether the last analyzed meta-strategy passed: level 0's verdict (DESIGN.md 9.10)
       * @return True if pyramid level 0 passed every gate, false otherwise
       */
      bool didMetaStrategyPass() const
      {
        return mMetaStrategyPassed;
      }

      bool performTradeLevelBootstrapping() const
      {
	return mPerformTradeLevelBootstrapping;
      }
      
      /**
       * @brief Get the annualized lower bound of level 0 from the last meta-strategy analysis
       * @return Level 0's annualized geometric mean lower bound; zero when level 0 was not analyzed
       */
      const Num& getAnnualizedLowerBound() const
      {
        return mAnnualizedLowerBound;
      }

      /**
       * @brief Get level 0's required return (base hurdle) from the last meta-strategy analysis
       * @return Level 0's base hurdle; zero when level 0 was not analyzed
       */
      const Num& getRequiredReturn() const
      {
        return mRequiredReturn;
      }

      /**
       * @brief Backtests the level-0 meta-strategy over a date range, exactly as the level-0 gates
       *        do (no pyramiding, the user's holding periods, no position if both sides fire), for
       *        the holdout decision (pal-validation-pipeline-assessment.md, section 3.1).
       *
       * Runs no gate and changes nothing the analysis reported.
       * @param survivingStrategies The meta-strategy's strategies, in the order the analysis used.
       * @param baseSecurity The security.
       * @param dates The range to backtest.
       * @param timeFrame The bars' time frame.
       * @param metaStrategyOptions The options analyzeMetaStrategy() was given (holding periods).
       * @param sameDayExits Whether same-day stop and target exits are allowed.
       * @return The closed trades' log returns net of the cost model, the trade rate, the range's
       *         length in years and the hurdles for those trades.
       * @throws BackTesterException if the backtest fails (for example, an empty range).
       */
      meta::MetaLevelZeroTrades backTestLevelZero(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const DateRange& dates,
          TimeFrame::Duration timeFrame,
          const StrategyOptions& metaStrategyOptions,
          bool sameDayExits) const;

    private:
      void performBlockLengthSensitivity(const std::vector<Num>& metaReturns,
					 std::size_t calculatedL,
					 double annualizationFactor,
					 const meta::MetaCostHurdles& hurdles,
					 std::ostream& outputStream) const;

      // Computes the observed longest losing streak and its (1 - alpha) bootstrap upper bound
      // Writes a one-line summary to `os`. Returns {observed, upperBound}.
      std::pair<int,int>
      computeLosingStreakBound(const ClosedPositionHistory<Num>& cph,
			       std::ostream& os) const;
      /**
       * @brief Analyze meta-strategy using unified PalMetaStrategy approach
       * @param survivingStrategies Vector of strategies that survived individual filtering
       * @param baseSecurity Security to test strategies against
       * @param oosBacktestingDates OUT-OF-SAMPLE date range for backtesting
       * @param timeFrame Time frame for analysis
       * @param outputStream Output stream for logging
       * @param validationMethod Validation method for reporting purposes
       * @param inSampleDates In-sample date range for regime mix baseline
       * @param sameDayExits Whether same-day stop/limit exits are enabled
       * @param metaStrategyOptions Strategy options carrying max-holding-period configuration;
       *                            forwarded to createPyramidConfigurations so every per-level
       *                            PyramidConfiguration honors the user's settings.
       */
      void analyzeMetaStrategyUnified(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const DateRange& oosBacktestingDates,
          TimeFrame::Duration timeFrame,
          std::ostream& outputStream,
          ValidationMethod validationMethod,
          const DateRange& inSampleDates,
          bool sameDayExits = false,
          const StrategyOptions& metaStrategyOptions = defaultStrategyOptions,
          mkc_timeseries::SyntheticNullModel nullModel = mkc_timeseries::SyntheticNullModel::N1_MaxDestruction,
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& selectionCandidates = {});

    private:
      /**
       * @brief Each candidate's closed out-of-sample trades, net of the cost model.
       * @param candidates The candidates, in pattern order.
       * @param baseSecurity The security.
       * @param oosBacktestingDates The out-of-sample period.
       * @param timeFrame Bar duration.
       * @return The trades, each naming its candidate's position in candidates.
       */
      std::vector<meta::CandidateTrade> collectCandidateTrades(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& candidates,
          std::shared_ptr<Security<Num>> baseSecurity,
          const DateRange& oosBacktestingDates,
          TimeFrame::Duration timeFrame) const;

      /**
       * @brief The final selection stage's optimism for level 0 (DESIGN.md 9.12): reported, not a gate.
       * @param candidates The permutation survivors, in pattern order.
       * @param numAccepted How many the final stage accepted (each replicate selects as many).
       * @param levelZero Level 0's result (its bound, backtest and hurdles).
       * @param baseSecurity The security.
       * @param oosBacktestingDates The out-of-sample period.
       * @param timeFrame Bar duration.
       * @return The figure, or why there is none.
       */
      meta::SelectionOptimism estimateSelectionOptimism(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& candidates,
          std::size_t numAccepted,
          const PyramidResults& levelZero,
          std::shared_ptr<Security<Num>> baseSecurity,
          const DateRange& oosBacktestingDates,
          TimeFrame::Duration timeFrame) const;

      // Pyramiding configuration class
      class PyramidConfiguration {
      public:
          enum FilterType { NO_FILTER, ADAPTIVE_VOLATILITY_FILTER, BREAKEVEN_STOP };
          
          PyramidConfiguration(unsigned int level, const std::string& desc, const StrategyOptions& options, FilterType filterType = NO_FILTER)
              : mPyramidLevel(level), mDescription(desc), mStrategyOptions(options), mFilterType(filterType) {}
          
          unsigned int getPyramidLevel() const { return mPyramidLevel; }
          const std::string& getDescription() const { return mDescription; }
          const StrategyOptions& getStrategyOptions() const { return mStrategyOptions; }
          FilterType getFilterType() const { return mFilterType; }
          
      private:
          unsigned int mPyramidLevel;
          std::string mDescription;
          StrategyOptions mStrategyOptions;
          FilterType mFilterType;
      };

      /**
       * @brief The regime-mix gate's result: its outcome (PASS, FAIL or SKIP with the reason),
       *        the lowest annualized lower bound across mixes and the failing mixes.
       *
       * @param outcome The gate's outcome.
       * @param minAnnualizedLB The lowest annualized lower bound across the tested mixes.
       * @param failingMixes Names of the mixes that failed.
       */
      class RegimeMixResult
      {
      public:
        RegimeMixResult(meta::GateOutcome outcome, double minAnnualizedLB,
                        std::vector<std::string> failingMixes)
          : mOutcome(std::move(outcome)),
            mMinAnnualizedLB(minAnnualizedLB),
            mFailingMixes(std::move(failingMixes))
        {}

        /**
         * @brief The result of a gate that could not run.
         * @param reason Why.
         * @return A SKIP result.
         */
        static RegimeMixResult skipped(const std::string& reason)
        {
          return RegimeMixResult(meta::GateOutcome::skipped(kGateName, reason), 0.0, {});
        }

        /// The gate's name in the logs.
        static constexpr const char* kGateName = "RegimeMix";

        const meta::GateOutcome& getOutcome() const { return mOutcome; }
        double getMinAnnualizedLB() const { return mMinAnnualizedLB; }
        const std::vector<std::string>& getFailingMixes() const { return mFailingMixes; }

      private:
        meta::GateOutcome mOutcome;
        double mMinAnnualizedLB;
        std::vector<std::string> mFailingMixes;
      };

      // Bootstrap results struct (moved here for use by PyramidGateResults)
      struct BootstrapResults {
          Num lbGeoPeriod;
          Num lbMeanPeriod;
          Num lbGeoAnn;
          Num lbMeanAnn;
          size_t blockLength;
      };

      // Backtest result class for pyramid analysis
      class PyramidBacktestResult
      {
      public:
        PyramidBacktestResult(std::shared_ptr<BackTester<Num>> bt, std::vector<Num> returns)
          : mBacktester(std::move(bt)), mMetaReturns(std::move(returns))
        {}

        std::shared_ptr<BackTester<Num>> getBacktester() const { return mBacktester; }
        const std::vector<Num>& getMetaReturns() const { return mMetaReturns; }
        const ClosedPositionHistory<Num>& getClosedPositionHistory() const
        {
          return mBacktester->getClosedPositionHistory();
        }

      private:
        std::shared_ptr<BackTester<Num>> mBacktester;
        std::vector<Num> mMetaReturns;
      };

      // Validation gate results class
      class PyramidGateResults
      {
      public:
        PyramidGateResults(const meta::GateOutcome& regular, const meta::GateOutcome& multiSplit,
                          const meta::GateOutcome& metaSelection,
                          const BootstrapResults& bootResults, const meta::MetaCostHurdles& hurdles,
                          double backtestYears, std::size_t lMeta, const Num& metaAnnTrades,
                          const RegimeMixResult& regimeMixResult)
          : mRegimeMixResult(regimeMixResult),
            mVerdict(std::vector<meta::GateOutcome>{regular, multiSplit, metaSelection,
                                                    regimeMixResult.getOutcome()}),
            mBootstrapResults(bootResults),
            mHurdles(hurdles),
            mBacktestYears(backtestYears),
            mLMeta(lMeta),
            mMetaAnnualizedTrades(metaAnnTrades)
        {}

        /// The level's verdict from its four gates (a skipped gate is not a pass).
        const meta::LevelVerdict& getVerdict() const { return mVerdict; }
        bool allGatesPassed() const { return mVerdict.passed(); }
        
        // Key Data
        const BootstrapResults& getBootstrapResults() const { return mBootstrapResults; }
        const meta::MetaCostHurdles& getHurdles() const { return mHurdles; }
        const RegimeMixResult& getRegimeMixResult() const { return mRegimeMixResult; }
        /// Length of the level's back test in years; with a series' observation count it gives
        /// that series' annualization factor (DESIGN.md 9.9).
        double getBacktestYears() const { return mBacktestYears; }
        std::size_t getLMeta() const { return mLMeta; }
        const Num& getMetaAnnualizedTrades() const { return mMetaAnnualizedTrades; }

      private:
        RegimeMixResult mRegimeMixResult;
        meta::LevelVerdict mVerdict;

        BootstrapResults mBootstrapResults;
        meta::MetaCostHurdles mHurdles;
        double mBacktestYears;
        std::size_t mLMeta;
        Num mMetaAnnualizedTrades;
      };

      // Risk analysis results class
      class PyramidRiskResults
      {
      public:
        PyramidRiskResults(DrawdownResults ddResults, Num futureLB, int obsStreak, int ubStreak)
          : mDrawdownResults(std::move(ddResults)),
            mFutureReturnsLowerBoundPct(futureLB),
            mObservedLosingStreak(obsStreak),
            mLosingStreakUpperBound(ubStreak)
        {}

        const DrawdownResults& getDrawdownResults() const { return mDrawdownResults; }
        const Num& getFutureReturnsLowerBoundPct() const { return mFutureReturnsLowerBoundPct; }
        int getObservedLosingStreak() const { return mObservedLosingStreak; }
        int getLosingStreakUpperBound() const { return mLosingStreakUpperBound; }

      private:
        DrawdownResults mDrawdownResults;
        Num mFutureReturnsLowerBoundPct;
        int mObservedLosingStreak;
        int mLosingStreakUpperBound;
      };

      struct MultiSplitResult
      {
        bool                 applied;     // true if slices were created (K valid)
        bool                 pass;        // true if median slice LB > hurdle
        Num                  medianLB;    // annualized
        Num                  minLB;       // annualized
        std::vector<Num>     sliceLBs;    // annualized LBs per slice, size == K when applied
      };

      // Multi-split OOS gate: bootstrap per-slice LBs and compare median against hurdle.
      // Uses bootstrapReturnSlices(...) (already a member) and your existing hurdle calculator.
      MultiSplitResult runMultiSplitGate(const std::vector<Num>              &metaReturns,
					 std::size_t                          K,
					 std::size_t                          Lmeta,
					 double                               annualizationFactor,
					 const mkc_timeseries::Security<Num> *baseSecurity,
					 mkc_timeseries::TimeFrame::Duration  timeFrame,
					 const mkc_timeseries::BackTester<Num>* bt,
					 std::ostream                        &os) const;
      

      // Trade-Level Overload: Slice Bootstrapper
      std::vector<Num> bootstrapReturnSlices(
					     const std::vector<mkc_timeseries::Trade<Num>>& trades,
					     std::size_t K,
					     unsigned int numResamples,
					     double confidenceLevel,
					     double annualizationFactor) const;

      // Trade-Level Overload: Multi-Split Gate
      MultiSplitResult runMultiSplitGate(
					 const std::vector<mkc_timeseries::Trade<Num>>& tradeReturns,
					 std::size_t K,
					 double annualizationFactor,
					 const mkc_timeseries::Security<Num>* baseSecurity,
					 mkc_timeseries::TimeFrame::Duration timeFrame,
					 const mkc_timeseries::BackTester<Num>* bt,
					 std::ostream& os) const;

      // Helper methods for analyzeMetaStrategyUnified
      std::shared_ptr<PalMetaStrategy<Num>> createMetaStrategy(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          bool sameDayExits = false) const;

      std::shared_ptr<PalMetaStrategy<Num>> createMetaStrategy(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const StrategyOptions& strategyOptions,
          bool sameDayExits = false) const;
      
      std::shared_ptr<PalMetaStrategy<Num, AdaptiveVolatilityPortfolioFilter<Num, mkc_timeseries::SimonsHLCVolatilityPolicy>>>
      createMetaStrategyWithAdaptiveFilter(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const StrategyOptions& strategyOptions,
          bool sameDayExits = false) const;
      
      std::shared_ptr<BackTester<Num>> executeBacktesting(
          std::shared_ptr<PalMetaStrategy<Num>> metaStrategy,
          TimeFrame::Duration timeFrame,
          const DateRange& oosBacktestingDates) const;
      
      template<typename FilterType>
      std::shared_ptr<BackTester<Num>> executeBacktestingWithFilter(
          std::shared_ptr<PalMetaStrategy<Num, FilterType>> metaStrategy,
          TimeFrame::Duration timeFrame,
          const DateRange& oosBacktestingDates) const
      {
        return BackTesterFactory<Num>::backTestStrategy(metaStrategy, timeFrame, oosBacktestingDates);
      }
      
      void performExitBarTuning(
          const ClosedPositionHistory<Num>& closedPositionHistory,
          std::ostream& outputStream,
          std::ofstream& performanceFile) const;
      
      void writePerformanceReport(
          std::shared_ptr<BackTester<Num>> bt,
          const std::string& performanceFileName,
          std::ostream& outputStream) const;

      // Pyramiding-specific helper methods
      //
      // The metaStrategyOptions parameter carries the user's long/short max-holding-period
      // configuration. Each per-level PyramidConfiguration is constructed with a
      // StrategyOptions that combines the level-specific pyramiding settings (whether
      // pyramiding is enabled and how many additional positions are allowed) with these
      // holding-period values. Defaults to defaultStrategyOptions, which preserves
      // legacy symmetric 8-bar behavior.
      std::vector<PyramidConfiguration> createPyramidConfigurations(
          const StrategyOptions& metaStrategyOptions = defaultStrategyOptions) const;

      // Choose an initial number of slices K for multi-split OOS gating.
      // Policy:
      //  - minLen = max(20, Lmeta)
      //  - Kmax   = floor(n / minLen)
      //  - Ktarget = 4 if n >= 160 else 3
      //  - K = clamp(Ktarget, 2, min(4, Kmax))
      //
      // Note: runMultiSplitGate(...) will further reduce K if needed (or skip when infeasible).
      std::size_t chooseInitialSliceCount(std::size_t n, std::size_t Lmeta) const;

      std::vector<Num>
      bootstrapReturnSlices(const std::vector<Num>& returns,
			  std::size_t K,
			  std::size_t blockLength,
			  unsigned int numResamples,
			  double confidenceLevel,
			    double annualizationFactor) const;

			   // New helper methods for analyzeSinglePyramidLevel refactoring
			   PyramidBacktestResult runPyramidBacktest(
			       const PyramidConfiguration& config,
			       const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
			       std::shared_ptr<Security<Num>> baseSecurity,
			       const DateRange& oosBacktestingDates,
			       TimeFrame::Duration timeFrame,
			       std::ostream& outputStream,
			       bool sameDayExits = false) const;

			   PyramidGateResults runPyramidValidationGates(
			       const std::vector<Num>& metaReturns,
			       std::shared_ptr<BackTester<Num>> bt,
			       const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
			       std::shared_ptr<Security<Num>> baseSecurity,
			       const DateRange& oosBacktestingDates,
			       TimeFrame::Duration timeFrame,
			       std::ostream& outputStream,
			       const DateRange& inSampleDates) const;

			   PyramidRiskResults runPyramidRiskAnalysis(
			       const std::vector<Num>& metaReturns,
			       const ClosedPositionHistory<Num>& closedHistory,
			       std::size_t lMeta,
			       std::ostream& outputStream) const;

			   void logPyramidValidationResults(
			       const PyramidGateResults& gates,
			       const PyramidRiskResults& risk,
			       unsigned int pyramidLevel,
			       std::ostream& outputStream) const;

			   void logDrawdownAnalysis(
			       const DrawdownResults& drawdownResults,
			       uint32_t numTrades,
			       std::ostream& outputStream) const;
			 
			   PyramidResults analyzeSinglePyramidLevel(
			       const PyramidConfiguration& config,
			       const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
			       std::shared_ptr<Security<Num>> baseSecurity,
			       const DateRange& oosBacktestingDates,
			       TimeFrame::Duration timeFrame,
			       std::ostream& outputStream,
			const DateRange& inSampleDates,
			bool sameDayExits = false) const;
      
      /**
       * @brief The selection-aware bootstrap's annualized lower bound, or the reason it could not
       *        be computed. It depends on the survivors only, not on the pyramid level.
       *
       * @param lbAnnualized The annualized lower bound of the date-aligned meta series.
       * @param confidenceLevel The bootstrap's confidence level.
       * @param numResamples The outer resamples.
       * @param blockLength The block length used.
       */
      class SelectionAwareBound
      {
      public:
        SelectionAwareBound(const Num& lbAnnualized, double confidenceLevel, std::size_t numResamples,
                            std::size_t blockLength)
          : mLbAnnualized(lbAnnualized),
            mConfidenceLevel(confidenceLevel),
            mNumResamples(numResamples),
            mBlockLength(blockLength)
        {}

        /**
         * @brief A bound that could not be computed.
         * @param reason Why.
         * @return A skipped bound.
         */
        static SelectionAwareBound skipped(const std::string& reason)
        {
          return SelectionAwareBound(reason);
        }

        bool isSkipped() const { return !mSkipReason.empty(); }
        const std::string& getSkipReason() const { return mSkipReason; }
        const Num& getLowerBoundAnnualized() const { return mLbAnnualized; }
        double getConfidenceLevel() const { return mConfidenceLevel; }
        std::size_t getNumResamples() const { return mNumResamples; }
        std::size_t getBlockLength() const { return mBlockLength; }

      private:
        explicit SelectionAwareBound(std::string skipReason)
          : mLbAnnualized(DecimalConstants<Num>::DecimalZero),
            mConfidenceLevel(0.0),
            mNumResamples(0),
            mBlockLength(0),
            mSkipReason(std::move(skipReason))
        {}

        Num mLbAnnualized;
        double mConfidenceLevel;
        std::size_t mNumResamples;
        std::size_t mBlockLength;
        std::string mSkipReason;
      };

      /**
       * @brief Runs the selection-aware outer bootstrap that replays meta construction.
       * @return The bound, or a skipped bound when the survivors give no series.
       */
      SelectionAwareBound computeSelectionAwareBound(
         const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
         const mkc_timeseries::DateRange& oosBacktestingDates,
         mkc_timeseries::TimeFrame::Duration timeFrame,
         std::size_t Lmeta,
         double backtestYears,
         std::ostream& os) const;

      // The selection-aware gate: the bound (computed once per analysis) against this level's
      // hurdles. PASS if it clears both; SKIP without data.
      meta::GateOutcome runSelectionAwareMetaGate(
         const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
         std::shared_ptr<mkc_timeseries::Security<Num>> baseSecurity,
         const mkc_timeseries::DateRange& oosBacktestingDates,
         mkc_timeseries::TimeFrame::Duration timeFrame,
         std::size_t Lmeta,
         double backtestYears,                        // with the series length, the annualization factor
         const mkc_timeseries::BackTester<Num>* bt,  // for annualized trades in hurdle
         std::ostream& os
         ) const;

      /**
       * @brief Run regime mix stress testing on the meta-strategy's bars (bar-level mode; trade-level
       *        mode uses runTradeRegimeMixGate, DESIGN.md 9.11)
       * @param bt BackTester instance to get high-res returns with dates
       * @param baseSecurity Base security for regime labeling
       * @param oosBacktestingDates OUT-OF-SAMPLE date range for regime labeling
       * @param backtestYears Back-test length in years; the gate annualizes with its series'
       *        observations per year (closed position-bars / years, DESIGN.md 9.9)
       * @param hurdles The base and stress hurdles; each mix's bound must clear both
       * @param blockLength Block length L for bootstrap resampling
       * @param outputStream Output stream for logging
       * @param inSampleDates In-sample date range for LongRun baseline calculation
       * @return RegimeMixResult with PASS/FAIL/SKIP and details
       */
      RegimeMixResult runRegimeMixGate(
        const std::shared_ptr<BackTester<Num>>& bt,
        const std::shared_ptr<Security<Num>>& baseSecurity,
        const DateRange& oosBacktestingDates,
        double backtestYears,
        const meta::MetaCostHurdles& hurdles,
        std::size_t blockLength,
        std::ostream& outputStream,
        const DateRange& inSampleDates) const;

      /**
       * @brief The trade-level regime-mix gate (DESIGN.md 9.11), used in trade-level mode.
       *
       * Each closed trade is labeled with the volatility regime of its entry date. For each mix,
       * a BCa bootstrap draws trades within regimes in the mix's proportions (trades stay whole)
       * and bounds the geometric mean of the drawn trades' position-bars. A mix passes when its
       * annualized bound clears the base and the stress hurdle; the gate passes when at least
       * half the mixes do. If any regime the out-of-sample period visits has fewer than
       * meta::kMinTradesPerRegime trades, the gate is SKIP with the reason.
       *
       * Resampling trades independently assumes they are independent, which holds at level 0
       * (one position at a time) but not at pyramided levels.
       *
       * @param bt The level's backtester (its closed trades).
       * @param baseSecurity The security whose closes define the regimes.
       * @param oosBacktestingDates The out-of-sample period.
       * @param backtestYears Back-test length in years; the gate annualizes with the closed
       *        position-bars per year (DESIGN.md 9.9).
       * @param hurdles The base and stress hurdles.
       * @param outputStream Log.
       * @param inSampleDates In-sample period, for the LongRun mix.
       * @return RegimeMixResult with PASS, FAIL or SKIP and details.
       */
      RegimeMixResult runTradeRegimeMixGate(
        const std::shared_ptr<BackTester<Num>>& bt,
        const std::shared_ptr<Security<Num>>& baseSecurity,
        const DateRange& oosBacktestingDates,
        double backtestYears,
        const meta::MetaCostHurdles& hurdles,
        std::ostream& outputStream,
        const DateRange& inSampleDates) const;

      void writeComprehensivePerformanceReport(
          const std::vector<PyramidResults>& allResults,
          const std::string& performanceFileName,
          std::ostream& outputStream) const;
      
      void outputPyramidComparison(
          const std::vector<PyramidResults>& allResults,
	  std::shared_ptr<Security<Num>> baseSecurity,
          std::ostream& outputStream) const;
      
      /**
       * @brief Writes the meta-strategy's verdict, which is level 0's (DESIGN.md 9.10).
       * @param decisive The level-0 result, or nullptr when level 0 was not analyzed.
       * @param os The stream.
       * @param indent Prefix of each line.
       */
      void writeMetaVerdict(const PyramidResults* decisive, std::ostream& os, const char* indent) const;

      DrawdownResults performDrawdownAnalysisForPyramid(
          const std::vector<Num>& metaReturns,
          uint32_t numTrades,
          size_t blockLength) const;

      DrawdownResults performDrawdownAnalysisForPyramid(
          const std::vector<mkc_timeseries::Trade<Num>>& tradeReturns,
          uint32_t numTrades) const;

      /**
       * @brief Perform future returns bound analysis on closed position history
       * @param closedPositionHistory History of closed positions
       * @param outputStream Output stream for logging
       * @return Lower bound percentage for future returns (0 if analysis fails or insufficient data)
       */
      Num performFutureReturnsBoundAnalysis(
          const ClosedPositionHistory<Num>& closedPositionHistory,
          std::ostream& outputStream) const;

      // Helper methods for performStatisticalAnalysis
      void calculatePerPeriodEstimates(
          const std::vector<Num>& metaReturns,
          std::ostream& outputStream) const;
      
      double calculateAnnualizationFactor(
          TimeFrame::Duration timeFrame,
          std::shared_ptr<Security<Num>> baseSecurity) const;
      
      BootstrapResults performBootstrapAnalysis(
          const std::vector<Num>& metaReturns,
          double annualizationFactor,
          size_t blockLength,
          std::ostream& outputStream) const;

      BootstrapResults performBootstrapAnalysis(const std::vector<mkc_timeseries::Trade<Num>>& tradeReturns,
						double annualizationFactor,
						std::ostream& outputStream) const;
      
    private:
      palvalidator::filtering::meta::MetaTradingHurdleCalculator mHurdleCalculator; ///< Calculator for trading hurdles
      Num mConfidenceLevel;                      ///< Confidence level for BCa bootstrap
      unsigned int mNumResamples;                ///< Number of bootstrap resamples
      bool mMetaStrategyPassed;                  ///< Result of last meta-strategy analysis
      Num mAnnualizedLowerBound;                 ///< Last calculated annualized lower bound
      bool mPerformTradeLevelBootstrapping;
      std::uint64_t mMasterSeed;                 ///< Seed of every bootstrap stream (DESIGN.md 8.9)
      std::uint64_t mMetaIdentity = 0;           ///< The surviving patterns, order-independent; set per analysis
      /// The selection-aware bound, computed at the first level of an analysis and reused by the
      /// others (it depends on the survivors only); reset at the start of each analysis.
      mutable std::optional<SelectionAwareBound> mSelectionAwareBound;
      /// The selection-optimism figure of the last analysis (DESIGN.md 9.12).
      std::optional<meta::SelectionOptimism> mSelectionOptimism;

      /// The key of the random stream for one place in the analysis.
      palvalidator::seeding::Key metaSeedKey(std::uint64_t site) const
      {
        return palvalidator::seeding::Key(mMasterSeed)
          .with_tags({palvalidator::seeding::kMetaStrategyDomain, mMetaIdentity, site});
      }
      Num mRequiredReturn;                       ///< Last calculated required return
      std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> mCostModel;  ///< The costs every meta-strategy return is net of

      /// The base and stress hurdles of a meta-strategy backtest: its trades per year and the mean
      /// round-trip cost of its trades under mCostModel (DESIGN.md 9.7).
      meta::MetaCostHurdles costHurdles(const mkc_timeseries::BackTester<Num>& bt) const;

      // Fixed algorithmic budgets for drawdown BCa — intentionally decoupled from
      // mNumResamples because drawdown quantile CIs converge much faster than
      // return mean/geo-mean CIs. Using mNumResamples (25000) here creates a
      // cost of numResamples × nReps = O(25M–125M) inner drawdown computations.
      static constexpr unsigned int kDrawdownNumResamples = 1000;  ///< Outer BCa bootstrap replicates
      static constexpr int          kDrawdownNReps        = 1000; ///< Inner Monte-Carlo reps per resample
    };

  } // namespace filtering
} // namespace palvalidator
