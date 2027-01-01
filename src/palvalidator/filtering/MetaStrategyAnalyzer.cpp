#include "MetaStrategyAnalyzer.h"
#include <algorithm>
#include <limits>
#include <numeric>
#include <iomanip>
#include <map>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include "BackTester.h"
#include "Portfolio.h"
#include "DecimalConstants.h"
#include "BiasCorrectedBootstrap.h"
#include "BoundedDrawdowns.h"
#include "BoundFutureReturns.h"
#include "ParallelExecutors.h"
#include "StatUtils.h"
#include "utils/TimeUtils.h"
#include "reporting/PerformanceReporter.h"
#include "utils/OutputUtils.h"
#include "ExitPolicyJointAutoTuner.h"
#include "BacktesterStrategy.h"
#include "PalStrategy.h"
#include "TimeSeriesIndicators.h"
#include "MetaSelectionBootstrap.h"
#include "MetaLosingStreakBootstrapBound.h"
#include "Annualizer.h"
#include "StationaryMaskResamplers.h"
#include "filtering/RegimeMixUtils.h"
#include "filtering/RegimeMixStressRunner.h"
#include "RegimeMixStationaryResampler.h"
#include "BarAlignedSeries.h"
#include "RegimeLabeler.h"
#include "TradeResampling.h"
#include "filtering/PositionSizingCalculator.h"
#include "filtering/MetaVerdict.h"
#include "filtering/MetaGeoMean.h"
#include "filtering/TradeRegimeMix.h"
#include <fstream>
#include <boost/io/ios_state.hpp>

namespace
{
  /// Stated in the run log and the performance report for pyramid levels 1-3 (DESIGN.md 9.9).
  constexpr const char* kPyramidFullSizeNote =
    "Note: annualization assumes every pyramided position is full size (each open position is one full-capital observation per bar). Level 0, without pyramiding, needs no such assumption.";

  /// The same, for the comparison table across levels.
  constexpr const char* kPyramidSummaryNote =
    "Levels 1-3: annualization assumes every pyramided position is full size. Level 0 needs no such assumption.";

  /// Level 0 alone decides the meta-strategy (DESIGN.md 9.10).
  constexpr const char* kInformationOnlyNote =
    "Information only: level 0 alone decides the meta-strategy's verdict, recommendation and sizing.";

  /// A pyramid level needs at least this many closed trades for its gates to run.
  constexpr uint32_t kMinClosedTradesPerLevel = 2;

  /// The gates' names in the logs and verdict reasons.
  constexpr const char* kRegularGate    = "Regular";
  constexpr const char* kMultiSplitGate = "Multi-split";
  constexpr const char* kMetaSelGate    = "MetaSel";

  /// Appended to the heading of a level that does not decide the verdict.
  const char* informationOnlySuffix(unsigned int pyramidLevel)
  {
    return pyramidLevel == palvalidator::filtering::meta::kDecisivePyramidLevel ? "" : " [information only]";
  }

  /**
   * @brief Logs a level's RESULT line: PASSES, FAILS or INSUFFICIENT DATA, with the reason.
   * @param verdict The level's verdict.
   * @param pyramidLevel The level.
   * @param os The stream.
   */
  void writeLevelResult(const palvalidator::filtering::meta::LevelVerdict& verdict,
                        unsigned int pyramidLevel, std::ostream& os)
  {
    using palvalidator::filtering::meta::VerdictKind;
    os << "      RESULT: ";
    switch (verdict.getKind())
      {
      case VerdictKind::Passed:
        os << "✓ Pyramid Level " << pyramidLevel << " PASSES";
        break;
      case VerdictKind::Failed:
        os << "✗ Pyramid Level " << pyramidLevel << " FAILS";
        break;
      default:
        os << "✗ Pyramid Level " << pyramidLevel << " INSUFFICIENT DATA (not passed)";
        break;
      }
    os << informationOnlySuffix(pyramidLevel);
    if (!verdict.getReason().empty())
      os << " - " << verdict.getReason();
    os << "\n";
  }
}

namespace
{
  /**
   * @brief Logs a meta gate's observation-count annualization factor.
   * @param os Stream.
   * @param gate Gate name.
   * @param observations Observations in the gate's series.
   * @param what What one observation is.
   * @param years Back-test length in years.
   * @param factor The resulting factor.
   * @param calendarFactor The calendar bars per year, for the participation ratio; 0 omits it.
   */
  void logObservationFactor(std::ostream& os, const char* gate, std::size_t observations, const char* what,
                            double years, double factor, double calendarFactor)
  {
    os << "      [Meta] Annualization (" << gate << "): " << observations << " " << what
       << " over " << years << " years = " << factor << " per year";
    if (calendarFactor > 0.0)
      os << " (" << factor / calendarFactor << " x the calendar " << calendarFactor << ")";
    os << "\n";
  }
}

namespace palvalidator
{
  namespace filtering
  {
    static std::size_t kMinSliceLen = 20;
    using mkc_timeseries::Trade;

    namespace
    {
      /// The volatility window of the regime labels.
      constexpr std::size_t kRegimeVolWindow = 20;

      /// The share of mixes whose bound must clear the hurdle for the regime-mix gate to pass.
      constexpr double kRegimeMixPassFraction = 0.50;

      /**
       * @brief The volatility regime of each out-of-sample bar, or why there are none.
       *
       * Built by labelOosRegimes().
       *
       * @param dateToLabel The regime label of each labeled bar, by date.
       * @param barLabels The labels in bar order.
       */
      class OosRegimeLabels
      {
      public:
        OosRegimeLabels(std::map<boost::posix_time::ptime, int> dateToLabel, std::vector<int> barLabels)
          : mDateToLabel(std::move(dateToLabel)),
            mBarLabels(std::move(barLabels))
        {
        }

        /**
         * @brief No labels, and why.
         * @param reason The skip reason.
         * @return An object for which isSkipped() is true.
         */
        static OosRegimeLabels skipped(std::string reason)
        {
          return OosRegimeLabels(std::move(reason));
        }

        /// @brief Whether labeling was impossible. @return true when skipped.
        bool isSkipped() const { return !mSkipReason.empty(); }
        /// @brief Why labeling was impossible. @return The reason; empty when labeled.
        const std::string& getSkipReason() const { return mSkipReason; }
        /// @brief The labels by date. @return The map.
        const std::map<boost::posix_time::ptime, int>& getDateToLabel() const { return mDateToLabel; }
        /// @brief The labels in bar order. @return The labels.
        const std::vector<int>& getBarLabels() const { return mBarLabels; }

      private:
        explicit OosRegimeLabels(std::string reason)
          : mSkipReason(std::move(reason))
        {
        }

        std::map<boost::posix_time::ptime, int> mDateToLabel;
        std::vector<int> mBarLabels;
        std::string mSkipReason;
      };

      /**
       * @brief Labels the out-of-sample bars by volatility tercile (0 = low, 1 = mid, 2 = high).
       * @param baseSecurity The security whose closes define the regimes.
       * @param oosBacktestingDates The out-of-sample period.
       * @param outputStream Log.
       * @return The labels, or the reason they could not be computed.
       */
      OosRegimeLabels labelOosRegimes(const std::shared_ptr<Security<Num>>& baseSecurity,
                                      const DateRange& oosBacktestingDates,
                                      std::ostream& outputStream)
      {
        auto oosInstrumentTS = mkc_timeseries::FilterTimeSeries(*baseSecurity->getTimeSeries(), oosBacktestingDates);
        const auto& oosClose = oosInstrumentTS.CloseTimeSeries();

        const auto entries = oosClose.getEntriesCopy();
        if (entries.size() < 2)
          {
            outputStream << "      [Meta Regime Mix] Skipped (insufficient OOS close data)\n";
            return OosRegimeLabels::skipped("fewer than 2 out-of-sample closes");
          }

        std::vector<Num> oosCloseReturns;
        oosCloseReturns.reserve(entries.size() - 1);
        for (std::size_t i = 1; i < entries.size(); ++i)
          {
            const Num c0 = entries[i - 1].getValue();
            const Num c1 = entries[i].getValue();
            if (c0 == Num(0))
              {
                outputStream << "      [Meta Regime Mix] Skipped (zero close price encountered)\n";
                return OosRegimeLabels::skipped("zero close price");
              }
            oosCloseReturns.push_back((c1 - c0) / c0);
          }

        if (oosCloseReturns.size() < kRegimeVolWindow + 2)
          {
            outputStream << "      [Meta Regime Mix] Skipped (insufficient data for volatility window)\n";
            return OosRegimeLabels::skipped("too few closes for the volatility window");
          }

        palvalidator::analysis::VolTercileLabeler<Num> labeler(kRegimeVolWindow);
        std::vector<int> barLabels = labeler.computeLabels(oosCloseReturns);

        std::map<boost::posix_time::ptime, int> dateToLabel;
        for (std::size_t i = 1; i < entries.size() && (i - 1) < barLabels.size(); ++i)
          dateToLabel[entries[i].getDateTime()] = barLabels[i - 1];

        return OosRegimeLabels(std::move(dateToLabel), std::move(barLabels));
      }

      /**
       * @brief The regime mixes both regime-mix gates test: five fixed mixes and LongRun, the
       *        in-sample regime frequencies shrunk 25% toward equal and floored at 1%.
       * @param baseSecurity The security whose in-sample closes give LongRun.
       * @param inSampleDates The in-sample period.
       * @param outputStream Log.
       * @return The mixes (LongRun is left out when the in-sample period has no returns).
       */
      std::vector<palvalidator::analysis::RegimeMix>
      buildRegimeMixes(const std::shared_ptr<Security<Num>>& baseSecurity,
                       const DateRange& inSampleDates,
                       std::ostream& outputStream)
      {
        using palvalidator::analysis::RegimeMix;
        std::vector<RegimeMix> mixes;

        // Equal: neutral benchmark
        mixes.emplace_back("Equal(0.33,0.33,0.33)", std::vector<double>{1.0/3.0, 1.0/3.0, 1.0/3.0});
        // MidVolFav: overweight middle regime
        mixes.emplace_back("MidVolFav(0.25,0.50,0.25)", std::vector<double>{0.25, 0.50, 0.25});
        // LowVolFav: stronger tilt to low-vol
        mixes.emplace_back("LowVolFav(0.50,0.35,0.15)", std::vector<double>{0.50, 0.35, 0.15});
        // EvenMinusHV: evenly tilted away from HighVol
        mixes.emplace_back("EvenMinusHV(0.35,0.35,0.30)", std::vector<double>{0.35, 0.35, 0.30});
        // HighVolFav: stress test for crisis periods / regime shifts
        mixes.emplace_back("HighVolFav(0.20,0.30,0.50)", std::vector<double>{0.20, 0.30, 0.50});

        // LongRun: from in-sample data
        auto inSampleTS = mkc_timeseries::FilterTimeSeries(*baseSecurity->getTimeSeries(), inSampleDates);
        auto insampleROC = mkc_timeseries::RocSeries(inSampleTS.CloseTimeSeries(), /*period=*/1);
        auto baselineRoc = insampleROC.getTimeSeriesAsVector();

        if (!baselineRoc.empty())
          {
            auto clip_and_normalize = [](std::vector<double> w, double floor = 0.01) {
              for (auto& v : w)
                v = std::max(v, floor);
              double s = 0.0;
              for (double v : w)
                s += v;
              if (s <= 0.0)
                return std::vector<double>{1.0/3.0, 1.0/3.0, 1.0/3.0};
              for (auto& v : w)
                v /= s;
              return w;
            };

            std::vector<double> w = palvalidator::filtering::regime_mix_utils::computeLongRunMixWeights(
              baselineRoc, kRegimeVolWindow, /*shrinkToEqual=*/0.25);
            w = clip_and_normalize(std::move(w), /*floor=*/0.01);

            std::ostringstream name;
            name.setf(std::ios::fixed);
            name << std::setprecision(2);
            name << "LongRun(" << w[0] << "," << w[1] << "," << w[2] << ")";
            mixes.emplace_back(name.str(), w);

            outputStream << "      [Meta Regime Mix] LongRun weights (shrunk 25%, floored 1%): ("
                         << std::fixed << std::setprecision(2)
                         << w[0] << ", " << w[1] << ", " << w[2] << ")\n";
          }
        return mixes;
      }
    }

    /**
     * @brief Calculates the block length for stationary bootstrap, switching between
     * median hold period (for short series) and ACF-based method (for long series).
     * @param returns Vector of returns.
     * @param medianHold Median holding period in bars.
     * @param outputStream Stream for logging which method was used.
     * @param minSizeForACF Minimum number of returns to attempt ACF calculation.
     * @param maxACFLag Maximum lag to compute for ACF.
     * @param minACFL Minimum suggested block length from ACF.
     * @param maxACFL Maximum suggested block length from ACF.
     * @return Suggested block length L (>= 2).
     */
    static std::size_t calculateBlockLengthAdaptive(const std::vector<Num>& returns,
                                                unsigned int medianHold,
                                                std::ostream& outputStream,
                                                std::size_t minSizeForACF = 100,
                                                std::size_t maxACFLag = 20,
                                                unsigned int minACFL = 2,
                                                unsigned int maxACFL = 12)
    {
      if (returns.size() < minSizeForACF)
        {
          // --- Small-sample path: medianHold blending ---
          // Kept unchanged: suggestStationaryBlockLength does not know about
          // medianHold, so this custom blending logic must remain here.
          std::size_t n = returns.size();
          std::size_t L = 0;
          if (n < 50)
            {
              // Very short: trust the median hold
              L = std::max<std::size_t>(2, static_cast<std::size_t>(medianHold));
            }
          else
            {
              // Medium-length: heuristic n^(1/3)
              L = static_cast<std::size_t>(std::floor(std::pow(static_cast<double>(n), 1.0/3.0)));
              // Blend with median hold if that's materially higher
              L = std::max<std::size_t>(L, static_cast<std::size_t>(medianHold));
            }
          // Safety caps
          L = std::min(L, n / 2);
          L = std::max<std::size_t>(2, L);
          outputStream << "      (Using block length L=" << L
                       << " based on "
                       << (n < 50 ? "median hold period" : "n^(1/3) heuristic")
                       << ", n=" << n << " < " << minSizeForACF << ")\n";
          return L;
        }
      else
        {
          // --- ACF-based path (n >= minSizeForACF) ---
          // suggestStationaryBlockLength handles the log-return transformation,
          // both ACF computations (signed raw + absolute), and the dependence-
          // mass estimation internally.  returns[] contains decimal fractions
          // (0.015 = +1.5%), which is the format the function expects.
          // maxACFLag is capped to n-1 inside the function if necessary.
          try
            {
              const unsigned int L_acf =
                mkc_timeseries::StatUtils<Num>::suggestStationaryBlockLength(
                  returns, maxACFLag, minACFL, maxACFL);

              outputStream << "      (Using block length L=" << L_acf
                           << " based on ACF dependence-mass estimator"
                           << " [maxLag=" << maxACFLag << ", maxL=" << maxACFL
                           << "], n=" << returns.size() << " >= " << minSizeForACF << ")\n";
              return static_cast<std::size_t>(L_acf);
            }
          catch (const std::exception& e)
            {
              // Fallback to median holding period if ACF computation fails
              std::size_t L = std::max<std::size_t>(2, static_cast<std::size_t>(medianHold));
              L = std::min(L, returns.size() / 2);
              L = std::max<std::size_t>(2, L);
              outputStream << "      Warning: ACF block length calculation failed ('"
                           << e.what()
                           << "'). Falling back to L=" << L
                           << " based on median hold period.\n";
              return L;
            }
        }
    }

    MetaStrategyAnalyzer::MetaStrategyAnalyzer(const RiskParameters& riskParams,
					       const Num& confidenceLevel,
					       unsigned int numResamples,
					       std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel,
					       bool performTradeLevelBootstrapping,
					       std::uint64_t masterSeed)
      : mHurdleCalculator(riskParams),
	mConfidenceLevel(confidenceLevel),
	mNumResamples(numResamples),
	mMetaStrategyPassed(false),
	mPerformTradeLevelBootstrapping(performTradeLevelBootstrapping),
	mMasterSeed(masterSeed),
	mCostModel(std::move(costModel))
    {
      if (!mCostModel)
	throw std::invalid_argument("MetaStrategyAnalyzer: a trade cost model is required");
      // Note: mAnnualizedLowerBound and mRequiredReturn are not initialized here
      // They will be set when analyzeMetaStrategy() is called
    }

    meta::MetaCostHurdles MetaStrategyAnalyzer::costHurdles(const mkc_timeseries::BackTester<Num>& bt) const
    {
      return mHurdleCalculator.calculateHurdles(Num(bt.getEstimatedAnnualizedTrades()),
						bt.getClosedPositionHistory().getMeanRoundTripCost(*mCostModel));
    }

    meta::MetaLevelZeroTrades MetaStrategyAnalyzer::backTestLevelZero(
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
        std::shared_ptr<Security<Num>> baseSecurity,
        const DateRange& dates,
        TimeFrame::Duration timeFrame,
        const StrategyOptions& metaStrategyOptions,
        bool sameDayExits) const
    {
      // Level 0's configuration and backtest, as the analysis builds them.
      const auto configs = createPyramidConfigurations(metaStrategyOptions);
      const auto& levelZero = configs.front();
      if (levelZero.getPyramidLevel() != meta::kDecisivePyramidLevel)
        throw std::logic_error("backTestLevelZero: the first pyramid configuration is not level 0");
      std::ostringstream unused;
      const auto result = runPyramidBacktest(levelZero, survivingStrategies, baseSecurity, dates, timeFrame, unused,
                                             sameDayExits);
      const auto& bt = result.getBacktester();

      std::vector<double> tradeLogReturns;
      for (const auto& trade : bt->getClosedPositionHistory().getTradeLevelReturns(*mCostModel))
        {
          double logReturn = 0.0;
          for (const auto& r : trade.getDailyReturns())
            logReturn += std::log1p(num::to_double(r));
          tradeLogReturns.push_back(logReturn);
        }

      const auto hurdles = costHurdles(*bt);
      return meta::MetaLevelZeroTrades(std::move(tradeLogReturns), bt->getEstimatedAnnualizedTrades(),
                                       bt->getBacktestDurationYears(), num::to_double(hurdles.getBaseHurdle()),
                                       num::to_double(hurdles.getStressHurdle()));
    }

    /**
     * @brief Orchestrates the complete meta-strategy validation pipeline.
     *
     * Objective:
     * This is the public entry point. It serves as a wrapper that:
     * 1. Checks if there are any surviving strategies to analyze.
     * 2. Delegates the heavy lifting to `analyzeMetaStrategyUnified` to build
     * and stress-test the Unified PalMetaStrategy.
     *
     * Arguments:
     * survivingStrategies: List of individual strategies that passed initial filtering.
     * baseSecurity:        The underlying asset (e.g., SPY) used for backtesting context.
     * backtestingDates:    The specific date range (IS/OOS) to run the validation on.
     * timeFrame:           Bar duration (Daily, Intraday) for the backtest.
     * outputStream:        Where logs and results are printed.
     * validationMethod:    The type of statistical validation used (e.g., Romano-Wolf), for reporting.
     * inSampleDates:       Required for the Regime Mix "Long Run" baseline calculation.
     */
    void MetaStrategyAnalyzer::analyzeMetaStrategy(
						   const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
						   std::shared_ptr<Security<Num>> baseSecurity,
						   const DateRange& oosBacktestingDates,
						   TimeFrame::Duration timeFrame,
						   std::ostream& outputStream,
						   ValidationMethod validationMethod,
						   const DateRange& inSampleDates,
						   bool sameDayExits,
						   const StrategyOptions& metaStrategyOptions,
						   mkc_timeseries::SyntheticNullModel nullModel,
						   const std::vector<std::shared_ptr<PalStrategy<Num>>>& selectionCandidates)
    {
      // CRITICAL VALIDATION: Ensure oosBacktestingDates occur after inSampleDates
      // This is a fundamental requirement for proper out-of-sample validation
      if (oosBacktestingDates.getFirstDateTime() <= inSampleDates.getLastDateTime())
	{
	  std::ostringstream errorMsg;
	  errorMsg << "MetaStrategyAnalyzer::analyzeMetaStrategy - FATAL: OOS dates must occur AFTER in-sample dates.\n"
		   << "  In-Sample: " << inSampleDates.getFirstDateTime() << " to "
		   << inSampleDates.getLastDateTime() << "\n"
		   << "  Out-of-Sample: " << oosBacktestingDates.getFirstDateTime() << " to "
		   << oosBacktestingDates.getLastDateTime() << "\n"
		   << "  This validation ensures the meta-strategy analysis uses only out-of-sample data.";
	  throw std::invalid_argument(errorMsg.str());
	}

      if (survivingStrategies.empty())
	{
	  outputStream << "\n[Meta] No surviving strategies to aggregate.\n";
	  mMetaStrategyPassed = false;
	  return;
	}

      outputStream << "\n[Meta] Building unified PalMetaStrategy from "
		   << survivingStrategies.size() << " survivors...\n";

      if (performTradeLevelBootstrapping())
        outputStream << "Performing trade level bootstrapping\n";
      else
        outputStream << "Performing bar level bootstrapping\n";
 
      if (sameDayExits)
        outputStream << "Same day exits enabled\n";
      else
        outputStream << "Same day exits disabled\n";
 
      // Echo the holding-period configuration that will be applied to every
      // per-level meta-strategy. When long==short, this is the legacy symmetric
      // value and the message reads as a single number.
      if (metaStrategyOptions.isHoldingPeriodSymmetric())
	{
	  outputStream << "Meta max holding period: "
		       << metaStrategyOptions.getMaxHoldingPeriodLong()
		       << " bars (symmetric)\n";
	}
      else
	{
	  outputStream << "Meta max holding period: long="
		       << metaStrategyOptions.getMaxHoldingPeriodLong()
		       << " bars, short="
		       << metaStrategyOptions.getMaxHoldingPeriodShort()
		       << " bars (asymmetric)\n";
	}
 
      analyzeMetaStrategyUnified(survivingStrategies, baseSecurity, oosBacktestingDates,
				 timeFrame, outputStream, validationMethod,
				 inSampleDates, sameDayExits, metaStrategyOptions, nullModel, selectionCandidates);
    }


    /**
     * @brief Executes the Unified Meta-Strategy analysis across all pyramid levels.
     *
     * Objective:
     * This method runs the core experiment:
     * 1. Constructs multiple versions of the portfolio (Level 0 = No Pyramiding,
     * Level 1 = 1 Add-on, etc.).
     * 2. Runs a full backtest and validation suite (`analyzeSinglePyramidLevel`)
     * for each configuration.
     * 3. Generates comprehensive performance reports.
     * 4. Takes level 0's verdict as the meta-strategy's (DESIGN.md 9.10); levels 1-3 are
     * reported for information only and nothing ranks the levels.
     *
     * Arguments:
     * (Same as analyzeMetaStrategy)
     */
    void MetaStrategyAnalyzer::analyzeMetaStrategyUnified(
							  const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
							  std::shared_ptr<Security<Num>> baseSecurity,
							  const DateRange& oosBacktestingDates,
							  TimeFrame::Duration timeFrame,
							  std::ostream& outputStream,
							  ValidationMethod validationMethod,
							  const DateRange& inSampleDates,
							  bool sameDayExits,
							  const StrategyOptions& metaStrategyOptions,
							  mkc_timeseries::SyntheticNullModel nullModel,
							  const std::vector<std::shared_ptr<PalStrategy<Num>>>& selectionCandidates)
    {
      mMetaStrategyPassed   = false;
      mAnnualizedLowerBound = DecimalConstants<Num>::DecimalZero;
      mRequiredReturn       = DecimalConstants<Num>::DecimalZero;
      mSelectionAwareBound.reset();   // computed once per analysis, at the first level
      mSelectionOptimism.reset();

      if (survivingStrategies.empty())
	{
	  outputStream << "\n[Meta] No surviving strategies to aggregate.\n";
	  return;
	}

      // The bootstraps' random streams are keyed on the set of patterns, not their order
      // (DESIGN.md 8.9).
      {
	std::vector<std::uint64_t> patternHashes;
	patternHashes.reserve(survivingStrategies.size());
	for (const auto& strategy : survivingStrategies)
	  patternHashes.push_back(static_cast<std::uint64_t>(strategy->deterministicHashCode()));
	mMetaIdentity = palvalidator::seeding::setIdentity(std::move(patternHashes));
      }

      outputStream << "[Meta] Returns are net of the trade cost model: " << mCostModel->describe() << "\n";
 
      try
	{
	  // 1) Create all pyramid configurations (parameterized by the user's
	  //    holding-period settings) and collect results. When metaStrategyOptions
	  //    is the default, this produces the legacy symmetric 8-bar configurations.
	  std::vector<PyramidConfiguration> pyramidConfigs =
            createPyramidConfigurations(metaStrategyOptions);
	  std::vector<PyramidResults> allResults;
	  allResults.reserve(pyramidConfigs.size());
 
	  for (const auto& config : pyramidConfigs)
	    {
	      auto result = analyzeSinglePyramidLevel(
						      config,
						      survivingStrategies,
						      baseSecurity,
						      oosBacktestingDates,
						      timeFrame,
						      outputStream,
						      inSampleDates,
						      sameDayExits);
	      allResults.push_back(std::move(result));
	    }

	  // The final selection stage's optimism, reported next to level 0's bound (DESIGN.md 9.12)
	  if (const PyramidResults* levelZero = meta::findDecisiveLevel(allResults))
	    {
	      mSelectionOptimism = estimateSelectionOptimism(selectionCandidates, survivingStrategies.size(),
							     *levelZero, baseSecurity, oosBacktestingDates, timeFrame);
	      outputStream << "\n";
	      meta::writeSelectionOptimism(*mSelectionOptimism, outputStream, "      [Meta] ");
	    }
 
	  // 2) Persist reports (unchanged)
	  const std::string performanceFileName =
            palvalidator::utils::createUnifiedMetaStrategyPerformanceFileName(
									      baseSecurity->getSymbol(), validationMethod, sameDayExits, nullModel);
 
	  writeComprehensivePerformanceReport(allResults, performanceFileName, outputStream);
	  outputPyramidComparison(allResults, baseSecurity, outputStream);
 
	  // 3) Level 0 alone decides (DESIGN.md 9.10); levels 1-3 are information only.
	  const PyramidResults* decisive = meta::findDecisiveLevel(allResults);
	  if (decisive == nullptr)
	    return;

	  mMetaStrategyPassed   = decisive->getPassed();
	  mAnnualizedLowerBound = decisive->getAnnualizedLowerBound();
	  mRequiredReturn       = decisive->getRequiredReturn();
	}
      catch (const std::exception& e)
	{
	  outputStream << "[Meta] Error in unified meta-strategy backtesting: " << e.what() << "\n";
	  mMetaStrategyPassed = false;
	}
    }

    std::vector<meta::CandidateTrade> MetaStrategyAnalyzer::collectCandidateTrades(
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& candidates,
        std::shared_ptr<Security<Num>> baseSecurity,
        const DateRange& oosBacktestingDates,
        TimeFrame::Duration timeFrame) const
    {
      std::vector<std::vector<meta::CandidateTrade>> perCandidate(candidates.size());
      concurrency::ThreadPoolExecutor<> executor;
      std::vector<std::future<void>> pending;
      pending.reserve(candidates.size());
      for (std::size_t c = 0; c < candidates.size(); ++c)
	{
	  pending.push_back(executor.submit([&, c]() {
	    // Backtested alone over the out-of-sample period, as the filtering stage does
	    auto portfolio = std::make_shared<Portfolio<Num>>(candidates[c]->getStrategyName() + " Portfolio");
	    portfolio->addSecurity(baseSecurity);
	    auto cloned = candidates[c]->clone2(portfolio);
	    auto bt = mkc_timeseries::BackTesterFactory<Num>::backTestStrategy(cloned, timeFrame, oosBacktestingDates);
	    const auto& history = bt->getClosedPositionHistory();
	    const auto trades = history.getTradeLevelReturns(*mCostModel);
	    std::size_t i = 0;
	    for (auto it = history.beginTradingPositions(); it != history.endTradingPositions() && i < trades.size();
		 ++it, ++i)
	      {
		double sumLog = 0.0;
		for (const auto& r : trades[i].getDailyReturns())
		  sumLog += std::log1p(num::to_double(r));
		perCandidate[c].emplace_back(c, it->second->isLongPosition(),
					     static_cast<long>(it->second->getEntryDateTime().date().day_number()),
					     static_cast<long>(it->second->getExitDateTime().date().day_number()),
					     sumLog);
	      }
	  }));
	}
      for (auto& f : pending)
	f.get();

      std::vector<meta::CandidateTrade> all;
      for (auto& v : perCandidate)
	all.insert(all.end(), v.begin(), v.end());
      return all;
    }

    meta::SelectionOptimism MetaStrategyAnalyzer::estimateSelectionOptimism(
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& candidates,
        std::size_t numAccepted,
        const PyramidResults& levelZero,
        std::shared_ptr<Security<Num>> baseSecurity,
        const DateRange& oosBacktestingDates,
        TimeFrame::Duration timeFrame) const
    {
      if (candidates.empty())
	return meta::SelectionOptimism::skipped("no permutation survivors supplied");
      if (numAccepted == 0 || numAccepted > candidates.size())
	return meta::SelectionOptimism::skipped("accepted count outside the candidates");
      if (!levelZero.getBackTester())
	return meta::SelectionOptimism::skipped("level 0 has no backtest");

      const double years = levelZero.getBackTester()->getBacktestDurationYears();
      if (!(years > 0.0))
	return meta::SelectionOptimism::skipped("level 0 has no back-test length");

      const auto trades = collectCandidateTrades(candidates, baseSecurity, oosBacktestingDates, timeFrame);
      const meta::SelectionOptimismEstimator<palvalidator::seeding::Engine> estimator(
	meta::kOptimismReplicates, meta::kOptimismBlockMonths);
      auto rng = palvalidator::seeding::makeEngine(metaSeedKey(palvalidator::seeding::MetaSite::SELECTION_OPTIMISM));
      auto distribution = estimator.estimate(trades, candidates.size(), numAccepted,
					     oosBacktestingDates.getFirstDateTime().date(),
					     oosBacktestingDates.getLastDateTime().date(), years, rng);

      const double hurdle = costHurdles(*levelZero.getBackTester()).getBindingHurdle().getAsDouble();
      return meta::SelectionOptimism(std::move(distribution), candidates.size(), trades.size(), numAccepted,
				     meta::kOptimismBlockMonths,
				     levelZero.getAnnualizedLowerBound().getAsDouble(), hurdle);
    }

    /**
     * @brief Factory method to build a standard PalMetaStrategy.
     *
     * Objective:
     * Combines multiple individual `PalStrategy` instances into a single
     * `PalMetaStrategy` container.
     *
     * Configuration:
     * - Sets the portfolio name to "Unified Meta Strategy".
     * - Configures `setSkipIfBothSidesFire(true)` to prevent simultaneous Long/Short
     * conflicts (neutralizing exposure rather than doubling it).
     *
     * Arguments:
     * survivingStrategies: The components to add to the portfolio.
     * baseSecurity:        The asset these strategies trade.
     *
     * Returns:
     * A shared pointer to the fully configured meta-strategy.
     */
    std::shared_ptr<PalMetaStrategy<Num>>
    MetaStrategyAnalyzer::createMetaStrategy(
    	     const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    	     std::shared_ptr<Security<Num>> baseSecurity,
    	     bool sameDayExits) const
    {
      // Create PalMetaStrategy
      auto metaPortfolio = std::make_shared<Portfolio<Num>>("Meta Portfolio");
      metaPortfolio->addSecurity(baseSecurity);
      
      auto metaStrategy = std::make_shared<PalMetaStrategy<Num>>(
          "Unified Meta Strategy", metaPortfolio, defaultStrategyOptions, sameDayExits);

      // Add all patterns from surviving strategies
      for (const auto& strategy : survivingStrategies)
        {
          auto pattern = strategy->getPalPattern();
          metaStrategy->addPricePattern(pattern);
        }

      // Don't take a position if both long and short signals fire
      metaStrategy->setSkipIfBothSidesFire(true);

      return metaStrategy;
    }

    /**
     * @brief Factory method to build a PalMetaStrategy with custom execution options.
     *
     * Objective:
     * Similar to the standard factory, but allows injecting `StrategyOptions`.
     * This is primarily used to configure **Pyramiding** (e.g., allowing
     * multiple positions in the same direction).
     *
     * Arguments:
     * survivingStrategies: The components.
     * baseSecurity:        The asset.
     * strategyOptions:     Configuration object containing pyramiding limits
     * (e.g., `maxOpenPositions`).
     */
    std::shared_ptr<PalMetaStrategy<Num>>
    MetaStrategyAnalyzer::createMetaStrategy(
          const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
          std::shared_ptr<Security<Num>> baseSecurity,
          const StrategyOptions& strategyOptions,
          bool sameDayExits) const
    {
      // Create PalMetaStrategy with custom StrategyOptions
      auto metaPortfolio = std::make_shared<Portfolio<Num>>("Meta Portfolio");
      metaPortfolio->addSecurity(baseSecurity);
      
      auto metaStrategy = std::make_shared<PalMetaStrategy<Num>>(
          "Unified Meta Strategy", metaPortfolio, strategyOptions, sameDayExits);

      // Add all patterns from surviving strategies
      for (const auto& strategy : survivingStrategies)
        {
          auto pattern = strategy->getPalPattern();
          metaStrategy->addPricePattern(pattern);
        }

      // Don't take a position if both long and short signals fire
      metaStrategy->setSkipIfBothSidesFire(true);

      return metaStrategy;
    }

    /**
     * @brief Factory method for a Volatility-Filtered Meta-Strategy.
     *
     * Objective:
     * Creates a `PalMetaStrategy` wrapped with an `AdaptiveVolatilityPortfolioFilter`.
     * This is used specifically for Pyramid Level 4 ("Volatility Filter"), which
     * dynamically reduces exposure when market volatility (Simons HLC) exceeds
     * historical norms.
     *
     * Arguments:
     * survivingStrategies: The components.
     * baseSecurity:        The asset.
     * strategyOptions:     Execution options.
     *
     * Returns:
     * A shared pointer to the filtered strategy instance.
     */
    std::shared_ptr<PalMetaStrategy<Num, AdaptiveVolatilityPortfolioFilter<Num, mkc_timeseries::SimonsHLCVolatilityPolicy>>>
    MetaStrategyAnalyzer::createMetaStrategyWithAdaptiveFilter(
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
        std::shared_ptr<Security<Num>> baseSecurity,
        const StrategyOptions& strategyOptions,
        bool sameDayExits) const
    {
      // Create PalMetaStrategy with AdaptiveVolatilityPortfolioFilter
      auto metaPortfolio = std::make_shared<Portfolio<Num>>("Meta Portfolio with Adaptive Filter");
      metaPortfolio->addSecurity(baseSecurity);
      
      auto metaStrategy = std::make_shared<PalMetaStrategy<Num, AdaptiveVolatilityPortfolioFilter<Num, mkc_timeseries::SimonsHLCVolatilityPolicy>>>(
          "Unified Meta Strategy with Adaptive Filter", metaPortfolio, strategyOptions, sameDayExits);

      // Add all patterns from surviving strategies
      for (const auto& strategy : survivingStrategies)
        {
          auto pattern = strategy->getPalPattern();
          metaStrategy->addPricePattern(pattern);
        }

      return metaStrategy;
    }

    /**
     * @brief Defines the set of portfolio configurations to test.
     *
     * Objective:
     * Acts as the "Experiment Design" generator. It creates a list of scenarios
     * to stress-test the portfolio's scalability:
     * - Level 0: Base case (1 position max).
     * - Level 1: 2 positions max (1 add-on).
     * - Level 2: 3 positions max (2 add-ons).
     * - Level 3: 4 positions max (3 add-ons).
     *
     * (Optional #ifdefs exist for Volatility Filters and Breakeven Stops).
     *
     * Returns:
     * A vector of `PyramidConfiguration` objects, each defining a specific
     * backtest scenario.
     */
    std::vector<MetaStrategyAnalyzer::PyramidConfiguration>
    MetaStrategyAnalyzer::createPyramidConfigurations(
						      const StrategyOptions& metaStrategyOptions) const
    {
      std::vector<PyramidConfiguration> configs;
 
      // Extract the user's long/short max-holding-period values once. When
      // metaStrategyOptions is the default (or any symmetric explicit value),
      // these are equal and the resulting StrategyOptions are byte-for-byte
      // equivalent to the legacy symmetric construction StrategyOptions(false, 0, 8).
      const unsigned int longHold  = metaStrategyOptions.getMaxHoldingPeriodLong();
      const unsigned int shortHold = metaStrategyOptions.getMaxHoldingPeriodShort();
 
      // Pyramid Level 0: No pyramiding (current behavior)
      configs.emplace_back(0, "No Pyramiding",
			   StrategyOptions(false, 0, longHold, shortHold));
 
      // Pyramid Level 1: 1 additional position
      configs.emplace_back(1, "1 Additional Position",
			   StrategyOptions(true, 1, longHold, shortHold));
 
      // Pyramid Level 2: 2 additional positions
      configs.emplace_back(2, "2 Additional Positions",
			   StrategyOptions(true, 2, longHold, shortHold));
 
      // Pyramid Level 3: 3 additional positions
      configs.emplace_back(3, "3 Additional Positions",
			   StrategyOptions(true, 3, longHold, shortHold));
 
#ifdef ADDITIONAL_METASTRATEGIES
      // Pyramid Level 4: Adaptive Volatility Filter (no pyramiding)
      configs.emplace_back(4, "Volatility Filter",
			   StrategyOptions(false, 0, longHold, shortHold),
			   PyramidConfiguration::ADAPTIVE_VOLATILITY_FILTER);
 
      // Pyramid Level 5: Breakeven Stop (no pyramiding)
      configs.emplace_back(5, "Breakeven Stop",
			   StrategyOptions(false, 0, longHold, shortHold),
			   PyramidConfiguration::BREAKEVEN_STOP);
#endif
 
      return configs;
    }

    /**
     * @brief Executes the Selection-Aware Bootstrap (Gate #3).
     *
     * Objective:
     * Corrects for the "Lucky Survivor" bias. Since the components were pre-selected
     * based on performance, a standard bootstrap is biased upwards.
     * This method:
     * 1. Reconstructs the exact "meta-strategy construction process" inside
     * the bootstrap loop.
     * 2. Resamples component returns *before* aggregation.
     * 3. Verifies if the portfolio's edge persists even after accounting for
     * selection bias.
     *
     * Arguments:
     * survivingStrategies: The pool of components to resample.
     * backtestingDates:    Simulation window.
     * Lmeta:               Block length derived from the portfolio's serial dependence.
     * backtestYears:      Back-test length in years; the factor is the series' bars per year (DESIGN.md 9.9).
     * bt:                  Backtester (used for trade frequency stats).
     *
     * Returns:
     * PASS if the bias-corrected lower bound clears the level's base and stress hurdles,
     * SKIP when the survivors give no series.
     *
     * The survivors' series does not depend on the pyramid level, so the bound is computed once
     * per analysis, at the first level that reaches this gate (level 0), and reused; only the
     * hurdles, which depend on the level's trades, differ between levels.
     */
    meta::GateOutcome MetaStrategyAnalyzer::runSelectionAwareMetaGate(
    			 const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    			 std::shared_ptr<mkc_timeseries::Security<Num>> /* baseSecurity */,
    			 const mkc_timeseries::DateRange& oosBacktestingDates,
    			 mkc_timeseries::TimeFrame::Duration timeFrame,
    			 std::size_t Lmeta,
    			 double backtestYears,
    			 const mkc_timeseries::BackTester<Num>* bt,
    			 std::ostream& os
    			 ) const
    {
      if (!mSelectionAwareBound)
	{
	  mSelectionAwareBound = computeSelectionAwareBound(survivingStrategies, oosBacktestingDates,
							    timeFrame, Lmeta, backtestYears, os);
	}
      else
	{
	  os << "      [MetaSel] The survivors' series does not depend on the pyramid level: "
	     << "reusing the bound computed at the first level";
	  if (!mSelectionAwareBound->isSkipped())
	    os << " (L~" << mSelectionAwareBound->getBlockLength() << ")";
	  os << "\n";
	}

      const SelectionAwareBound& bound = *mSelectionAwareBound;
      if (bound.isSkipped())
	{
	  os << "      [MetaSel] Skipped (" << bound.getSkipReason() << ")\n";
	  return meta::GateOutcome::skipped(kMetaSelGate, bound.getSkipReason());
	}

      // Hurdles (DESIGN.md 9.7) of this level and logging
      const auto H = costHurdles(*bt);
      const bool pass = H.passes(bound.getLowerBoundAnnualized());

      os << "      [MetaSel] Selection-aware bootstrap (date-aligned): "
	 << "Ann GM LB=" << (100.0 * num::to_double(bound.getLowerBoundAnnualized())) << "% "
	 << (pass ? "(PASS)" : "(FAIL)")
	 << " vs Base=" << (100.0 * num::to_double(H.getBaseHurdle())) << "%, "
	 << "Stress=" << (100.0 * num::to_double(H.getStressHurdle())) << "% "
	 << "@ CL=" << (100.0 * bound.getConfidenceLevel()) << "%, B=" << bound.getNumResamples()
	 << ", L~" << bound.getBlockLength() << "\n";

      return meta::GateOutcome::passOrFail(kMetaSelGate, pass);
    }

    MetaStrategyAnalyzer::SelectionAwareBound MetaStrategyAnalyzer::computeSelectionAwareBound(
    			 const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    			 const mkc_timeseries::DateRange& oosBacktestingDates,
    			 mkc_timeseries::TimeFrame::Duration timeFrame,
    			 std::size_t Lmeta,
    			 double backtestYears,
    			 std::ostream& os) const
    {
      using NumT   = Num;
      using Rng    = randutils::mt19937_rng;
      using PTime  = boost::posix_time::ptime;

      // ─────────────────────────────────────────────────────────────────────────────
      // 1) Gather (ptime, return) per-strategy and build the UNION timestamp index
      // ─────────────────────────────────────────────────────────────────────────────
      std::vector<std::vector<std::pair<PTime, NumT>>> series_with_dates;
      series_with_dates.reserve(survivingStrategies.size());

      std::map<PTime, std::size_t> union_index;               // ordered union → column index
      for (const auto& strat : survivingStrategies)
 {
   auto cloned = strat->cloneForBackTesting();
   auto single = mkc_timeseries::BackTesterFactory<NumT>::backTestStrategy(
    						  cloned, timeFrame, oosBacktestingDates);

	  auto ts = single->getAllHighResNetReturnsWithDates(cloned.get(), *mCostModel); // net of costs
	  if (ts.size() >= 2)
	    {
	      for (const auto& pr : ts) union_index.emplace(pr.first, 0U);
	      series_with_dates.emplace_back(std::move(ts));
	    }
	}

      if (series_with_dates.empty())
	{
	  return SelectionAwareBound::skipped("no component series available");
	}

      // Stamp contiguous indices 0..T-1 onto the union map
      {
	std::size_t col = 0;
	for (auto& kv : union_index) kv.second = col++;
      }
      const std::size_t T = union_index.size();

      // ─────────────────────────────────────────────────────────────────────────────
      // 2) Encode presence via parallel indicator rows; build dense (2*C)×T matrix
      //    Row 0..C-1   : values aligned to union (0 if missing at that bar)
      //    Row C..2C-1  : indicators (1 if present, else 0) aligned to union
      // ─────────────────────────────────────────────────────────────────────────────
      const std::size_t C = series_with_dates.size();
      std::vector<std::vector<NumT>> componentMatrix;
      componentMatrix.resize(2 * C, std::vector<NumT>(T, mkc_timeseries::DecimalConstants<NumT>::DecimalZero));

      for (std::size_t s = 0; s < C; ++s)
	{
	  auto& valuesRow = componentMatrix[s];
	  auto& indicRow  = componentMatrix[C + s];

	  for (const auto& [pt, r] : series_with_dates[s])
	    {
	      const auto it = union_index.find(pt);
	      if (it == union_index.end()) continue;
	      const std::size_t j = it->second;
	      valuesRow[j] = r;
	      indicRow [j] = mkc_timeseries::DecimalConstants<NumT>::DecimalOne; // 1 = present
	    }
	}

      // Safety: if union had < 2 bars after pruning, skip (can happen with pathological inputs)
      if (T < 2)
	{
	  return SelectionAwareBound::skipped("fewer than 2 dated bars");
	}

      // ─────────────────────────────────────────────────────────────────────────────
      // 3) Configure selection-aware bootstrap (generic CL = 0.95) and builder
      // ─────────────────────────────────────────────────────────────────────────────
      const std::size_t outerB = 2000;
      const double cl          = mConfidenceLevel.getAsDouble(); // keep 0.95 for this gate
      const std::size_t Lmean  = Lmeta;
      // Its series is the date-aligned average of the components: one observation per bar on
      // which at least one component is in the market.
      const double ppy         = mkc_timeseries::computeObservationAnnualizationFactor(T, backtestYears);
      logObservationFactor(os, "MetaSel", T, "date-aligned bars in the market", backtestYears, ppy, 0.0);

      palvalidator::analysis::MetaSelectionBootstrap<NumT, Rng> msb(outerB, cl, Lmean, ppy, meta::kMetaWinsorize);

      // Builder: for each bar t, average only components that are present at t:
      // meta[t] = sum_k values[k][t] / sum_k indicators[k][t], with k over 0..C-1.
      auto builder_date_aligned =
	[C](const std::vector<std::vector<NumT>>& mats) -> std::vector<NumT>
	{
	  if (mats.empty()) return {};
	  const std::size_t Tloc = mats[0].size();
	  if (Tloc < 2 || mats.size() < 2 * C) return {};

	  std::vector<NumT> meta;
	  meta.resize(Tloc, mkc_timeseries::DecimalConstants<NumT>::DecimalZero);

	  for (std::size_t t = 0; t < Tloc; ++t)
	    {
	      NumT num = mkc_timeseries::DecimalConstants<NumT>::DecimalZero;
	      NumT den = mkc_timeseries::DecimalConstants<NumT>::DecimalZero;

	      for (std::size_t k = 0; k < C; ++k)
		{
		  const NumT w = mats[C + k][t];  // indicator (0 or 1)
		  if (w != mkc_timeseries::DecimalConstants<NumT>::DecimalZero)
		    {
		      num += mats[k][t];            // value already zero when missing
		      den += w;                     // count present components
		    }
		}

	      meta[t] = (den != mkc_timeseries::DecimalConstants<NumT>::DecimalZero)
		? (num / den)
		: mkc_timeseries::DecimalConstants<NumT>::DecimalZero;
	    }
	  return meta;
	};

      Rng rng = palvalidator::seeding::makeEngine(metaSeedKey(palvalidator::seeding::MetaSite::SELECTION));
      auto msbRes = msb.run(componentMatrix, builder_date_aligned, rng); // <— Matrix is std::vector<std::vector<Num>>

      return SelectionAwareBound(msbRes.lbAnnualized, msbRes.cl, msbRes.B, Lmean);
    }

    
    /**
     * @brief Executes the Regime Mix Stress Test (Gate #5).
     *
     * Objective:
     * Ensures the portfolio is "All-Weather" and robust to volatility changes.
     * It tests the portfolio against specific market regimes:
     *
     * 1. **Data Alignment:** Maps irregular portfolio returns to the daily
     * volatility regime of the base asset (Low, Mid, High).
     *
     * 2. **Mix Stress:** Resamples returns weighted by regime scenarios
     * (e.g., "Low Volatility Favored", "High Volatility Favored").
     *
     * 3. **Gating:** Fails the portfolio if it cannot maintain a positive
     * expectancy in ANY reasonable market regime.
     *
     * Arguments:
     * bt:                  Backtester (source of high-res portfolio returns).
     * baseSecurity:        Source of volatility data (Close prices).
     * backtestYears:      Back-test length; the factor is the closed position-bars per year (DESIGN.md 9.9).
     * hurdles:             The base and stress hurdles; every mix must clear both (DESIGN.md 9.10).
     * inSampleDates:       Used to compute the asset's "Long Run" baseline regime mix.
     *
     * Returns:
     * A `RegimeMixResult` containing pass/fail status and a list of any failing mixes.
     */
   MetaStrategyAnalyzer::RegimeMixResult
    MetaStrategyAnalyzer::runRegimeMixGate(
        const std::shared_ptr<BackTester<Num>>& bt,
        const std::shared_ptr<Security<Num>>& baseSecurity,
        const DateRange& oosBacktestingDates,
        double backtestYears,
        const meta::MetaCostHurdles& hurdles,
        std::size_t blockLength,
        std::ostream& outputStream,
        const DateRange& inSampleDates) const
    {
      // Like the other gates, a mix's bound must clear the base and the stress hurdle, i.e. the
      // larger of the two (DESIGN.md 9.10).
      const Num& requiredReturn = hurdles.getBindingHurdle();
      /**
       * @brief The "All-Weather" Robustness Validator.
       *
       * @section summary Executive Summary
       * This stage transforms validation from a simple "performance check" into a robustness proof.
       * It acts as an "All-Weather" stress test: instead of asking "How does this strategy perform
       * on average?" (standard bootstrap), it asks "How does this strategy perform if the future
       * market environment is structurally different from the past?"
       *
       * It is arguably the most rigorous filter in the pipeline because it destroys "lucky timing"
       * bias. A strategy cannot hide poor performance in High Volatility periods simply because
       * those periods were rare in the backtest history.
       *
       * @section technical Technical Implementation
       * The logic relies on Regime-Conditional Resampling:
       *
       * 1. Dynamic Labeling (VolTercileLabeler):
       *    Defines regimes using Relative Volatility (top 33% of the asset's own history)
       *    rather than arbitrary thresholds (e.g., VIX > 20). This makes the test robust across
       *    different asset classes.
       *
       * 2. Sparse-to-Dense Alignment (BarAlignedSeries):
       *    Maps continuous market regimes to sparse, irregular trade timestamps. This ensures
       *    that a trade executed on a Tuesday is strictly evaluated against Tuesday's specific
       *    volatility regime.
       *    NOTE: When an exact timestamp match is not found, the prior bar's regime label is
       *    used as a fallback. A counter tracks and logs the fallback rate; a rate exceeding
       *    10% triggers a warning indicating a potential timestamp alignment issue.
       *
       * 3. Weighted Bootstrapping (RegimeMixStressRunner):
       *    Creates synthetic equity curves by forcing the bootstrapper to pick trades from
       *    specific regimes based on probability weights (e.g., forcing 30% of trades to
       *    come from the "High Vol" bucket).
       *
       * @section mixes Tested Scenarios
       * The stage evaluates six distinct market textures:
       * - Equal (0.33, 0.33, 0.33):        Removes historical frequency bias.
       * - MidVolFav (0.25, 0.50, 0.25):    Simulates a mean-reverting, grinding market.
       * - LowVolFav (0.50, 0.35, 0.15):    Simulates a calm, bull-market environment.
       * - EvenMinusHV (0.35, 0.35, 0.30):  A balanced view capping extreme volatility exposure.
       * - HighVolFav (0.20, 0.30, 0.50):   Stress test for crisis periods / regime shifts.
       * - LongRun:                          Uses the actual historical distribution as a baseline
       *                                     reality check (shrunk 25% toward equal, floored 1%).
       *
       * @section median Median Calculation
       * The median annualized lower bound across mixes uses the correct two-element average
       * for even mix counts, preventing a systematic upward bias when the number of mixes
       * is even.
       *
       * @section value Strategic Value
       * - Detects "Hidden Beta": Exposes strategies that hold implicit "Short Volatility"
       *   positions by failing them in Equal or High Vol weighted mixes.
       * - Validates Portfolio Effect: Proves that diversification is structural, allowing
       *   the portfolio to pass all regimes even if individual components are specialists.
       * - Prevents Curve Fitting: Makes it mathematically difficult to overfit a strategy
       *   to work in three different volatility regimes simultaneously unless the edge is genuine.
       */

      using palvalidator::analysis::RegimeMix;
      using palvalidator::analysis::RegimeMixConfig;
      using palvalidator::analysis::RegimeMixStressRunner;
      using palvalidator::filtering::regime_mix_utils::adaptMixesToPresentRegimes;

      // This gate formats numbers (fixed, 2 decimals); give the caller its stream back unchanged.
      const boost::io::ios_all_saver streamStateGuard(outputStream);

      outputStream << "\n      [Meta Regime Mix] Starting regime mix stress testing...\n";

      // Step A: Data Preparation & Alignment
      // Get meta-strategy returns with dates from the closed position history
      const auto& closedHistory = bt->getClosedPositionHistory();
      auto metaReturnsWithDates = closedHistory.getHighResBarReturnsWithDates(*mCostModel);
      
      if (metaReturnsWithDates.size() < 2)
      {
        outputStream << "      [Meta Regime Mix] Skipped (insufficient returns with dates)\n";
        return RegimeMixResult::skipped("fewer than 2 dated returns");
      }

      // Extract just the returns for the regime mix runners
      std::vector<Num> metaReturns;
      metaReturns.reserve(metaReturnsWithDates.size());
      for (const auto& [date, ret] : metaReturnsWithDates)
      {
        metaReturns.push_back(ret);
      }

      // Its series is the closed position-bars with dates (DESIGN.md 9.9).
      const double annualizationFactor =
        mkc_timeseries::computeObservationAnnualizationFactor(metaReturnsWithDates.size(), backtestYears);
      logObservationFactor(outputStream, "RegimeMix", metaReturnsWithDates.size(), "position-bars in closed trades",
                           backtestYears, annualizationFactor, 0.0);

      // Label the OOS bars by volatility terciles
      const OosRegimeLabels oosLabels = labelOosRegimes(baseSecurity, oosBacktestingDates, outputStream);
      if (oosLabels.isSkipped())
      {
        return RegimeMixResult::skipped(oosLabels.getSkipReason());
      }
      const auto& dateToLabel = oosLabels.getDateToLabel();

      // Align meta-strategy returns to regime labels.
      // Track exact vs fallback matches to detect timestamp alignment issues.
      std::vector<int> metaLabels;
      metaLabels.reserve(metaReturnsWithDates.size());

      std::size_t exactMatches    = 0;
      std::size_t fallbackMatches = 0;
      std::size_t defaultMatches  = 0;

      for (const auto& [date, ret] : metaReturnsWithDates)
      {
        auto it = dateToLabel.find(date);
        if (it != dateToLabel.end())
        {
          metaLabels.push_back(it->second);
          ++exactMatches;
        }
        else
        {
          // Exact match not found — use the closest prior bar's regime label.
          // This handles cases where meta returns might be on different timestamps
          // (e.g., intraday trades aligned to daily regime labels).
          auto lower = dateToLabel.lower_bound(date);
          if (lower != dateToLabel.begin())
          {
            --lower;
            metaLabels.push_back(lower->second);
          }
          else if (!dateToLabel.empty())
          {
            metaLabels.push_back(dateToLabel.begin()->second);
          }
          else
          {
            metaLabels.push_back(1); // Default to mid volatility
            ++defaultMatches;
            continue;
          }
          ++fallbackMatches;
        }
      }

      // Log alignment quality and warn if fallback rate is high
      outputStream << "      [Meta Regime Mix] Label alignment: "
                   << exactMatches    << " exact, "
                   << fallbackMatches << " fallback (prior bar), "
                   << defaultMatches  << " default (mid-vol)\n";

      const double fallbackRate =
        static_cast<double>(fallbackMatches + defaultMatches) /
        static_cast<double>(metaReturnsWithDates.size());

      if (fallbackRate > 0.10)
      {
        outputStream << "      [Meta Regime Mix] WARNING: "
                     << static_cast<int>(fallbackRate * 100)
                     << "% of trades used fallback regime label — "
                     << "verify timestamp alignment between trades and price series.\n";
      }

      if (metaLabels.size() != metaReturns.size())
      {
        outputStream << "      [Meta Regime Mix] Skipped (label/return size mismatch: "
                     << metaLabels.size() << " vs " << metaReturns.size() << ")\n";
        return RegimeMixResult::skipped("label/return size mismatch");
      }

      // Step B: Define the Mixes
      std::vector<RegimeMix> mixes = buildRegimeMixes(baseSecurity, inSampleDates, outputStream);

      // Step C: Adapt mixes to present regimes
      std::vector<int> compactLabels;
      std::vector<RegimeMix> adaptedMixes;

      if (!adaptMixesToPresentRegimes(metaLabels, mixes, compactLabels, adaptedMixes, outputStream))
      {
        return RegimeMixResult::skipped("fewer than 2 volatility regimes present");
      }

      // Step D: Execute the runners
      const double mixPassFrac = kRegimeMixPassFraction;
      const std::size_t minBarsPerRegime = static_cast<std::size_t>(std::max<std::size_t>(2, blockLength + 5));
      RegimeMixConfig cfg(adaptedMixes, mixPassFrac, minBarsPerRegime);

      using NumT = Num;
      using Rng  = randutils::mt19937_rng;

      using RunnerStationary =
        RegimeMixStressRunner<NumT, Rng, palvalidator::resampling::RegimeMixStationaryResampler>;

      using RunnerFixed =
        RegimeMixStressRunner<NumT, Rng, palvalidator::resampling::RegimeMixBlockResampler>;

      palvalidator::filtering::ValidationPolicy policy(requiredReturn);

      RunnerStationary runnerStat(cfg, blockLength, mNumResamples,
                                   mConfidenceLevel.getAsDouble(),
                                   annualizationFactor, policy,
                                   metaSeedKey(palvalidator::seeding::MetaSite::REGIME_MIX_STATIONARY),
                                   meta::kMetaWinsorize);

      auto resStat = runnerStat.run(metaReturns, compactLabels, outputStream);

      RunnerFixed runnerFixed(cfg, blockLength, mNumResamples,
                              mConfidenceLevel.getAsDouble(),
                              annualizationFactor, policy,
                              metaSeedKey(palvalidator::seeding::MetaSite::REGIME_MIX_FIXED),
                              meta::kMetaWinsorize);

      auto resFixed = runnerFixed.run(metaReturns, compactLabels, outputStream);

      // Step E: Gating Logic
      const bool passStat  = resStat.overallPass();
      const bool passFixed = resFixed.overallPass();

      // Compute median of stationary annualized LBs across mixes (bps above hurdle).
      // Uses the correct two-element average for even mix counts to avoid the
      // upper-bias that arises from integer division when size() is even.
      auto stationaryMedianOverHurdle_bps = [&]() -> double
      {
        const auto& perMix = resStat.perMix();
        if (perMix.empty()) return -1e9;

        std::vector<NumT> lbs;
        lbs.reserve(perMix.size());
        for (const auto& d : perMix) lbs.push_back(d.annualizedLowerBound());
        const NumT medianLB = meta::medianOf(lbs);

        const double lb        = num::to_double(medianLB);
        const double hurdleDec = requiredReturn.getAsDouble();
        return 10000.0 * (lb - hurdleDec);
      }();

      const double margin_bps = 50.0; // 50 bps forgiveness threshold
      const bool strongStatPass = passStat && (stationaryMedianOverHurdle_bps >= margin_bps);

      const bool regimeMixPass = (passStat && passFixed) || (passStat && !passFixed && strongStatPass);

      // Collect failing mixes and find minimum LB
      std::vector<std::string> failingMixes;
      double minAnnualizedLB = std::numeric_limits<double>::max();

      for (const auto& mx : resStat.perMix())
      {
        const double lb = num::to_double(mx.annualizedLowerBound());
        minAnnualizedLB = std::min(minAnnualizedLB, lb);
        if (!mx.pass())
        {
          failingMixes.push_back(mx.mixName());
        }
      }

      outputStream << "      [Meta Regime Mix] Hurdle = max(Base, Stress) = "
                   << (100.0 * requiredReturn.getAsDouble()) << "%\n";
      outputStream << "      [Meta Regime Mix] Gate=AND (+forgiveness "
                   << margin_bps << "bps): stationary=" << (passStat ? "PASS" : "FAIL")
                   << " fixed-L=" << (passFixed ? "PASS" : "FAIL")
                   << " | stationary median over hurdle = " << stationaryMedianOverHurdle_bps << " bps\n";

      if (!regimeMixPass)
      {
        outputStream << "      [Meta Regime Mix] ✗ FAIL (AND gate).";
        if (passStat && !passFixed && !strongStatPass) outputStream << " Reason: fixed-L veto.";
        if (!passStat && passFixed)                    outputStream << " Reason: stationary veto.";
        if (!passStat && !passFixed)                   outputStream << " Reason: both failed.";
        outputStream << "\n";

        if (!failingMixes.empty())
        {
          outputStream << "      Failing mixes (stationary): ";
          for (std::size_t i = 0; i < failingMixes.size(); ++i)
            outputStream << (i ? ", " : "") << failingMixes[i];
          outputStream << "\n";
        }
      }
      else
      {
        outputStream << "      [Meta Regime Mix] ✓ PASS\n";
      }

      return RegimeMixResult(meta::GateOutcome::passOrFail(RegimeMixResult::kGateName, regimeMixPass),
                             minAnnualizedLB, failingMixes);
    }


    MetaStrategyAnalyzer::RegimeMixResult
    MetaStrategyAnalyzer::runTradeRegimeMixGate(
        const std::shared_ptr<BackTester<Num>>& bt,
        const std::shared_ptr<Security<Num>>& baseSecurity,
        const DateRange& oosBacktestingDates,
        double backtestYears,
        const meta::MetaCostHurdles& hurdles,
        std::ostream& outputStream,
        const DateRange& inSampleDates) const
    {
      using palvalidator::analysis::RegimeMix;
      using palvalidator::filtering::regime_mix_utils::adaptMixesToPresentRegimes;
      namespace seeding = palvalidator::seeding;

      // This gate formats numbers (fixed, 2 decimals); give the caller its stream back unchanged.
      const boost::io::ios_all_saver streamStateGuard(outputStream);

      outputStream << "\n      [Meta Regime Mix] Trade-level regime mix: trades labeled by their entry date's regime,"
                   << " resampled within regimes\n";

      // Step A: the closed trades and their entry dates, both in entry order
      const auto& closedHistory = bt->getClosedPositionHistory();
      const std::vector<Trade<Num>> trades = closedHistory.getTradeLevelReturns(*mCostModel);
      std::vector<boost::posix_time::ptime> entryDates;
      entryDates.reserve(trades.size());
      for (auto it = closedHistory.beginTradingPositions(); it != closedHistory.endTradingPositions(); ++it)
        entryDates.push_back(it->second->getEntryDateTime());

      if (trades.size() < 2 || entryDates.size() != trades.size())
        {
          outputStream << "      [Meta Regime Mix] Skipped (fewer than 2 closed trades)\n";
          return RegimeMixResult::skipped("fewer than 2 closed trades");
        }

      const std::size_t nObs = mkc_timeseries::countTradeObservations(trades);
      const double annualizationFactor = mkc_timeseries::computeObservationAnnualizationFactor(nObs, backtestYears);
      logObservationFactor(outputStream, "RegimeMix", nObs, "position-bars in closed trades",
                           backtestYears, annualizationFactor, 0.0);

      // Step B: regime labels of the period's bars and of the trades
      const OosRegimeLabels oosLabels = labelOosRegimes(baseSecurity, oosBacktestingDates, outputStream);
      if (oosLabels.isSkipped())
        return RegimeMixResult::skipped(oosLabels.getSkipReason());

      const meta::TradeRegimeLabels tradeLabels =
        meta::labelTradesByEntryDate(oosLabels.getDateToLabel(), entryDates);
      outputStream << "      [Meta Regime Mix] Trade labels from entry dates: " << tradeLabels.getExactMatches()
                   << " exact, " << tradeLabels.getFallbackMatches() << " fallback (prior bar)\n";

      std::size_t tradesPerRegime[3] = {0, 0, 0};
      for (int label : tradeLabels.getLabels())
        if (label >= 0 && label < 3)
          ++tradesPerRegime[label];
      outputStream << "      [Meta Regime Mix] Trades per regime (low/mid/high): " << tradesPerRegime[0] << " / "
                   << tradesPerRegime[1] << " / " << tradesPerRegime[2] << "\n";

      // A thin regime is not dropped: that would remove the stress the mixes put on it.
      const auto thin = meta::findThinRegime(tradeLabels.getLabels(), oosLabels.getBarLabels(),
                                             meta::kMinTradesPerRegime);
      if (thin)
        {
          outputStream << "      [Meta Regime Mix] Skipped (" << *thin << ")\n";
          return RegimeMixResult::skipped(*thin);
        }

      // Step C: the mixes, over the regimes present
      const std::vector<RegimeMix> mixes = buildRegimeMixes(baseSecurity, inSampleDates, outputStream);
      std::vector<int> compactLabels;
      std::vector<RegimeMix> adaptedMixes;
      if (!adaptMixesToPresentRegimes(tradeLabels.getLabels(), mixes, compactLabels, adaptedMixes, outputStream))
        return RegimeMixResult::skipped("fewer than 2 volatility regimes present");

      // Step D: one BCa bootstrap per mix over the trades' log-growth bars
      std::vector<Trade<Num>> logTrades;
      logTrades.reserve(trades.size());
      for (const auto& trade : trades)
        logTrades.emplace_back(mkc_timeseries::StatUtils<Num>::makeLogGrowthSeries(
          trade.getDailyReturns(), mkc_timeseries::StatUtils<Num>::DefaultRuinEps));

      using SamplerT = meta::TradeRegimeResampler<Trade<Num>, seeding::Engine>;
      using TradeBCA = mkc_timeseries::BCaBootStrap<Num, SamplerT, seeding::Engine, seeding::Provider,
                                                    Trade<Num>, concurrency::ThreadPoolExecutor<>>;

      const Num& requiredReturn = hurdles.getBindingHurdle();
      std::vector<Num> lbs;
      std::vector<std::string> failingMixes;
      double minAnnualizedLB = std::numeric_limits<double>::max();
      std::size_t passCount = 0;

      for (std::size_t m = 0; m < adaptedMixes.size(); ++m)
        {
          SamplerT sampler(compactLabels, adaptedMixes[m].weights());
          auto statGeo = meta::makeMetaLogBarsGeoMeanStat<Num>();
          const seeding::Provider provider(metaSeedKey(seeding::MetaSite::REGIME_MIX_TRADE)
                                             .with_tag(static_cast<std::uint64_t>(m)));
          TradeBCA bca(logTrades, mNumResamples, mConfidenceLevel.getAsDouble(), statGeo, sampler, provider);
          mkc_timeseries::BCaAnnualizer<Num> annualizer(bca, annualizationFactor);
          const Num lb = annualizer.getAnnualizedLowerBound();

          const bool pass = hurdles.passes(lb);
          if (pass)
            ++passCount;
          else
            failingMixes.push_back(adaptedMixes[m].name());
          lbs.push_back(lb);
          minAnnualizedLB = std::min(minAnnualizedLB, num::to_double(lb));

          outputStream << "      [RegimeMix] " << adaptedMixes[m].name() << " → Ann GM LB = "
                       << (lb * DecimalConstants<Num>::DecimalOneHundred) << "% "
                       << (pass ? "(PASS)" : "(FAIL)") << "\n";
        }

      // Step E: at least half the mixes must clear the higher of the two hurdles
      const double passFraction = adaptedMixes.empty()
        ? 0.0 : static_cast<double>(passCount) / static_cast<double>(adaptedMixes.size());
      const bool regimeMixPass = passFraction >= kRegimeMixPassFraction;
      const double medianOverHurdle_bps =
        10000.0 * (num::to_double(meta::medianOf(lbs)) - requiredReturn.getAsDouble());

      outputStream << "      [Meta Regime Mix] Hurdle = max(Base, Stress) = "
                   << (100.0 * requiredReturn.getAsDouble()) << "%\n";
      outputStream << "      [Meta Regime Mix] Trade-level: regime-mix pass fraction = " << (100.0 * passFraction)
                   << "% (needs " << (100.0 * kRegimeMixPassFraction) << "%) | median over hurdle = "
                   << medianOverHurdle_bps << " bps\n";

      if (regimeMixPass)
        {
          outputStream << "      [Meta Regime Mix] ✓ PASS\n";
        }
      else
        {
          outputStream << "      [Meta Regime Mix] ✗ FAIL. Failing mixes: ";
          for (std::size_t i = 0; i < failingMixes.size(); ++i)
            outputStream << (i ? ", " : "") << failingMixes[i];
          outputStream << "\n";
        }

      return RegimeMixResult(meta::GateOutcome::passOrFail(RegimeMixResult::kGateName, regimeMixPass),
                             minAnnualizedLB, failingMixes);
    }

    /**
     * @brief Determines the number of time-slices (K) for the Multi-Split Gate.
     *
     * Objective:
     * Calculates a heuristic $K$ for the OOS consistency check (Gate #4).
     * It balances the need for granularity (more slices = better consistency check)
     * with statistical significance (too many slices = insufficient sample size $n$ per slice).
     *
     * Logic:
     * - Target $K=4$ for long datasets ($n \ge 160$).
     * - Target $K=3$ for shorter datasets.
     * - Clamps $K$ so that each slice has at least `kMinSliceLen` bars.
     *
     * Arguments:
     * n:     Total number of returns.
     * Lmeta: The calculated block length (used to determine minimum slice length).
     *
     * Returns:
     * The integer $K$ (slice count).
     */
    std::size_t
    MetaStrategyAnalyzer::chooseInitialSliceCount(std::size_t n, std::size_t Lmeta) const
    {
      const std::size_t minLen = std::max<std::size_t>(kMinSliceLen, Lmeta);
      
      const std::size_t Kmax = (minLen > 0) ? (n / minLen) : 0;
      const std::size_t Ktarget = (n >= 160 ? 4 : 3);

      // Clamp K into [2, min(4, Kmax)].
      // If Kmax < 2, this will return 2, and runMultiSplitGate() will shrink/skip as needed.
      const std::size_t K = std::max<std::size_t>(
						  2,
						  std::min<std::size_t>(Ktarget, std::min<std::size_t>(4, Kmax))
						  );
 
      return K;
    }

    /**
     * @brief Executes the backtest simulation for a specific pyramid configuration.
     *
     * Objective:
     * Acts as the execution engine for `analyzeSinglePyramidLevel`. It handles
     * the logic branching for different configuration types:
     * - **Standard:** Runs a normal backtest with the specified pyramiding limits.
     * - **Adaptive Filter:** Wraps the strategy in a volatility filter before running.
     * - **Breakeven:** Performs an initial pass to tune exit parameters, adds a
     * breakeven stop, and re-runs the backtest.
     *
     * Arguments:
     * config:              The configuration (Level ID, Type, Options).
     * survivingStrategies: Components.
     * baseSecurity:        The asset.
     * backtestingDates:    Simulation window.
     * timeFrame:           Bar duration.
     * outputStream:        Logging stream.
     *
     * Returns:
     * A `PyramidBacktestResult` containing the `BackTester` instance and the raw returns.
     */
    MetaStrategyAnalyzer::PyramidBacktestResult
    MetaStrategyAnalyzer::runPyramidBacktest(
        const PyramidConfiguration& config,
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
        std::shared_ptr<Security<Num>> baseSecurity,
        const DateRange& oosBacktestingDates,
        TimeFrame::Duration timeFrame,
        std::ostream& outputStream,
        bool sameDayExits) const
    {
      std::shared_ptr<BackTester<Num>> bt;
      std::vector<Num> metaReturns;

      if (config.getFilterType() == PyramidConfiguration::ADAPTIVE_VOLATILITY_FILTER)
      {
        auto filteredStrategy = createMetaStrategyWithAdaptiveFilter(
            survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
        bt = executeBacktestingWithFilter(filteredStrategy, timeFrame, oosBacktestingDates);
        metaReturns = bt->getAllHighResNetReturns(filteredStrategy.get(), *mCostModel);
      }
      else if (config.getFilterType() == PyramidConfiguration::BREAKEVEN_STOP)
      {
        auto initialStrategy = createMetaStrategy(survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
        auto initialBt = executeBacktesting(initialStrategy, timeFrame, oosBacktestingDates);

        const auto& closedPositionHistory = initialBt->getClosedPositionHistory();
        if (closedPositionHistory.getNumPositions() > 0)
        {
          try
          {
            mkc_timeseries::ExitPolicyJointAutoTuner<Num> exitTuner(closedPositionHistory, 8);
            auto tuningReport = exitTuner.tuneExitPolicy();
            unsigned int breakevenActivationBars =
                static_cast<unsigned int>(tuningReport.getBreakevenActivationBars());

            outputStream << "      Exit policy tuning completed. Breakeven activation bars: "
                        << breakevenActivationBars << "\n";

            auto breakevenStrategy = createMetaStrategy(
                survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
            breakevenStrategy->addBreakEvenStop(breakevenActivationBars);

            bt = executeBacktesting(breakevenStrategy, timeFrame, oosBacktestingDates);
            metaReturns = bt->getAllHighResNetReturns(breakevenStrategy.get(), *mCostModel);
          }
          catch (const std::exception& e)
          {
            outputStream << "      Warning: Exit policy tuning failed: " << e.what()
                        << ". Using standard strategy without breakeven stop.\n";
            auto fallback = createMetaStrategy(
                survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
            bt = executeBacktesting(fallback, timeFrame, oosBacktestingDates);
            metaReturns = bt->getAllHighResNetReturns(fallback.get(), *mCostModel);
          }
        }
        else
        {
          outputStream << "      No closed positions available for exit policy tuning. Using standard strategy.\n";
          auto metaStrategy = createMetaStrategy(
              survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
          bt = executeBacktesting(metaStrategy, timeFrame, oosBacktestingDates);
          metaReturns = bt->getAllHighResNetReturns(metaStrategy.get(), *mCostModel);
        }
      }
      else
      {
        auto metaStrategy = createMetaStrategy(
            survivingStrategies, baseSecurity, config.getStrategyOptions(), sameDayExits);
        bt = executeBacktesting(metaStrategy, timeFrame, oosBacktestingDates);
        metaReturns = bt->getAllHighResNetReturns(metaStrategy.get(), *mCostModel);
      }

      return PyramidBacktestResult(bt, metaReturns);
    }

    /**
     * @brief The Central Validator: Runs all 5 statistical gates for a single pyramid level.
     *
     * Objective:
     * This is the "Gatekeeper". It orchestrates the sequential validation checks:
     * 1. **Metrics Calculation:** Computes block length (L), K-factor, and participation.
     * 2. **Regular Gate:** Standard BCa Bootstrap vs. Cost Hurdle.
     * 3. **Selection-Aware Gate:** Checks for selection bias.
     * 4. **Multi-Split Gate:** Checks for OOS consistency (time slicing).
     * 5. **Regime Mix Gate:** Checks for volatility robustness.
     *
     * Arguments:
     * metaReturns:         The raw return series of the portfolio.
     * bt:                  The backtester instance.
     * survivingStrategies: The components (needed for Selection-Aware gate).
     * inSampleDates:       Passed down to Regime Mix gate.
     *
     * Returns:
     * A `PyramidGateResults` object summarizing the outcome of all 5 gates.
     */
    MetaStrategyAnalyzer::PyramidGateResults
    MetaStrategyAnalyzer::runPyramidValidationGates(
						    const std::vector<Num>& metaReturns,
						    std::shared_ptr<BackTester<Num>> bt,
						    const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
						    std::shared_ptr<Security<Num>> baseSecurity,
						    const DateRange& oosBacktestingDates,
						    TimeFrame::Duration timeFrame,
						    std::ostream& outputStream,
						    const DateRange& inSampleDates) const
    {
      using mkc_timeseries::DecimalConstants;

      // Calculate metrics used by all gates
      const unsigned int metaMedianHold = bt->getClosedPositionHistory().getMedianHoldingPeriod();
      const std::size_t Lmeta = calculateBlockLengthAdaptive(metaReturns, metaMedianHold, outputStream);
      const Num metaAnnualizedTrades = Num(bt->getEstimatedAnnualizedTrades());
      const double calendarFactor = calculateAnnualizationFactor(timeFrame, baseSecurity);

      // Each gate annualizes with the observations per year of the series it bootstraps
      // (DESIGN.md 9.9). The regular and multi-split gates bootstrap position-bars: one
      // observation per open position per bar, so overlapping and pyramided positions each
      // count.
      const double backtestYears = bt->getBacktestDurationYears();

      // Compute standard per-period estimates for baseline context
      calculatePerPeriodEstimates(metaReturns, outputStream);

      // --- GATE 2: Regular BCa Bootstrap (Branched via Overloading) ---
      BootstrapResults bootstrapResults;
      std::vector<mkc_timeseries::Trade<Num>> tradeReturns;
      double positionBarFactor = 1.0;

      if (performTradeLevelBootstrapping())
	{
	  // Extract the meta-strategy from the backtester to get closed trades
	  auto strat = *(bt->beginStrategies());
	  tradeReturns = bt->getClosedTradeLevelNetReturns(strat.get(), *mCostModel);
	  const std::size_t nObs = mkc_timeseries::countTradeObservations(tradeReturns);
	  positionBarFactor = mkc_timeseries::computeObservationAnnualizationFactor(nObs, backtestYears);
	  logObservationFactor(outputStream, "Regular/Multi-split", nObs, "position-bars in closed trades",
			       backtestYears, positionBarFactor, calendarFactor);
      
	  // Dispatch to Trade-Level overload (IID)
	  bootstrapResults = performBootstrapAnalysis(tradeReturns, positionBarFactor, outputStream);
	}
      else
	{
	  positionBarFactor = mkc_timeseries::computeObservationAnnualizationFactor(metaReturns.size(), backtestYears);
	  logObservationFactor(outputStream, "Regular/Multi-split", metaReturns.size(), "position-bars",
			       backtestYears, positionBarFactor, calendarFactor);
	  // Dispatch to Bar-Level overload (Stationary Block)
	  bootstrapResults = performBootstrapAnalysis(metaReturns, positionBarFactor, Lmeta, outputStream);
	}

      // The base hurdle (RF + premium) and the stress hurdle (the costs once more), DESIGN.md 9.7
      const auto H = costHurdles(*bt);
      outputStream << "         Estimated annualized trades: "
		   << metaAnnualizedTrades << " /yr\n";
      H.print(outputStream, bootstrapResults.lbGeoAnn, "Meta");

      // Policy: require LB > base AND LB > stress
      const bool regularBootstrapPass = H.passes(bootstrapResults.lbGeoAnn);


      // --- GATE 3: Selection-Aware Gate ---
      // NOTE: Gate 3 always operates at bar level regardless of whether
      // trade-level bootstrapping is enabled for Gates 2 and 4.
      //
      // Rationale: The selection-aware bootstrap resamples component return
      // series aligned to a common time axis. Reconstructing this time
      // alignment from discrete trade objects — where multiple strategies may
      // hold overlapping positions on the same bar — requires stepping through
      // time bar-by-bar to aggregate correctly. This is non-trivial and
      // error-prone to implement correctly at the trade level.
      //
      // Implication: When trade-level bootstrapping is enabled, Gates 2 and 4
      // test the IID trade distribution while Gate 3 tests the bar-level
      // return distribution of the survivors' date-aligned average.
      //
      // What it does not do (DESIGN.md 9.11): it rebuilds the component average
      // in each replicate but does not redo the selection of the survivors, so it
      // does not correct for having selected them on the out-of-sample data. Nor
      // does it follow the meta-strategy's own construction (one position at a
      // time, both sides skipped, pyramiding).
      //
      // Future work: A trade-level selection-aware gate would require building
      // a sparse trade matrix aligned to a common timestamp index and
      // resampling at the trade level — feasible but non-trivial.
      
      const meta::GateOutcome metaSelectionOutcome =
	runSelectionAwareMetaGate(survivingStrategies,
				  baseSecurity,
				  oosBacktestingDates,
				  timeFrame,
				  Lmeta,
				  backtestYears,
				  bt.get(),
				  outputStream);


      // --- GATE 4: Multi-Split OOS Gate (Branched via Overloading) ---
      MultiSplitResult ms;

      if (performTradeLevelBootstrapping())
	{
	  // Use block length 1 for IID trade slicing
	  const std::size_t K = chooseInitialSliceCount(tradeReturns.size(), 1); 
	  outputStream << "      Multi-split bootstrap: K=" << K
		       << ", L=1 (Trade IID), n=" << tradeReturns.size() << " trades\n";

	  // Dispatch to Trade-Level overload
	  ms = runMultiSplitGate(
				 tradeReturns,
				 K,
				 positionBarFactor,
				 baseSecurity.get(),
				 timeFrame,
				 bt.get(),
				 outputStream);
	}
      else
	{
	  const std::size_t K = chooseInitialSliceCount(metaReturns.size(), Lmeta);
	  outputStream << "      Multi-split bootstrap: K=" << K
		       << ", L=" << Lmeta << ", n=" << metaReturns.size() << " bars\n";

	  // Dispatch to Bar-Level overload
	  ms = runMultiSplitGate(
				 metaReturns,
				 K,
				 Lmeta,
				 positionBarFactor,
				 baseSecurity.get(),
				 timeFrame,
				 bt.get(),
				 outputStream);
	}

      // Too short to slice: SKIP, which is not a pass (DESIGN.md 9.10)
      const meta::GateOutcome multiSplitOutcome = ms.applied
	? meta::GateOutcome::passOrFail(kMultiSplitGate, ms.pass)
	: meta::GateOutcome::skipped(kMultiSplitGate, "series too short to slice");


      // --- GATE 5: Regime Mix Gate ---
      // Trade-level mode resamples whole trades within regimes; bar-level mode resamples bars
      // (DESIGN.md 9.11).
      outputStream << "\n";
      const auto regimeResult = performTradeLevelBootstrapping()
	? runTradeRegimeMixGate(bt, baseSecurity, oosBacktestingDates, backtestYears, H, outputStream,
				inSampleDates)
	: runRegimeMixGate(bt, baseSecurity, oosBacktestingDates, backtestYears, H, Lmeta, outputStream,
			   inSampleDates);

      return PyramidGateResults(meta::GateOutcome::passOrFail(kRegularGate, regularBootstrapPass),
				multiSplitOutcome, metaSelectionOutcome,
				bootstrapResults, H, backtestYears, Lmeta, metaAnnualizedTrades, regimeResult);
    }

    /**
     * @brief Aggregates post-validation risk metrics.
     *
     * Objective:
     * Once a strategy passes validation, this method calculates the "Safety" metrics
     * used for monitoring and sizing:
     * 1. **Future Monthly Bound:** The VaR-like lower bound for a single month.
     * 2. **Losing Streak Bound:** The statistical upper bound for consecutive losses.
     * 3. **Drawdown Analysis:** The BCa confidence intervals for Max Drawdown.
     *
     * Arguments:
     * metaReturns:   Portfolio return series.
     * closedHistory: Trade list (for streak analysis).
     * lMeta:         Block length.
     * outputStream:  Logging stream.
     *
     * Returns:
     * A `PyramidRiskResults` object containing the computed risk metrics.
     */

    MetaStrategyAnalyzer::PyramidRiskResults
    MetaStrategyAnalyzer::runPyramidRiskAnalysis(
        const std::vector<Num>& metaReturns,
        const ClosedPositionHistory<Num>& closedHistory,
        std::size_t lMeta,
        std::ostream& outputStream) const
    {
      // Future Returns Bound Analysis
      outputStream << "\n";
      Num futureReturnsLowerBoundPct = performFutureReturnsBoundAnalysis(closedHistory, outputStream);

      // Max consecutive losses (trade-level) bound
      const auto [observedLosingStreak, losingStreakUpperBound] =
        computeLosingStreakBound(closedHistory, outputStream);

      // --- Drawdown analysis (Branched for Trade/Bar Level) ---
      const uint32_t numTrades = closedHistory.getNumPositions();
      DrawdownResults drawdownResults;

      if (performTradeLevelBootstrapping())
      {
          // Extract closed trades directly from the history
          auto tradeReturns = closedHistory.getTradeLevelReturns(*mCostModel);
          drawdownResults = performDrawdownAnalysisForPyramid(tradeReturns, numTrades);
      }
      else
      {
          drawdownResults = performDrawdownAnalysisForPyramid(metaReturns, numTrades, lMeta);
      }

      return PyramidRiskResults(drawdownResults, futureReturnsLowerBoundPct,
                                observedLosingStreak, losingStreakUpperBound);
    }

    /**
     * @brief Logging helper for the validation gates.
     *
     * Objective:
     * Formats and prints the pass/fail status of the 5 gates (Regular, Multi-Split,
     * MetaSel, RegimeMix) and the primary performance metrics to the console.
     *
     * Arguments:
     * gates:        Results from `runPyramidValidationGates`.
     * risk:         Results from `runPyramidRiskAnalysis`.
     * pyramidLevel: Integer ID of the current level (0, 1, etc.).
     * outputStream: Logging stream.
     */
    void MetaStrategyAnalyzer::logPyramidValidationResults(
        const PyramidGateResults& gates,
        const PyramidRiskResults& risk,
        unsigned int pyramidLevel,
        std::ostream& outputStream) const
    {
      using mkc_timeseries::DecimalConstants;

      outputStream << "\n";
      outputStream << "      Annualized Lower Bound (GeoMean, compounded): "
                  << (gates.getBootstrapResults().lbGeoAnn * DecimalConstants<Num>::DecimalOneHundred) << "%\n"
                  << "      Annualized Lower Bound (Mean, compounded):    "
                  << (gates.getBootstrapResults().lbMeanAnn * DecimalConstants<Num>::DecimalOneHundred) << "%\n"
                  << "      Required Return (risk-free + premium; returns net of costs): "
                  << (gates.getHurdles().getBaseHurdle() * DecimalConstants<Num>::DecimalOneHundred) << "%\n"
                  << "      Stress Hurdle (+ the costs once more): "
                  << (gates.getHurdles().getStressHurdle() * DecimalConstants<Num>::DecimalOneHundred) << "%\n"
                  << "      Max Consecutive Losing Trades (Upper Bound): "
                  << risk.getLosingStreakUpperBound() << " trades\n";
      outputStream << "      Gates → ";
      const auto& gateOutcomes = gates.getVerdict().getGates();
      for (std::size_t i = 0; i < gateOutcomes.size(); ++i)
        outputStream << (i ? ", " : "") << gateOutcomes[i].getName() << ": " << gateOutcomes[i].getLabel();
      outputStream << "\n";
      
      // Show regime mix details if it failed
      const auto& regimeMixResult = gates.getRegimeMixResult();
      if (regimeMixResult.getOutcome().getStatus() == meta::GateStatus::Fail
          && !regimeMixResult.getFailingMixes().empty())
      {
        outputStream << "      Regime Mix Failing Scenarios: ";
        for (std::size_t i = 0; i < regimeMixResult.getFailingMixes().size(); ++i)
          outputStream << (i ? ", " : "") << regimeMixResult.getFailingMixes()[i];
        outputStream << "\n";
        outputStream << "      Minimum Annualized LB across mixes: "
                    << (regimeMixResult.getMinAnnualizedLB() * 100.0) << "%\n";
      }
      outputStream << "\n";
      writeLevelResult(gates.getVerdict(), pyramidLevel, outputStream);
    }


    void MetaStrategyAnalyzer::logDrawdownAnalysis(
    const DrawdownResults& drawdownResults,
    uint32_t numTrades,
    std::ostream& outputStream) const
    {
      using mkc_timeseries::DecimalConstants;
      
      if (drawdownResults.hasResults())
	{
	  const Num confidencePct = mConfidenceLevel * DecimalConstants<Num>::DecimalOneHundred;
	  
	  outputStream << "      Drawdown Analysis (BCa on " << confidencePct
		       << "% percentile of max drawdown over " << numTrades << " trades):\n";
	  outputStream << "        " << confidencePct << "% one-sided upper bound: "
		       << (drawdownResults.getUpperBound() * DecimalConstants<Num>::DecimalOneHundred)
		       << "%\n";
	  outputStream << "        (With " << confidencePct << "% confidence, the "
		       << confidencePct << "%ile max drawdown will not exceed the upper bound)\n";
	}
      else
	{
	  outputStream << "      Drawdown Analysis: " << drawdownResults.getErrorMessage() << "\n";
	}
    }

    /**
     * @brief Worker method: Runs the full analysis lifecycle for ONE configuration.
     *
     * Objective:
     * Encapsulates the entire workflow for a specific pyramid level (e.g., Level 1):
     * 1. **Backtest:** Runs the strategy with the specific config options.
     * 2. **Validate:** Calls `runPyramidValidationGates` to test robustness.
     * 3. **Risk:** Calls `runPyramidRiskAnalysis` (Drawdowns, Future Bounds).
     * 4. **Log:** Writes detailed logs for this specific level.
     * 5. **Package:** Returns a `PyramidResults` object for comparison.
     *
     * Arguments:
     * config:              The specific setup (Level 0, 1, 2, etc.).
     * survivingStrategies: The components.
     * outputStream:        For real-time logging.
     *
     * Returns:
     * A `PyramidResults` object containing all metrics and pass/fail status.
     */
    PyramidResults
    MetaStrategyAnalyzer::analyzeSinglePyramidLevel(
        const PyramidConfiguration& config,
        const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
        std::shared_ptr<Security<Num>> baseSecurity,
        const DateRange& oosBacktestingDates,
        TimeFrame::Duration timeFrame,
        std::ostream& outputStream,
        const DateRange& inSampleDates,
        bool sameDayExits) const
    {
      using mkc_timeseries::DecimalConstants;

      outputStream << "\n[Meta] Pyramid Level " << config.getPyramidLevel()
                  << " (" << config.getDescription() << ")"
                  << informationOnlySuffix(config.getPyramidLevel()) << ":\n";
      if (config.getPyramidLevel() != meta::kDecisivePyramidLevel)
        outputStream << "      " << kInformationOnlyNote << "\n";
      if (config.getPyramidLevel() > 0)
        outputStream << "      " << kPyramidFullSizeNote << "\n";
      
      // --- Step 1: Run Backtest ---
      auto btResult = runPyramidBacktest(config, survivingStrategies, baseSecurity,
                                        oosBacktestingDates, timeFrame, outputStream, sameDayExits);
      
      // The trade-level bootstrap needs at least two closed trades (it throws otherwise), and the
      // regime-mix, losing-streak and drawdown analyses read closed trades too. A level without
      // them is INSUFFICIENT DATA; the other levels still run.
      const uint32_t closedTrades = btResult.getClosedPositionHistory().getNumPositions();
      const bool tooFewReturns = btResult.getMetaReturns().size() < 2U;
      if (tooFewReturns || closedTrades < kMinClosedTradesPerLevel)
      {
        outputStream << "      Not enough data from pyramid level " << config.getPyramidLevel() << ".\n";
        const auto verdict = meta::LevelVerdict::insufficientData(
          tooFewReturns ? std::string("fewer than 2 returns")
                        : "fewer than " + std::to_string(kMinClosedTradesPerLevel) + " closed trades ("
                          + std::to_string(closedTrades) + ")");
        writeLevelResult(verdict, config.getPyramidLevel(), outputStream);
        DrawdownResults emptyDrawdown;
        return PyramidResults(config.getPyramidLevel(), config.getDescription(),
                              DecimalConstants<Num>::DecimalZero, DecimalConstants<Num>::DecimalZero,
                              verdict, DecimalConstants<Num>::DecimalZero, closedTrades,
                              btResult.getBacktester(), emptyDrawdown,
                              DecimalConstants<Num>::DecimalZero, 0, 0);
      }
      
      // --- Step 2: Run All Validation Gates ---
      auto gates = runPyramidValidationGates(
          btResult.getMetaReturns(),
          btResult.getBacktester(),
          survivingStrategies,
          baseSecurity,
          oosBacktestingDates,
          timeFrame,
          outputStream,
          inSampleDates
      );
      
      // --- Step 3: Run All Risk Analyses ---
      auto risk = runPyramidRiskAnalysis(
          btResult.getMetaReturns(),
          btResult.getClosedPositionHistory(),
          gates.getLMeta(),
          outputStream
      );
      
      // --- Step 4: Log Results ---
      logPyramidValidationResults(gates, risk, config.getPyramidLevel(), outputStream);
      logDrawdownAnalysis(risk.getDrawdownResults(),
                         btResult.getClosedPositionHistory().getNumPositions(),
                         outputStream);

      // The block-length sensitivity check resamples bars; trade-level mode has no block length to
      // vary (DESIGN.md 9.11).
      if (gates.allGatesPassed() && !performTradeLevelBootstrapping())
	{
	  // Only run sensitivity check if the strategy is a passer
	  // Its series is all position-bars of the level (open positions included): annualize with
	  // that series' observations per year.
	  performBlockLengthSensitivity(btResult.getMetaReturns(), 
					gates.getLMeta(), 
					mkc_timeseries::computeObservationAnnualizationFactor(
					  btResult.getMetaReturns().size(), gates.getBacktestYears()),
					gates.getHurdles(),
					outputStream
					);
	}      
      // --- Step 5: Return Final Aggregated Result ---
      return PyramidResults(
          config.getPyramidLevel(),
          config.getDescription(),
          gates.getBootstrapResults().lbGeoAnn,
          gates.getHurdles().getBaseHurdle(),
          gates.getVerdict(),
          gates.getMetaAnnualizedTrades(),
          btResult.getClosedPositionHistory().getNumPositions(),
          btResult.getBacktester(),
          risk.getDrawdownResults(),
          risk.getFutureReturnsLowerBoundPct(),
          risk.getObservedLosingStreak(),
          risk.getLosingStreakUpperBound()
      );
    }

    /**
     * @brief Estimates the statistical upper bound for consecutive losing trades.
     *
     * Objective:
     * Uses a specialized bootstrap (`MetaLosingStreakBootstrapBound`) to estimate
     * the "Worst Case" losing streak.
     * - Instead of just reporting the observed streak (e.g., 3 losses in a row),
     * it resamples the trade sequence to find the likely maximum streak
     * at 95% confidence (e.g., "We are 95% sure it won't exceed 6 losses").
     *
     * Arguments:
     * cph: The history of closed positions (W/L sequence).
     * os:  Output stream for logging.
     *
     * Returns:
     * A pair {Observed Streak, Bootstrap Upper Bound}.
     */
    std::pair<int,int>
    MetaStrategyAnalyzer::computeLosingStreakBound(const ClosedPositionHistory<Num>& cph,
    		   std::ostream& os) const
    {
      using mkc_timeseries::MetaLosingStreakBootstrapBound;
      using mkc_timeseries::StationaryTradeBlockSampler;
      using ExecT = concurrency::ThreadPoolExecutor<>;
      using RngT  = randutils::mt19937_rng;

      ExecT exec;   // thread pool executor
      // Seeded (DESIGN.md 8.9); the bound draws one seed per replicate from it, in order.
      RngT  rng = palvalidator::seeding::makeEngine(metaSeedKey(palvalidator::seeding::MetaSite::LOSING_STREAK));

      typename MetaLosingStreakBootstrapBound<Num,
    	      StationaryTradeBlockSampler<Num>,
    	      ExecT,
    	      RngT>::Options opts;
      opts.B               = mNumResamples;                 // align with your bootstrap budget
      opts.alpha           = 1.0 - mConfidenceLevel.getAsDouble();// use same CL as rest of analysis
      opts.sampleFraction  = 1.0;                           // full m-out-of-n by default
      opts.treatZeroAsLoss = false;

      constexpr std::size_t minTradesForACFBlockLen = 30;
      opts.useACFBlockLen = (cph.getNumPositions() >= minTradesForACFBlockLen);

      MetaLosingStreakBootstrapBound<Num,
         StationaryTradeBlockSampler<Num>,
         ExecT,
         RngT> bounder(exec, rng, opts);

      const int observed = bounder.observedStreak(cph);
      int upper    = bounder.computeUpperBound(cph);

      // Safety belt: empirical upper bound should never be < observed
      if (upper < observed)
	{
	  os << "      [Warning] Bootstrap upper bound (" << upper
	     << ") was below observed streak (" << observed
	     << "); clamped to observed.\n";
	  upper = observed;
	}

      os << "      Losing-streak bound @ " << (mConfidenceLevel * 100)
	 << "% CL: observed=" << observed
	 << ", upper bound=" << upper << " (trades)\n";

      return {observed, upper};
    }
    
    std::shared_ptr<BackTester<Num>> MetaStrategyAnalyzer::executeBacktesting(
        std::shared_ptr<PalMetaStrategy<Num>> metaStrategy,
        TimeFrame::Duration timeFrame,
        const DateRange& oosBacktestingDates) const
    {
      return BackTesterFactory<Num>::backTestStrategy(metaStrategy, timeFrame, oosBacktestingDates);
    }

    /**
     * @brief Estimates the "Worst Case" future monthly return (VaR-like metric).
     *
     * Objective:
     * Answers the question: "How bad could a single month get?"
     * 1. Aggregates trade-level returns into **Monthly Returns**.
     * 2. Calculates an adaptive block length (L) for monthly dependence.
     * 3. Runs a BCa Bootstrap to estimate the **5th Percentile** (Left Tail)
     * of the monthly return distribution.
     * 4. Returns the lower bound of that 5th percentile estimate.
     *
     * This serves as a "Monitoring Bound"—if live monthly returns dip below this,
     * the strategy is likely broken.
     *
     * Returns:
     * The lower bound % (as a decimal).
     */
    Num MetaStrategyAnalyzer::performFutureReturnsBoundAnalysis(
								     const ClosedPositionHistory<Num>& closedPositionHistory,
								     std::ostream& outputStream) const
    {
      using mkc_timeseries::DecimalConstants;

      // 1) Build monthly returns from closed trades
      const auto monthly =
	mkc_timeseries::buildMonthlyReturnsFromClosedPositions<Num>(closedPositionHistory);

      if (monthly.size() < 12)
	{
	  outputStream << "      Future Returns Bound Analysis: Skipped "
		       << "(need at least 12 monthly returns, have "
		       << monthly.size() << " returns)\n";
	  return DecimalConstants<Num>::DecimalZero;
	}

      // 2) Pick block length (adaptive: median-hold for very short; n^(1/3) for medium; ACF for long)
      const unsigned int medianHoldBars = closedPositionHistory.getMedianHoldingPeriod();
      unsigned int medianHoldMonths = std::max<unsigned int>(1, medianHoldBars / 21);
      const std::size_t blockLength = calculateBlockLengthAdaptive(
								   monthly,          // returns
								   medianHoldMonths,       // median holding period (bars → months here)
								   outputStream,     // logs which path was chosen
								   100,              // min size for ACF on monthly
								   12,               // maxACFLag for monthly
								   2,                // min L from ACF
								   6                 // max L from ACF (monthly)
								   );

      try
	{
	  // 3) Construct the bounder (stationary block bootstrap + BCa)
	  using BoundFutureReturnsT = mkc_timeseries::BoundFutureReturns<Num>;
	  const double cl = 0.95;
	  const double pL = 0.05; // lower-tail quantile (5th percentile) for monitoring
	  const double pU = 0.90; // upper (not used for gating here, but standard pair)
	  const std::size_t B = mNumResamples;

	  std::size_t L = blockLength;
	  L = std::min<std::size_t>(L, monthly.size() / 4);
	  L = std::max<std::size_t>(2, L);

	  BoundFutureReturnsT bfr(monthly,                // monthly return series
				  L,                      // L
				  pL, pU,                 // lower/upper quantiles
				  B,                      // bootstrap resamples
				  cl,
				  IntervalType::ONE_SIDED_LOWER,
				  metaSeedKey(palvalidator::seeding::MetaSite::FUTURE_RETURNS).with_tag(L));

	  // 4) Operational lower bound (BCa lower endpoint at pL)
	  const Num lb = bfr.getLowerBound();

	  // Utility: print a percentage with 4 decimals
	  auto pct = [](const Num& x) {
	    std::ostringstream ss;
	    ss.setf(std::ios::fixed);
	    ss << std::setprecision(4)
	       << (x * DecimalConstants<Num>::DecimalOneHundred) << "%";
	    return ss.str();
	  };

	  // 5) Layperson-friendly report — put Lower Bound and L front and center
	  const std::size_t n = monthly.size();

	  // 5) Layperson-friendly report — indented to match the rest of the pipeline
	  const std::string INDENT = "      ";  // 6 spaces, matches other report sections

	  outputStream << "\n" << INDENT << "=== Future Monthly Return Bound (Monitoring) ===\n";

	  // Headline numbers
	  outputStream << INDENT << "Monthly downside threshold (p=" << std::lround(100 * pL) << "%): "
		       << pct(lb)
		       << "    [Block length L = " << L << "]\n";

	  // What it is (precise, non-overstated)
	  outputStream << INDENT << "Definition: This is the *one-sided* "
		       << std::lround(100 * cl) << "% BCa lower confidence bound for the "
		       << std::lround(100 * pL) << "th percentile of monthly returns.\n";

	  outputStream << INDENT << "Interpretation: Months worse than this bound should be uncommon.\n"
		       << INDENT << "It is NOT a guarantee that *every* future month will exceed this value.\n";

	  // How it was estimated (methods, but readable)
	  outputStream << INDENT << "Method: Stationary block bootstrap to preserve month-to-month dependence,\n"
		       << INDENT << "then BCa confidence interval on the "
		       << std::lround(100 * pL) << "th percentile.\n";

	  outputStream << INDENT << "Data used: " << n
		       << " monthly returns"
		       << "  |  Resamples: " << B
		       << "  |  Confidence: " << std::lround(100 * cl) << "%\n";

	  // Practical monitoring guidance
	  outputStream << INDENT << "Monitoring guidance:\n"
		       << INDENT << " • A 'breach' occurs when a realized month return < " << pct(lb) << ".\n"
		       << INDENT << " • One breach can happen by chance; repeated breaches suggest conditions have changed.\n"
		       << INDENT << " • Rule-of-thumb flags (for p=" << std::lround(100 * pL) << "%):\n"
		       << INDENT << "     - 12 months: 3+ breaches is concerning\n"
		       << INDENT << "     - 24 months: 4+ breaches is concerning\n"
		       << INDENT << "     - 36 months: 5+ breaches is concerning\n";

	  // Optional: context on sign/magnitude
	  outputStream << INDENT << "Notes:\n"
		       << INDENT << " • If this bound is well above 0%, even bad months are usually mild.\n"
		       << INDENT << " • If it is below 0%, expect occasional drawdown months of that magnitude.\n"
		       << INDENT << " • Larger L assumes stronger serial dependence; smaller L assumes less.\n";

	  // 6) Return as a percent (matches prior behavior in your PyramidResults table)
	  return lb * DecimalConstants<Num>::DecimalOneHundred;
	}
      catch (const std::exception& e)
	{
	  outputStream << "      Future Returns Bound Analysis: Failed - " << e.what() << "\n";
	  return DecimalConstants<Num>::DecimalZero;
	}
    }

    /**
     * @brief Analyzes trade history to suggest optimal exit parameters.
     *
     * Objective:
     * Uses the `ExitPolicyJointAutoTuner` to analyze the holding period distribution
     * of winning vs. losing trades. It identifies:
     * 1. **Breakeven Activation:** The optimal bar count to move stops to breakeven.
     * 2. **Time Stop:** The optimal bar count to force an exit (if applicable).
     *
     * This is used primarily for the "Breakeven Stop" pyramid configuration (Level 5)
     * and for reporting tuning suggestions in Level 0.
     *
     * Arguments:
     * closedPositionHistory: The list of trades to analyze.
     * outputStream:          Logging stream.
     * performanceFile:       The file stream where the detailed report is written.
     */
    void MetaStrategyAnalyzer::performExitBarTuning(
        const ClosedPositionHistory<Num>& closedPositionHistory,
        std::ostream& outputStream,
        std::ofstream& performanceFile) const
    {
      if (closedPositionHistory.getNumPositions() > 0)
        {
          try
            {
              // Create ExitPolicyJointAutoTuner with reasonable defaults
              mkc_timeseries::ExitPolicyJointAutoTuner<Num> exitTuner(closedPositionHistory, 8);
       
              // Run the exit policy tuning
              auto tuningReport = exitTuner.tuneExitPolicy();
       
              // Write exit bar analysis results to the performance file
              performanceFile << std::endl;
              performanceFile << "=== Exit Bar Analysis ===" << std::endl;
              performanceFile << "Failure to perform exit bar: " << tuningReport.getFailureToPerformBars() << std::endl;
              performanceFile << "Breakeven bar: " << tuningReport.getBreakevenActivationBars() << std::endl;
              performanceFile << "===========================" << std::endl;
       
              outputStream << "      Exit bar analysis completed and written to performance file." << std::endl;
            }
          catch (const std::exception& e)
            {
              outputStream << "      Warning: Exit bar analysis failed: " << e.what() << std::endl;
              performanceFile << std::endl;
              performanceFile << "=== Exit Bar Analysis ===" << std::endl;
              performanceFile << "Exit bar analysis failed: " << e.what() << std::endl;
              performanceFile << "===========================" << std::endl;
            }
        }
      else
        {
          outputStream << "      Skipping exit bar analysis: No closed positions available." << std::endl;
          performanceFile << std::endl;
          performanceFile << "=== Exit Bar Analysis ===" << std::endl;
          performanceFile << "Exit bar analysis skipped: No closed positions available." << std::endl;
          performanceFile << "===========================" << std::endl;
        }
    }

    /**
     * @brief Generates a detailed trade-by-trade report file.
     *
     * Objective:
     * Delegates to `PerformanceReporter` to write the raw backtest artifacts
     * (equity curve, trade list) to a CSV/Text file. Also appends the
     * Exit Bar Tuning analysis.
     *
     * Arguments:
     * bt:                  The backtester instance.
     * performanceFileName: Path to the output file.
     * outputStream:        Logging stream (for error reporting).
     */
    void MetaStrategyAnalyzer::writePerformanceReport(
        std::shared_ptr<BackTester<Num>> bt,
        const std::string& performanceFileName,
        std::ostream& outputStream) const
    {
      std::ofstream performanceFile(performanceFileName);
      if (performanceFile.is_open())
        {
          palvalidator::reporting::PerformanceReporter::writeBacktestReport(performanceFile, bt);
          
          // Perform exit policy joint auto-tuning analysis
          const auto& closedPositionHistory = bt->getClosedPositionHistory();
          performExitBarTuning(closedPositionHistory, outputStream, performanceFile);
          
          performanceFile.close();
          outputStream << "\n      Unified PalMetaStrategy detailed performance written to: " << performanceFileName << std::endl;
        }
      else
        {
          outputStream << "\n      Warning: Could not write performance file: " << performanceFileName << std::endl;
        }
    }

    /**
     * @brief Computes basic point estimates for returns.
     *
     * Objective:
     * Calculates the simple Arithmetic Mean and Geometric Mean of the return series
     * *before* any bootstrapping or annualization. Used for sanity checking the
     * data distribution.
     *
     * Arguments:
     * metaReturns:  Vector of period returns.
     * outputStream: Logging stream.
     */
    void MetaStrategyAnalyzer::calculatePerPeriodEstimates(
        const std::vector<Num>& metaReturns,
        std::ostream& outputStream) const
    {
      const Num am = StatUtils<Num>::computeMean(metaReturns);
      const Num gm = meta::makeMetaGeoMeanStat<Num>()(metaReturns);
      outputStream << "      Per-period point estimates (pre-annualization): "
                   << "Arithmetic mean =" << (am * DecimalConstants<Num>::DecimalOneHundred) << "%, "
                   << "Geometric mean =" << (gm * DecimalConstants<Num>::DecimalOneHundred) << "%\n";
    }

    /**
     * @brief Determines the scaling factor for annualization.
     *
     * Objective:
     * Returns the number of bars in a trading year based on the timeframe.
     * - **Daily:** Returns ~252.
     * - **Intraday:** Calculates `252 * (MinutesPerDay / BarDuration)`.
     *
     * Arguments:
     * timeFrame:    The bar duration enum.
     * baseSecurity: Used to retrieve the trading session length (minutes per day).
     *
     * Returns:
     * The float scaling factor.
     */
    double MetaStrategyAnalyzer::calculateAnnualizationFactor(
        TimeFrame::Duration timeFrame,
        std::shared_ptr<Security<Num>> baseSecurity) const
    {
      if (timeFrame == TimeFrame::INTRADAY)
        {
          auto minutes = baseSecurity->getTimeSeries()->getIntradayTimeFrameDurationInMinutes();
          return mkc_timeseries::calculateAnnualizationFactor(timeFrame, minutes);
        }
      else
        {
          return mkc_timeseries::calculateAnnualizationFactor(timeFrame);
        }
    }

    /**
     * @brief Executes the Regular (Gate #2) BCa Bootstrap.
     *
     * Objective:
     * Runs the standard Bias-Corrected and Accelerated (BCa) Block Bootstrap
     * on the entire OOS return series.
     * - Computes Lower Bounds for both Geometric Mean and Arithmetic Mean.
     * - Annualizes the results using the provided factor.
     *
     * Arguments:
     * metaReturns:         Return series.
     * annualizationFactor: Observations per year of the series (DESIGN.md 9.9).
     * blockLength:         Stationary block length $L$.
     * outputStream:        Logging stream.
     *
     * Returns:
     * A `BootstrapResults` struct containing period and annualized bounds.
     */
    MetaStrategyAnalyzer::BootstrapResults MetaStrategyAnalyzer::performBootstrapAnalysis(
											  const std::vector<Num>& metaReturns,
											  double annualizationFactor,
											  size_t blockLength,
											  std::ostream& outputStream) const
    {
      // Block length for meta bootstrap
      using ResamplerT = palvalidator::resampling::StationaryMaskValueResamplerAdapter<Num>;
      ResamplerT metaSampler(blockLength);
      using ExecT = concurrency::ThreadPoolExecutor<>;

      namespace seeding = palvalidator::seeding;
      using BlockBCA = BCaBootStrap<Num, ResamplerT, seeding::Engine, seeding::Provider, Num, ExecT>;
      const seeding::Provider geoStream(metaSeedKey(seeding::MetaSite::BOOTSTRAP_GEO)
                                          .with_tags({seeding::kBarLevel, blockLength}));
      const seeding::Provider meanStream(metaSeedKey(seeding::MetaSite::BOOTSTRAP_MEAN)
                                           .with_tags({seeding::kBarLevel, blockLength}));

      // Bootstrap portfolio series
      GeoMeanStat<Num> statGeo = meta::makeMetaGeoMeanStat<Num>();
      BlockBCA metaGeo(metaReturns, mNumResamples, mConfidenceLevel.getAsDouble(), statGeo, metaSampler,
                       geoStream);
      BlockBCA metaMean(metaReturns, mNumResamples, mConfidenceLevel.getAsDouble(),
                        &mkc_timeseries::StatUtils<Num>::computeMean, metaSampler, meanStream);

      const Num lbGeoPeriod = metaGeo.getLowerBound();
      const Num lbMeanPeriod = metaMean.getLowerBound();

      outputStream << "      Per-period BCa lower bounds (pre-annualization): "
                   << "Geo=" << (lbGeoPeriod * DecimalConstants<Num>::DecimalOneHundred) << "%, "
                   << "Mean=" << (lbMeanPeriod * DecimalConstants<Num>::DecimalOneHundred) << "%\n";
      outputStream << "      (Meta uses block resampling with L=" << blockLength << ")\n";

      // Annualize portfolio BCa results
      BCaAnnualizer<Num> metaGeoAnn(metaGeo, annualizationFactor);
      BCaAnnualizer<Num> metaMeanAnn(metaMean, annualizationFactor);

      const Num lbGeoAnn = metaGeoAnn.getAnnualizedLowerBound();
      const Num lbMeanAnn = metaMeanAnn.getAnnualizedLowerBound();

      return {lbGeoPeriod, lbMeanPeriod, lbGeoAnn, lbMeanAnn, blockLength};
    }

    MetaStrategyAnalyzer::BootstrapResults
    MetaStrategyAnalyzer::performBootstrapAnalysis(const std::vector<Trade<Num>>& tradeReturns,
						   double annualizationFactor,
						   std::ostream& outputStream) const
    {
      using mkc_timeseries::DecimalConstants;

      outputStream << "      [Meta] Performing TRADE-LEVEL BCa Bootstrap Analysis...\n";

      if (tradeReturns.size() < 2)
	{
	  throw std::runtime_error("Trade-level bootstrap requires at least 2 closed trades.");
	}

      // Pre-compute log-growth bars for trades (avoids log() in inner loop)
      std::vector<mkc_timeseries::Trade<Num>> logTrades;
      logTrades.reserve(tradeReturns.size());
      for (const auto& trade : tradeReturns)
	{
	  std::vector<Num> logBars = mkc_timeseries::StatUtils<Num>::makeLogGrowthSeries(
											 trade.getDailyReturns(), mkc_timeseries::StatUtils<Num>::DefaultRuinEps);
	  logTrades.emplace_back(std::move(logBars));
	}

      // Define Resampler and Statistics,
      using TradeType = mkc_timeseries::Trade<Num>;
      using ResamplerT = mkc_timeseries::IIDResampler<TradeType>;
      using GeoStat = mkc_timeseries::GeoMeanFromLogBarsStat<Num>;
      using ExecT = concurrency::ThreadPoolExecutor<>;

      // Custom lambda for arithmetic mean: flattens the resampled trades to compute mean
      auto statMean = [](const std::vector<TradeType>& trades) -> Num {
	std::vector<Num> flatReturns;
	flatReturns.reserve(trades.size() * 5); 
	for (const auto& t : trades) {
	  const auto& rets = t.getDailyReturns();
	  flatReturns.insert(flatReturns.end(), rets.begin(), rets.end());
	}
	return mkc_timeseries::StatUtils<Num>::computeMean(flatReturns);
      };

      // Instantiate Trade-Level BCaBootStrap (5th template arg is TradeType)
      namespace seeding = palvalidator::seeding;
      using TradeBCA = mkc_timeseries::BCaBootStrap<Num, ResamplerT, seeding::Engine, seeding::Provider, TradeType, ExecT>;
      const seeding::Provider geoStream(metaSeedKey(seeding::MetaSite::BOOTSTRAP_GEO).with_tag(seeding::kTradeLevel));
      const seeding::Provider meanStream(metaSeedKey(seeding::MetaSite::BOOTSTRAP_MEAN).with_tag(seeding::kTradeLevel));
      
      ResamplerT iidSampler;
      GeoStat statGeo = meta::makeMetaLogBarsGeoMeanStat<Num>();

      TradeBCA metaGeo(logTrades, mNumResamples, mConfidenceLevel.getAsDouble(), statGeo, iidSampler, geoStream);
      TradeBCA metaMean(tradeReturns, mNumResamples, mConfidenceLevel.getAsDouble(), statMean, iidSampler,
                        meanStream);

      const Num lbGeoPeriod = metaGeo.getLowerBound();
      const Num lbMeanPeriod = metaMean.getLowerBound();
      
      outputStream << "      Per-period BCa lower bounds (Trade-Level IID): "
		   << "Geo=" << (lbGeoPeriod * DecimalConstants<Num>::DecimalOneHundred) << "%, "
               << "Mean=" << (lbMeanPeriod * DecimalConstants<Num>::DecimalOneHundred) << "%\n";

      // Annualize portfolio BCa results
      mkc_timeseries::BCaAnnualizer<Num> metaGeoAnn(metaGeo, annualizationFactor);
      mkc_timeseries::BCaAnnualizer<Num> metaMeanAnn(metaMean, annualizationFactor);

      // Return L=1 for IID
      return {lbGeoPeriod, lbMeanPeriod, metaGeoAnn.getAnnualizedLowerBound(), metaMeanAnn.getAnnualizedLowerBound(), 1};
    }
    
    void MetaStrategyAnalyzer::performBlockLengthSensitivity(
                                                             const std::vector<Num>& metaReturns,
                                                             std::size_t calculatedL,
                                                             double annualizationFactor,
                                                             const meta::MetaCostHurdles& hurdles,
                                                             std::ostream& outputStream) const
    {
      using mkc_timeseries::DecimalConstants;
 
      // This check formats numbers (left, fixed, 1 decimal); give the caller its stream back unchanged.
      const boost::io::ios_all_saver streamStateGuard(outputStream);

      // Define multipliers to stress-test the block length
      std::vector<double> multipliers = {0.5, 1.5, 2.0};
    
      outputStream << "\n" 
                   << "      === Block Length Sensitivity Audit ===\n"
                   << "      (Checking robustness against L variation)\n";
 
      // Print the baseline (current result)
      outputStream << "      Baseline (L=" << calculatedL << "): Included in analysis above.\n" << std::endl;
 
      for (double mult : multipliers)
      {
        // Calculate new L, ensuring it is at least 2 and at most n/2
        std::size_t newL = static_cast<std::size_t>(std::round(calculatedL * mult));
        newL = std::max<std::size_t>(2, newL);
        newL = std::min<std::size_t>(metaReturns.size() / 2, newL);
 
        // Skip if effective L didn't change (e.g., small L rounding)
        if (newL == calculatedL)
	  continue;
 
        // Skip if the multiplier collapsed to the minimum clamp (L=2) but
        // calculatedL was materially larger. L=2 is only a meaningful stress
        // test if the baseline was already close to 2; otherwise the result
        // is not informative and would misleadingly suggest the strategy is
        // robust to very short block lengths when it was never tested at them.
        if (newL <= 2 && calculatedL > 4)
        {
          outputStream << "      Sensitivity L=" << newL
                       << " (" << std::fixed << std::setprecision(1) << mult
                       << "x): Skipped (collapsed to minimum L=2, not informative"
                       << " given baseline L=" << calculatedL << ")\n\n";
          continue;
        }
 
        // Run Bootstrap with new L
        auto results = performBootstrapAnalysis(metaReturns, annualizationFactor, newL, outputStream);
        
        // Check vs the base and the stress hurdle, like the gates (DESIGN.md 9.10)
        const bool pass = hurdles.passes(results.lbGeoAnn);
        
        outputStream << "      Sensitivity L=" << std::left << std::setw(4) << newL 
                     << " (" << std::fixed << std::setprecision(1) << mult << "x): "
                     << "LB=" << (results.lbGeoAnn * DecimalConstants<Num>::DecimalOneHundred) << "% "
                     << (pass ? "[PASS]" : "[FAIL]") 
                     << "\n\n";
      }
      outputStream << "      ======================================\n\n";
    }

    /**
     * @brief Helper for Multi-Split: Bootstraps specific sub-segments.
     *
     * Objective:
     * Cuts the return series into $K$ slices and runs an independent BCa bootstrap
     * on each slice.
     *
     * Arguments:
     * returns:             The full return series.
     * K:                   Number of slices.
     * blockLength:         Block length $L$.
     * numResamples:        Bootstrap iterations per slice.
     * confidenceLevel:     Confidence level (e.g., 0.95).
     * annualizationFactor: Scaling factor.
     *
     * Returns:
     * A vector of annualized Lower Bounds (one per slice).
     */
    std::vector<Num>
    MetaStrategyAnalyzer::bootstrapReturnSlices(const std::vector<Num>& returns,
						std::size_t K,
						std::size_t blockLength,
						unsigned int numResamples,
						double confidenceLevel,
						double annualizationFactor) const
    {
      using mkc_timeseries::BCaAnnualizer;
      using mkc_timeseries::BCaBootStrap;
      using mkc_timeseries::StationaryBlockResampler;
      using mkc_timeseries::StatUtils;

      std::vector<Num> out;

      const auto slices =
	mkc_timeseries::createSliceIndicesForBootstrap(returns,
						       K,
						       std::max<std::size_t>(kMinSliceLen, blockLength));
      if (slices.empty())
	{
	  return out; // caller can decide to skip multi-split if we can't slice
	}

      out.reserve(slices.size());

      std::uint64_t sliceIndex = 0;
      for (const auto &slice : slices)
	{
	  const auto start = slice.first;
	  const auto end   = slice.second;
	  const palvalidator::seeding::Provider sliceStream(
	    metaSeedKey(palvalidator::seeding::MetaSite::SLICE_GEO)
	      .with_tags({palvalidator::seeding::kBarLevel, K, blockLength, sliceIndex++}));

	  // Extract slice
	  std::vector<Num> xs(returns.begin() + static_cast<std::ptrdiff_t>(start),
			      returns.begin() + static_cast<std::ptrdiff_t>(end));

	  // BCa on per-period geometric mean with stationary block bootstrap
	  
	  GeoMeanStat<Num> statGeo = meta::makeMetaGeoMeanStat<Num>();
	  using ResamplerT = palvalidator::resampling::StationaryMaskValueResamplerAdapter<Num>;
	  ResamplerT sampler(blockLength);
	  using TradeT = Num;
	  using ProviderT = palvalidator::seeding::Provider;
	  using ExecT = concurrency::ThreadPoolExecutor<>;
	  using RngT = palvalidator::seeding::Engine;
	  using BlockBCA = BCaBootStrap<Num, ResamplerT, RngT, ProviderT, TradeT, ExecT>;


	  BlockBCA bca(xs,
		       numResamples,
		       confidenceLevel,
		       statGeo,
		       sampler,
		       sliceStream);

	  // Annualize the BCa bounds (correct approach)
	  BCaAnnualizer<Num> ann(bca, annualizationFactor);  // (1+r)^factor - 1
	  out.push_back(ann.getAnnualizedLowerBound());
	}

      return out;
    }

    std::vector<Num>
    MetaStrategyAnalyzer::bootstrapReturnSlices(
						const std::vector<mkc_timeseries::Trade<Num>>& trades,
						std::size_t K,
						unsigned int numResamples,
						double confidenceLevel,
						double annualizationFactor) const
    {
      using mkc_timeseries::BCaAnnualizer;
      using mkc_timeseries::StatUtils;
      using TradeType = mkc_timeseries::Trade<Num>;
      using ResamplerT = mkc_timeseries::IIDResampler<TradeType>;
      using GeoStat = mkc_timeseries::GeoMeanFromLogBarsStat<Num>;
      using ExecT = concurrency::ThreadPoolExecutor<>;
      using TradeBCA = mkc_timeseries::BCaBootStrap<Num, ResamplerT, palvalidator::seeding::Engine,
                                                    palvalidator::seeding::Provider, TradeType, ExecT>;

      std::vector<Num> out;

      // Enforce a smaller minimum slice length for trades (e.g., 4 trades per slice)
      const std::size_t minTradesPerSlice = 4;
  
      // createSliceIndicesForBootstrap's template deduction will seamlessly handle Trade<Num>
      const auto slices = mkc_timeseries::createSliceIndicesForBootstrap(trades, K, minTradesPerSlice);
  
      if (slices.empty())
	{
	  return out; // Caller will handle empty array (skip multi-split)
	}

      out.reserve(slices.size());

      std::uint64_t sliceIndex = 0;
      for (const auto& slice : slices)
	{
	  const auto start = slice.first;
	  const auto end   = slice.second;

	  // Extract the specific trade slice
	  const palvalidator::seeding::Provider sliceStream(
	    metaSeedKey(palvalidator::seeding::MetaSite::SLICE_GEO)
	      .with_tags({palvalidator::seeding::kTradeLevel, K, std::uint64_t{0}, sliceIndex++}));

	  std::vector<TradeType> xs(trades.begin() + static_cast<std::ptrdiff_t>(start),
				    trades.begin() + static_cast<std::ptrdiff_t>(end));

	  // Pre-compute log-growth bars specifically for this slice
	  std::vector<TradeType> logTrades;
	  logTrades.reserve(xs.size());
	  for (const auto& trade : xs)
	    {
	      std::vector<Num> logBars = StatUtils<Num>::makeLogGrowthSeries(
									     trade.getDailyReturns(), StatUtils<Num>::DefaultRuinEps);
	      logTrades.emplace_back(std::move(logBars));
	    }

	  ResamplerT sampler;
	  GeoStat statGeo = meta::makeMetaLogBarsGeoMeanStat<Num>();

	  // Run IID BCa on the log-transformed slice
	  TradeBCA bca(logTrades, numResamples, confidenceLevel, statGeo, sampler, sliceStream);

	  // Annualize the BCa bound
	  BCaAnnualizer<Num> ann(bca, annualizationFactor);
	  out.push_back(ann.getAnnualizedLowerBound());
	}

      return out;
    }

    /**
     * @brief Executes the Multi-Split / Time-Slicing Gate (Gate #4).
     *
     * Objective:
     * Tests if the strategy's edge is consistent across time.
     * 1. Divides OOS history into $K$ slices.
     * 2. Bootstraps each slice independently.
     * 3. **Pass Condition:** The *Median* lower bound of the slices must exceed
     * the cost hurdle.
     *
     * This prevents a strategy from passing based on one "lucky year" that
     * obscures poor performance in other years.
     *
     * Arguments:
     * metaReturns:  Portfolio returns.
     * K:            Initial slice count target.
     * Lmeta:        Block length.
     * annualizationFactor: Scaling factor.
     * bt:           Backtester (for trade counts).
     *
     * Returns:
     * A `MultiSplitResult` containing the LBs per slice and pass/fail status.
     */
    MetaStrategyAnalyzer::MultiSplitResult
    MetaStrategyAnalyzer::runMultiSplitGate(
					    const std::vector<Num>              &metaReturns,
					    std::size_t                          K,
					    std::size_t                          Lmeta,
					    double                               annualizationFactor,
					    const mkc_timeseries::Security<Num> *baseSecurity,
					    mkc_timeseries::TimeFrame::Duration  timeFrame,
					    const mkc_timeseries::BackTester<Num>* bt,
					    std::ostream                        &os
					    ) const
    {
      using mkc_timeseries::DecimalConstants;

      MultiSplitResult r;
      r.applied  = false;
      r.pass     = true;   // default non-penalizing when not applied
      r.medianLB = Num(0);
      r.minLB    = Num(0);

      // --- Enforce minimum slice length ----------------------------------------
      // Need enough bars per slice for a meaningful BCa (jackknife + block bootstrap).
      const std::size_t minLen = std::max<std::size_t>(kMinSliceLen, Lmeta);

      // Reduce K until feasible given the series length and minLen.
      std::size_t K_eff = K;
      while (K_eff > 1 && metaReturns.size() < K_eff * minLen)
	{
	  --K_eff;
	}

      if (K_eff < 2)
	{
	  os << "      [Slices] Not applied (n=" << metaReturns.size()
	     << " too short for ≥" << minLen << " bars per slice).\n";
	  return r; // not applied, non-gating
	}

      if (K_eff != K)
	{
	  os << "      [Slices] Adjusted K from " << K << " → " << K_eff
	     << " to meet min slice length ≥ " << minLen << ".\n";
	}

      // --- Per-slice BCa (annualized LB per slice) ------------------------------
      const auto sliceLBsAnn = bootstrapReturnSlices(
						     metaReturns,
						     K_eff,
						     Lmeta,
						     mNumResamples,
						     mConfidenceLevel.getAsDouble(),
						     annualizationFactor);

      if (sliceLBsAnn.size() != K_eff)
	{
	  os << "      [Slices] Not applied (insufficient length for K=" << K_eff
	     << " with min slice len " << minLen << ").\n";
	  return r; // not applied, non-gating
	}

      r.applied  = true;
      r.sliceLBs = sliceLBsAnn;

      // --- Aggregate (median/min) and compute hurdle ----------------------------
      auto lbs = r.sliceLBs;
      std::sort(lbs.begin(), lbs.end());
      r.medianLB = meta::medianOf(lbs);
      r.minLB    = lbs.front();

      const Num annualizedTrades = Num(bt->getEstimatedAnnualizedTrades());
      const auto H = costHurdles(*bt);

      os << "         Estimated annualized trades: "
	 << annualizedTrades << " /yr\n";

      os << "      [Slices] LBs (ann, %): ";
      for (std::size_t i = 0; i < lbs.size(); ++i)
	{
	  os << (i ? ", " : "")
	     << (lbs[i] * DecimalConstants<Num>::DecimalOneHundred);
	}

      os << "\n";
      H.print(os, r.medianLB, "Slices");

      // 1. Consistency: The "Typical" period must clear both hurdles
      const bool passConsistency = H.passes(r.medianLB);

      // 2. Survival: The "Worst" period must clear the floor
      //    (e.g., -5% annualized, or even 0.0 depending on your risk tolerance)
      const Num survivalFloor = Num("-0.05"); // -5% annualized tolerance
      const bool passSurvival = (r.minLB > survivalFloor);

      r.pass = (passConsistency && passSurvival);

      if (!r.pass)
	{
	  os << "      [Slices] ✗ FAIL (median slice LB ≤ hurdle)\n";
	}
      else
	{
	  os << "      [Slices] ✓ PASS (median slice LB > hurdle)\n";
	}

      return r;
    }

    MetaStrategyAnalyzer::MultiSplitResult
    MetaStrategyAnalyzer::runMultiSplitGate(
					    const std::vector<mkc_timeseries::Trade<Num>>& tradeReturns,
					    std::size_t K,
					    double annualizationFactor,
					    const mkc_timeseries::Security<Num>* baseSecurity,
					    mkc_timeseries::TimeFrame::Duration timeFrame,
					    const mkc_timeseries::BackTester<Num>* bt,
					    std::ostream& os) const
    {
      using mkc_timeseries::DecimalConstants;

      MultiSplitResult r;
      r.applied  = false;
      r.pass     = true;   // Default non-penalizing when skipped
      r.medianLB = Num(0);
      r.minLB    = Num(0);

      // Define the absolute minimum trades needed to form a valid slice
      const std::size_t minTradesPerSlice = 4;

      std::size_t K_eff = K;
      while (K_eff > 1 && tradeReturns.size() < K_eff * minTradesPerSlice)
	{
	  --K_eff;
	}

      if (K_eff < 2)
	{
	  os << "      [Slices] Not applied (n=" << tradeReturns.size()
	     << " trades is too short for ≥" << minTradesPerSlice << " trades per slice).\n";
	  return r; // Not applied, non-gating skip
	}

      if (K_eff != K)
	{
	  os << "      [Slices] Adjusted K from " << K << " → " << K_eff
	     << " to meet min slice length ≥ " << minTradesPerSlice << " trades.\n";
	}

      // --- Per-slice BCa (Annualized LB per slice) ---
      const auto sliceLBsAnn = bootstrapReturnSlices(
						     tradeReturns, K_eff, mNumResamples, mConfidenceLevel.getAsDouble(), annualizationFactor);

      if (sliceLBsAnn.size() != K_eff)
	{
	  os << "      [Slices] Not applied (slicing failed internally for K=" << K_eff << ").\n";
	  return r; 
	}

      r.applied  = true;
      r.sliceLBs = sliceLBsAnn;

      // --- Aggregate (median/min) and compute hurdle ---
      auto lbs = r.sliceLBs;
      std::sort(lbs.begin(), lbs.end());
      r.medianLB = meta::medianOf(lbs);
      r.minLB    = lbs.front();

      const auto H = costHurdles(*bt);

      os << "      [Slices] LBs (ann, %): ";
      for (std::size_t i = 0; i < lbs.size(); ++i)
	{
	  os << (i ? ", " : "") << (lbs[i] * DecimalConstants<Num>::DecimalOneHundred);
	}

      os << "\n";
      H.print(os, r.medianLB, "Slices");

      // 1. Consistency: The "Typical" period must clear both hurdles
      const bool passConsistency = H.passes(r.medianLB);

      // 2. Survival: The "Worst" period must clear the floor (-5% annualized tolerance)
      const Num survivalFloor = Num("-0.05"); 
      const bool passSurvival = (r.minLB > survivalFloor);

      r.pass = (passConsistency && passSurvival);

      if (!r.pass)
	{
	  os << "      [Slices] ✗ FAIL (median slice LB ≤ hurdle or worst slice < -5%)\n";
	}
      else
	{
	  os << "      [Slices] ✓ PASS (median slice LB > hurdle)\n";
	}

      return r;
    }



    /**
     * @brief Structured BCa Max Drawdown analysis using Trade-Level (IID) resampling.
     *
     * Objective:
     * Calculates the confidence intervals for the Maximum Drawdown statistic by
     * resampling discrete, full trades rather than arbitrary blocks of bars.
     * This ensures the simulation accurately represents peak-to-trough equity 
     * curves formed by actual trade sequences.
     */
    DrawdownResults MetaStrategyAnalyzer::performDrawdownAnalysisForPyramid(
        const std::vector<mkc_timeseries::Trade<Num>>& tradeReturns,
        uint32_t numTrades) const
    {
      using mkc_timeseries::DecimalConstants;

      if (numTrades == 0 || tradeReturns.empty())
        {
          return DrawdownResults(false, DecimalConstants<Num>::DecimalZero,
                               DecimalConstants<Num>::DecimalZero, DecimalConstants<Num>::DecimalZero,
                               "Skipped (no trades available)");
        }

      try
        {
          using BoundedDrawdowns = mkc_timeseries::BoundedDrawdowns<Num, concurrency::ThreadPoolExecutor<>>;
          concurrency::ThreadPoolExecutor<> executor;
          
          // Calculate drawdown bounds using BCa bootstrap with parallel execution
          // Parameters: trades, numResamples, confidenceLevel, nTrades, nReps, ddConf, executor, intervalType
          auto drawdownResult = BoundedDrawdowns::bcaBoundsForDrawdownFractile(
              tradeReturns,
              kDrawdownNumResamples,
              mConfidenceLevel.getAsDouble(),
              static_cast<int>(numTrades),
              kDrawdownNReps,
              mConfidenceLevel.getAsDouble(),
              executor,
              IntervalType::ONE_SIDED_UPPER,
              metaSeedKey(palvalidator::seeding::MetaSite::DRAWDOWN).with_tag(palvalidator::seeding::kTradeLevel)
              );

          return DrawdownResults(true, drawdownResult.statistic, drawdownResult.lowerBound, drawdownResult.upperBound);
        }
      catch (const std::exception& e)
        {
          return DrawdownResults(false, DecimalConstants<Num>::DecimalZero,
                               DecimalConstants<Num>::DecimalZero, DecimalConstants<Num>::DecimalZero,
                               std::string("Failed - ") + e.what());
        }
    }

    /**
     * @brief Structured BCa Max Drawdown analysis for Pyramid results.
     *
     * Objective:
     * Identical to `performDrawdownAnalysis` mathematically, but returns a
     * `DrawdownResults` object instead of printing to the stream. This object
     * is stored in the `PyramidResults` for later comparison (MAR calculation).
     *
     * Returns:
     * A `DrawdownResults` object containing Point Estimate, CI Lower/Upper bounds.
     */
    DrawdownResults MetaStrategyAnalyzer::performDrawdownAnalysisForPyramid(
        const std::vector<Num>& metaReturns,
        uint32_t numTrades,
        size_t blockLength) const
    {
      if (numTrades == 0)
        {
          return DrawdownResults(false, DecimalConstants<Num>::DecimalZero,
                               DecimalConstants<Num>::DecimalZero, DecimalConstants<Num>::DecimalZero,
                               "Skipped (no trades available)");
        }

      try
        {
          using BoundedDrawdowns = mkc_timeseries::BoundedDrawdowns<Num, concurrency::ThreadPoolExecutor<>>;
          concurrency::ThreadPoolExecutor<> executor;
          
          auto drawdownResult = BoundedDrawdowns::bcaBoundsForDrawdownFractile(
              metaReturns,
              kDrawdownNumResamples,
              mConfidenceLevel.getAsDouble(),
              static_cast<int>(metaReturns.size()),
              kDrawdownNReps,
              mConfidenceLevel.getAsDouble(),
              blockLength,
              executor,
	      IntervalType::ONE_SIDED_UPPER,
	      metaSeedKey(palvalidator::seeding::MetaSite::DRAWDOWN)
	        .with_tags({palvalidator::seeding::kBarLevel, blockLength})
              );

          return DrawdownResults(true, drawdownResult.statistic, drawdownResult.lowerBound, drawdownResult.upperBound);
        }
      catch (const std::exception& e)
        {
          return DrawdownResults(false, DecimalConstants<Num>::DecimalZero,
                               DecimalConstants<Num>::DecimalZero, DecimalConstants<Num>::DecimalZero,
                               std::string("Failed - ") + e.what());
        }
    }

    /**
     * @brief Generates the master report file for all pyramid levels.
     *
     * Objective:
     * Creates a single, detailed text file containing:
     * 1. Trade logs for every level (0, 1, 2...).
     * 2. Statistical summaries for every level.
     * 3. Drawdown analysis for every level.
     * 4. The comparison table summary.
     *
     * Arguments:
     * allResults:          Vector of results for all levels.
     * performanceFileName: Output file path.
     * outputStream:        Logging stream (for error reporting).
     */
    void MetaStrategyAnalyzer::writeComprehensivePerformanceReport(
        const std::vector<PyramidResults>& allResults,
        const std::string& performanceFileName,
        std::ostream& outputStream) const
    {
      std::ofstream performanceFile(performanceFileName);
      if (!performanceFile.is_open())
        {
          outputStream << "\n      Warning: Could not write comprehensive performance file: " << performanceFileName << std::endl;
          return;
        }

      // Write header
      performanceFile << "=== Unified Meta-Strategy Pyramiding Analysis ===" << std::endl;
      performanceFile << "Generated: " << palvalidator::utils::getCurrentTimestamp() << std::endl;
      performanceFile << "Bootstrap Seed: " << palvalidator::config::seedText(mMasterSeed) << std::endl;
      if (!allResults.empty())
        {
          performanceFile << "Patterns: " << allResults.size() << " pyramid levels analyzed" << std::endl;
        }
      performanceFile << std::endl;

      // Write detailed results for each pyramid level
      for (const auto& result : allResults)
        {
          performanceFile << "=== Pyramid Level " << result.getPyramidLevel()
                         << " (" << result.getDescription() << ")"
                         << informationOnlySuffix(result.getPyramidLevel()) << " ===" << std::endl;
          if (result.getPyramidLevel() != meta::kDecisivePyramidLevel)
            performanceFile << kInformationOnlyNote << std::endl;
          if (result.getPyramidLevel() > 0)
            performanceFile << kPyramidFullSizeNote << std::endl;
          
          // Write backtesting report for this pyramid level
          palvalidator::reporting::PerformanceReporter::writeBacktestReport(performanceFile, result.getBackTester());
          
          // Write statistical summary for this pyramid level
          performanceFile << std::endl;
          performanceFile << "--- Statistical Analysis Summary ---" << std::endl;
          performanceFile << "Annualized Lower Bound (GeoMean): "
                         << (result.getAnnualizedLowerBound() * DecimalConstants<Num>::DecimalOneHundred) << "%" << std::endl;
          performanceFile << "Required Return: "
                         << (result.getRequiredReturn() * DecimalConstants<Num>::DecimalOneHundred) << "%" << std::endl;
          performanceFile << "Annualized Trades: " << result.getAnnualizedTrades() << std::endl;
          performanceFile << "Total Trades: " << result.getNumTrades() << std::endl;
          performanceFile << "Max Consecutive Losing Trades (Upper Bound): "
                         << result.getLosingStreakUpperBound() << " trades" << std::endl;
          performanceFile << "Result: " << result.getVerdict().getLabel();
          if (!result.getVerdict().getReason().empty())
            performanceFile << " (" << result.getVerdict().getReason() << ")";
          performanceFile << std::endl;
          
          // Write drawdown analysis for this pyramid level
          performanceFile << std::endl;
          performanceFile << "--- Drawdown Analysis ---" << std::endl;
	  logDrawdownAnalysis(result.getDrawdownResults(), result.getNumTrades(), performanceFile);
          
          // Perform exit bar tuning ONLY for pyramid level 0
          if (result.getPyramidLevel() == 0)
            {
              const auto& closedPositionHistory = result.getBackTester()->getClosedPositionHistory();
              performExitBarTuning(closedPositionHistory, outputStream, performanceFile);
            }
          
          performanceFile << std::endl;
        }

      // Write comparison summary
      performanceFile << "=== Pyramid Comparison Summary ===" << std::endl;
      performanceFile << kPyramidSummaryNote << std::endl;
      performanceFile << "Level | Description              | Ann. Lower Bound | Future Ret LB | Max Loss Streak UB | Required Return | Verdict           | Trades/Year" << std::endl;
      performanceFile << "------|--------------------------|------------------|---------------|---------------------|-----------------|-------------------|------------" << std::endl;
      
      // Save original stream state to restore it later
      std::ios_base::fmtflags original_flags = performanceFile.flags();
      char original_fill = performanceFile.fill();
      std::streamsize original_precision = performanceFile.precision();

      // Set formatting for the table
      performanceFile << std::setfill(' ') << std::fixed << std::setprecision(2);

      for (const auto& result : allResults)
        {
          performanceFile << std::right << std::setw(5) << result.getPyramidLevel() << " | "
                         << std::left << std::setw(24) << result.getDescription() << " | "
                         << std::right << std::setw(15)
                         << (result.getAnnualizedLowerBound() * DecimalConstants<Num>::DecimalOneHundred).getAsDouble() << "% | "
                         << std::right << std::setw(12)
                         << result.getFutureReturnsLowerBound().getAsDouble() << "% | "
                         << std::right << std::setw(18)
                         << result.getLosingStreakUpperBound() << " | "
                         << std::right << std::setw(14)
                         << (result.getRequiredReturn() * DecimalConstants<Num>::DecimalOneHundred).getAsDouble() << "% | "
                         << std::left << std::setw(17) << result.getVerdict().getLabel() << " | "
                         << std::right << std::setw(10) << result.getAnnualizedTrades().getAsDouble() << std::endl;
        }

      // Restore the original stream formatting
      performanceFile.flags(original_flags);
      performanceFile.fill(original_fill);
      performanceFile.precision(original_precision);

      // Level 0 alone decides (DESIGN.md 9.10)
      performanceFile << std::endl;
      writeMetaVerdict(meta::findDecisiveLevel(allResults), performanceFile, "");
      if (mSelectionOptimism)
	{
	  performanceFile << std::endl;
	  meta::writeSelectionOptimism(*mSelectionOptimism, performanceFile, "");
	}

      performanceFile.close();
      outputStream << "\n      Comprehensive pyramiding analysis written to: " << performanceFileName << std::endl;
    }

    void MetaStrategyAnalyzer::writeMetaVerdict(const PyramidResults* decisive,
                                                std::ostream& os,
                                                const char* indent) const
    {
      if (decisive == nullptr)
        {
          os << indent << "Meta-strategy verdict (level 0 decides): FAIL (level 0 was not analyzed)\n";
          return;
        }
      os << indent << "Meta-strategy verdict (level 0 decides): " << decisive->getVerdict().getLabel();
      if (!decisive->getVerdict().getReason().empty())
        os << " (" << decisive->getVerdict().getReason() << ")";
      os << "\n";
      os << indent << "Configuration: Level " << decisive->getPyramidLevel()
         << " (" << decisive->getDescription() << ")\n";
    }

    /**
     * @brief Prints the summary comparison table to the console.
     *
     * Objective:
     * Displays the ASCII table summarizing the key metrics (LB, MAR, Drawdown, Pass/Fail)
     * for all analyzed pyramid levels.
     * Also identifies and prints the "Best Performance" recommendation based on
     * the MAR ratio.
     *
     * Arguments:
     * allResults:   Vector of results for all levels.
     * outputStream: The console/log stream.
     */
    void MetaStrategyAnalyzer::outputPyramidComparison(const std::vector<PyramidResults>& allResults,
						       std::shared_ptr<Security<Num>> baseSecurity,
						       std::ostream& outputStream) const
    {
      outputStream << "\n[Meta] Pyramid Analysis Summary:\n";
      outputStream << "      Level | Description              |      MAR | Ann. Lower Bound | Future Ret LB | Max Loss Streak UB | Drawdown UB | Required Return | Verdict\n";
      outputStream << "      ------|--------------------------|----------|------------------|---------------|---------------------|-------------|-----------------|------------------\n";

      // Save original stream state to restore it later
      std::ios_base::fmtflags original_flags = outputStream.flags();
      char original_fill = outputStream.fill();
      std::streamsize original_precision = outputStream.precision();

      // Set formatting for the entire table. It will now be respected.
      outputStream << std::setfill(' ') << std::fixed << std::setprecision(2);

      for (const auto& result : allResults)
	{
	  const auto& drawdownResults = result.getDrawdownResults();
	  const Num drawdownUB = drawdownResults.getUpperBound();

	  outputStream << "      "
		       << std::right << std::setw(5) << result.getPyramidLevel() << " | "
		       << std::left << std::setw(24) << result.getDescription() << " | ";

	  // MAR Ratio
	  if (drawdownResults.hasResults() && drawdownUB > DecimalConstants<Num>::DecimalZero)
	    {
	      const Num marRatio = result.getAnnualizedLowerBound() / drawdownUB;
	      outputStream << std::right << std::setw(8) << marRatio.getAsDouble();
	    }
	  else
	    {
	      outputStream << std::right << std::setw(8) << "N/A";
	    }
	  outputStream << " | ";

	  // Ann. Lower Bound
	  outputStream << std::right << std::setw(15)
	        << (result.getAnnualizedLowerBound() * DecimalConstants<Num>::DecimalOneHundred).getAsDouble() << "% | ";

	  // Future Returns Lower Bound
	  outputStream << std::right << std::setw(12)
	        << result.getFutureReturnsLowerBound().getAsDouble() << "% | ";

	  // Max Consecutive Losing Trades Upper Bound
	  outputStream << std::right << std::setw(18)
	        << result.getLosingStreakUpperBound() << " | ";

	  // Drawdown UB
	  if (drawdownResults.hasResults())
	    {
	      outputStream << std::right << std::setw(10) << (drawdownUB * DecimalConstants<Num>::DecimalOneHundred).getAsDouble() << "% | ";
	    }
	  else
	    {
	      outputStream << std::right << std::setw(10) << "N/A" << "% | ";
	    }
      
	  // Required Return
	  outputStream << std::right << std::setw(14)
		       << (result.getRequiredReturn() * DecimalConstants<Num>::DecimalOneHundred).getAsDouble() << "% | ";

	  // Pass/Fail
	  outputStream << result.getVerdict().getLabel() << "\n";
	}

      // Restore the original stream formatting
      outputStream.flags(original_flags);
      outputStream.fill(original_fill);
      outputStream.precision(original_precision);

      outputStream << "      " << kPyramidSummaryNote << "\n";
      outputStream << "      Levels 1-3: " << kInformationOnlyNote << "\n\n";

      // Level 0 alone decides the verdict, the recommendation and the sizing (DESIGN.md 9.10)
      const PyramidResults* decisive = meta::findDecisiveLevel(allResults);
      writeMetaVerdict(decisive, outputStream, "      ");
      if (mSelectionOptimism)
	meta::writeSelectionOptimism(*mSelectionOptimism, outputStream, "      ");
      if (decisive != nullptr && decisive->getPassed())
	{
	  palvalidator::filtering::PositionSizingCalculator<Num>::recommendSizing(baseSecurity,
										  *decisive,
										  outputStream,
										  0.20);
	}

      outputStream << "      Costs assumed: $0 commission; returns net of " << mCostModel->describe() << ".\n";
    }
  } // namespace filtering
} // namespace palvalidator
