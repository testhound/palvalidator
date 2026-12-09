#include "PerformanceFilter.h"
#include <array>
#include <algorithm>
#include <set>
#include <iomanip>
#include "BackTester.h"
#include "Portfolio.h"
#include "DecimalConstants.h"
#include "BiasCorrectedBootstrap.h"
#include "StatUtils.h"
#include "utils/TimeUtils.h"
#include "RegimeLabeler.h"
#include "RegimeMixStress.h"
#include "filtering/RegimeMixStressRunner.h"
#include "BarAlignedSeries.h"
#include "CostStressUtils.h"
#include "filtering/FilteringPipeline.h"
#include "ParallelExecutors.h"
#include "TradingBootstrapFactory.h"
#include "ConfigSeeds.h"
#include <limits>
#include "version.h"

namespace palvalidator
{
  namespace filtering
  {

    using palvalidator::filtering::makeCostStressHurdles;

    constexpr std::size_t kRegimeVolWindow = 20;
    PerformanceFilter::PerformanceFilter(const Num& confidenceLevel,
  unsigned int numResamples, uint64_t masterSeed,
        std::shared_ptr<palvalidator::diagnostics::IBootstrapObserver> observer,
        bool tradeLevelBootstrapping)
    : mConfidenceLevel(confidenceLevel),
      mNumResamples(numResamples),
      mRobustnessConfig(),
      mFragileEdgePolicy(),
      mFilteringSummary(),
      mApplyFragileAdvice(true),
      mLSensitivity(),
      mBootstrapFactory(std::make_unique<BootstrapFactory>(masterSeed,
							   std::make_shared<concurrency::ThreadPoolExecutor<>>())),
      mObserver(std::move(observer)),
      mTradeLevelBootstrapping(tradeLevelBootstrapping)
    {
    }

    PerformanceFilter::PerformanceFilter(const Num& confidenceLevel,
	 unsigned int numResamples)
      : PerformanceFilter (confidenceLevel, numResamples, palvalidator::config::kDefaultCrnMasterSeed)
    {
    }

    // Destructor definition required for std::unique_ptr with incomplete type in header
    PerformanceFilter::~PerformanceFilter() = default;

    std::vector<std::shared_ptr<PalStrategy<Num>>>
    PerformanceFilter::filterByPerformance(const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    	   std::shared_ptr<Security<Num>> baseSecurity,
    	   const DateRange& inSampleBacktestingDates,
    	   const DateRange& oosBacktestingDates,
    	   TimeFrame::Duration timeFrame,
    	   std::ostream& outputStream,
    	   std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel)
    {
      // CRITICAL VALIDATION: Ensure we're using OOS dates for bootstrap analysis
      // This prevents accidental use of in-sample dates in the validation pipeline
      if (oosBacktestingDates.getFirstDateTime() <= inSampleBacktestingDates.getLastDateTime())
      {
        std::ostringstream errorMsg;
        errorMsg << "PerformanceFilter::filterByPerformance - FATAL: OOS dates must occur AFTER in-sample dates.\n"
                 << "  In-Sample: " << inSampleBacktestingDates.getFirstDateTime() << " to "
                 << inSampleBacktestingDates.getLastDateTime() << "\n"
                 << "  Out-of-Sample: " << oosBacktestingDates.getFirstDateTime() << " to "
                 << oosBacktestingDates.getLastDateTime();
        throw std::invalid_argument(errorMsg.str());
      }
      
      std::vector<std::shared_ptr<PalStrategy<Num>>> filteredStrategies;

      // Reset summary for new filtering run
      mFilteringSummary = FilteringSummary();

      // Note: mBcaAggregator is NOT reset here. It accumulates across the full
      // lifetime of this PerformanceFilter instance. Since filterByPerformance()
      // is typically called exactly once per instance, this produces the same
      // effect as a per-call reset for the common usage pattern. If a caller
      // needs a fresh aggregator for a new run, they should construct a new
      // PerformanceFilter rather than reuse one — the aggregator's purpose is
      // to collect data, so clearing it defeats the point.

      // Display version information first
      outputStream << "PalValidator version " << palvalidator::Version::getVersion() << "\n";
      
      outputStream << "\nFiltering " << survivingStrategies.size() << " surviving strategies by BCa performance...\n";
      outputStream << "Filter 1 (Statistical Viability): Annualized Lower Bound > 0\n";
      outputStream << "Filter 2 (Profit Factor): Lower Bound >= 1.0 and Median >= 1.10\n";
      outputStream << "  - Trade costs: $0 commission; returns are net of "
                   << (costModel ? costModel->describe() : std::string("fixed 0.1% per side (profit targets exempt)"))
                   << "\n";
      outputStream << "  - Cost hurdle (advisory): trades per year x mean round-trip cost, on top of the net returns\n";
      
      // Output bootstrapping type
      if (mTradeLevelBootstrapping) {
        outputStream << "  - Bootstrapping method: Trade level bootstrapping\n";
      } else {
        outputStream << "  - Bootstrapping method: Bar level bootstrapping\n";
      }

      // Track strategies skipped due to insufficient trades
      unsigned int skippedStrategiesCount = 0;

      for (const auto& strategy : survivingStrategies)
 {
   try
     {
       // Create analysis context for this strategy
       StrategyAnalysisContext ctx(
       strategy,
       baseSecurity,
       inSampleBacktestingDates,
       oosBacktestingDates,
       timeFrame,
       costModel
       );

       // Execute pipeline (handles all gates with fail-fast)
       auto pipeline = createPipeline();
       auto decision = pipeline->executeForStrategy(ctx, outputStream);

       // Check if strategy was skipped due to insufficient trades
       if (decision.decision == FilterDecisionType::FailInsufficientData) {
  ++skippedStrategiesCount;
       }

       // Update summary based on decision type
       updateSummaryForDecision(decision);

       // Keep strategy if passed all gates
       if (decision.passed())
  {
    filteredStrategies.push_back(strategy);
  }
     }
   catch (const std::exception& e)
     {
       outputStream << "Warning: Failed to evaluate strategy '" << strategy->getStrategyName()
      << "' performance: " << e.what() << "\n";
       outputStream << "Excluding strategy from filtered results.\n";
       mFilteringSummary.incrementFailBootstrapCount();
     }
 }

      // Output statistics about skipped strategies due to insufficient trades
      const size_t totalStrategies = survivingStrategies.size();
      outputStream << "Strategy processing summary:\n";
      outputStream << "  Total strategies evaluated: " << totalStrategies << "\n";
      outputStream << "  Strategies skipped due to insufficient trades (<9): " << skippedStrategiesCount << "\n";
      outputStream << "  Strategies fully processed: " << (totalStrategies - skippedStrategiesCount) << "\n";
      outputStream << "\n";

      // Count survivors by direction
      auto [survivorsLong, survivorsShort] = countSurvivorsByDirection(filteredStrategies);

      // Summary
      outputStream << "BCa Performance Filtering complete: " << filteredStrategies.size()
		   << "/" << survivingStrategies.size() << " strategies passed criteria.\n\n";
      outputStream << "[Summary] Flagged for divergence: " << mFilteringSummary.getFlaggedCount()
		   << " (passed robustness: " << mFilteringSummary.getFlagPassCount() << ", failed: "
		   << (mFilteringSummary.getFlaggedCount() >= mFilteringSummary.getFlagPassCount() ?
		       (mFilteringSummary.getFlaggedCount() - mFilteringSummary.getFlagPassCount()) : 0) << ")\n";
      outputStream << "          Fail reasons → "
		   << "L-bound/hurdle: " << mFilteringSummary.getFailLBoundCount()
		   << ", L-variability near hurdle: " << mFilteringSummary.getFailLVarCount()
		   << ", regime-mix: " << mFilteringSummary.getFailRegimeMixCount()     // NEW
		   << ", split-sample: " << mFilteringSummary.getFailSplitCount()
		   << ", tail-risk: " << mFilteringSummary.getFailTailCount() << "\n";
      outputStream << "          Insufficient sample (pre-filter): " << mFilteringSummary.getInsufficientCount() << "\n";
      outputStream << "          Survivors by direction → Long: " << survivorsLong
		   << ", Short: " << survivorsShort << "\n";

      // Emit the cross-strategy BCa selection summary. This aggregates every
      // autoGeo.run() / autoPF.run() call made through BootstrapAnalysisStage
      // during this filterByPerformance() invocation and reports:
      //   - Overall BCa-chosen vs not-chosen rates
      //   - Breakdown by reason (clean loss vs Tier-2 soft penalty vs hard gate)
      //   - Per-statistic breakdown (GeoMean vs PF)
      //   - Head-to-head winner counts (BCa vs PercentileT vs MOutOfN)
      //   - Trade-count bucketed selection rates (for small-n theory testing)
      //   - Five-number summaries of BCa diagnostics when BCa did not win
      // See BCaSelectionAggregator<Decimal>::summarize() for the full layout.
      mBcaAggregator.summarize(outputStream);

      return filteredStrategies;
    }
    

    std::pair<size_t, size_t> PerformanceFilter::countSurvivorsByDirection(
    					   const std::vector<std::shared_ptr<PalStrategy<Num>>>& filteredStrategies) const
    {
      size_t survivorsLong = 0, survivorsShort = 0;
      for (const auto& s : filteredStrategies)
 {
   const auto& nm = s->getStrategyName();
   if (nm.find("Long") != std::string::npos)  ++survivorsLong;
   if (nm.find("Short") != std::string::npos) ++survivorsShort;
 }
      return {survivorsLong, survivorsShort};
    }

    std::unique_ptr<FilteringPipeline> PerformanceFilter::createPipeline()
    {
      // In the new design, the TradingHurdleCalculator is simplified and used
      // directly within the pipeline, so we pass it here.
      TradingHurdleCalculator hurdleCalculator;
       return std::make_unique<FilteringPipeline>(
        hurdleCalculator,
        mConfidenceLevel,
        mNumResamples,
        mRobustnessConfig,
        mLSensitivity,
        mFragileEdgePolicy,
        mApplyFragileAdvice,
        mFilteringSummary,
  *mBootstrapFactory,
        mObserver,
        mTradeLevelBootstrapping,
        &mBcaAggregator
      );
    }

    void PerformanceFilter::updateSummaryForDecision(const FilterDecision& decision)
    {
      switch (decision.decision)
      {
        case FilterDecisionType::FailInsufficientData:
          mFilteringSummary.incrementInsufficientCount();
          break;
        case FilterDecisionType::FailBootstrap:
          mFilteringSummary.incrementFailBootstrapCount();
          break;
        case FilterDecisionType::FailHurdle:
          mFilteringSummary.incrementFailLBoundCount();
          break;
        case FilterDecisionType::FailRobustness:
          // RobustnessStage already updated summary via helper
          break;
        case FilterDecisionType::FailLSensitivity:
          // L-sensitivity: pipeline determines type and updates directly
          // Check the rationale to determine if catastrophic or variability
          if (decision.rationale.find("catastrophic") != std::string::npos)
          {
            mFilteringSummary.incrementFailLBoundCount();
          }
          else
          {
            mFilteringSummary.incrementFailLVarCount();
          }
          break;
        case FilterDecisionType::FailRegimeMix:
          mFilteringSummary.incrementFailRegimeMixCount();
          break;
        case FilterDecisionType::FailFragileEdge:
          // No summary counter for advisory
          break;
        case FilterDecisionType::Pass:
          // No action needed
          break;
      }
    }

  } // namespace filtering
} // namespace palvalidator
