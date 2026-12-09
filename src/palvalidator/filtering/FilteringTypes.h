#pragma once

#include "number.h"
#include "utils/ValidationTypes.h"
#include "analysis/StatisticalTypes.h"
#include "DateRange.h"
#include "TimeFrame.h"
#include "TradeResampling.h"
#include "TradeCostModel.h"
#include <memory>
#include <vector>
#include <optional>
#include <string>

// Forward declarations for mkc_timeseries types to avoid heavy includes
namespace mkc_timeseries {
  template <typename Decimal> class BackTester;
  template <typename Decimal> class Portfolio;
  template <typename Decimal> class Security;
  template <typename Decimal> class PalStrategy;
}

namespace palvalidator
{
  namespace filtering
  {
    // Explicitly import the specific mkc_timeseries types we use here.
    // This keeps names short (Security, Portfolio, BackTester, PalStrategy)
    // without polluting the global namespace.
    using mkc_timeseries::BackTester;
    using mkc_timeseries::Portfolio;
    using mkc_timeseries::Security;
    using mkc_timeseries::PalStrategy;
    using mkc_timeseries::Trade;
    
    using Num = num::DefaultNumber;
    using RiskParameters = palvalidator::utils::RiskParameters;
    using RobustnessChecksConfig = palvalidator::analysis::RobustnessChecksConfig<Num>;
    using FragileEdgePolicy = palvalidator::analysis::FragileEdgePolicy;

    template <typename NumT>
    struct OOSSpreadStatsT
    {
      NumT mean;  // proportional, e.g. 0.008 = 0.8%
      NumT qn;    // robust Qn scale in same units
    };

    // Project-wide alias for your Num
    using OOSSpreadStats = OOSSpreadStatsT<Num>;

    /**
     * @brief Summary statistics for performance filtering results
     */
    class FilteringSummary
    {
    public:
      /**
       * @brief Default constructor initializing all counters to zero
       */
      FilteringSummary();

      /**
       * @brief Get the number of strategies with insufficient sample size
       * @return Number of strategies filtered due to insufficient returns
       */
      size_t getInsufficientCount() const
      {
        return mInsufficientCount;
      }

      /**
       * @brief Get the number of strategies flagged for divergence
       * @return Number of strategies flagged for AM vs GM divergence
       */
      size_t getFlaggedCount() const
      {
        return mFlaggedCount;
      }

      /**
       * @brief Get the number of flagged strategies that passed robustness checks
       * @return Number of flagged strategies that passed robustness
       */
      size_t getFlagPassCount() const
      {
        return mFlagPassCount;
      }

      /**
       * @brief Get the number of strategies that failed L-bound checks
       * @return Number of strategies that failed L-sensitivity bound checks
       */
      size_t getFailLBoundCount() const
      {
        return mFailLBoundCount;
      }

      /**
       * @brief Get the number of strategies that failed L-variability checks
       * @return Number of strategies that failed L-sensitivity variability checks
       */
      size_t getFailLVarCount() const
      {
        return mFailLVarCount;
      }

      /**
       * @brief Get the number of strategies that failed split-sample checks
       * @return Number of strategies that failed split-sample tests
       */
      size_t getFailSplitCount() const
      {
        return mFailSplitCount;
      }

      /**
       * @brief Get the number of strategies that failed tail-risk checks
       * @return Number of strategies that failed tail-risk tests
       */
      size_t getFailTailCount() const
      {
        return mFailTailCount;
      }

      /**
       * @brief Increment the insufficient sample count
       */
      void incrementInsufficientCount()
      {
        ++mInsufficientCount;
      }

      /**
       * @brief Increment the flagged count
       */
      void incrementFlaggedCount()
      {
        ++mFlaggedCount;
      }

      /**
       * @brief Increment the flag pass count
       */
      void incrementFlagPassCount()
      {
        ++mFlagPassCount;
      }

      /**
       * @brief Increment the L-bound failure count
       */
      void incrementFailLBoundCount()
      {
        ++mFailLBoundCount;
      }

      /**
       * @brief Increment the L-variability failure count
       */
      void incrementFailLVarCount()
      {
        ++mFailLVarCount;
      }

      /**
       * @brief Increment the split-sample failure count
       */
      void incrementFailSplitCount()
      {
        ++mFailSplitCount;
      }

      /**
       * @brief Increment the tail-risk failure count
       */
      void incrementFailTailCount()
      {
        ++mFailTailCount;
      }

      /**
       * @brief Get the number of strategies that failed regime-mix checks
       * @return Number of strategies that failed regime-mix tests
       */
      size_t getFailRegimeMixCount() const
      {
        return mFailRegimeMixCount;
      }

      /**
       * @brief Get the number of strategies that failed bootstrap tournament
       * @return Number of strategies where all bootstrap candidates failed hard gates
       */
      size_t getFailBootstrapCount() const
      {
        return mFailBootstrapCount;
      }

      // ... existing incrementers ...

      /**
       * @brief Increment the regime-mix failure count
       */
      void incrementFailRegimeMixCount()
      {
        ++mFailRegimeMixCount;
      }

      /**
       * @brief Increment the bootstrap tournament failure count
       */
      void incrementFailBootstrapCount()
      {
        ++mFailBootstrapCount;
      }

    private:
      size_t mInsufficientCount{0};  ///< Number of strategies with insufficient sample size
      size_t mFlaggedCount{0};       ///< Number of strategies flagged for divergence
      size_t mFlagPassCount{0};      ///< Number of flagged strategies that passed robustness
      size_t mFailLBoundCount{0};    ///< Number of strategies that failed L-bound checks
      size_t mFailLVarCount{0};      ///< Number of strategies that failed L-variability checks
      size_t mFailSplitCount{0};     ///< Number of strategies that failed split-sample checks
      size_t mFailTailCount{0};      ///< Number of strategies that failed tail-risk check
      size_t mFailRegimeMixCount{0};
      size_t mFailBootstrapCount{0}; ///< All bootstrap candidates failed hard gates
    };

    // -------------------------------------------------------------------------
    // Additional refactoring types (Phase 1)
    // These types are added to the existing FilteringTypes.h as part of the
    // PerformanceFilter refactor design. They are deliberately lightweight and
    // reuse existing project types via includes above.
    // -------------------------------------------------------------------------

    /**
     * @brief Simple result structure for L-sensitivity grid analysis
     *
     * This structure captures the key outcomes from running a full L-grid
     * sensitivity analysis in LSensitivityStage. It can be reused by downstream
     * stages (e.g., RobustnessStage) to avoid redundant computation.
     *
     * Note: Defined before StrategyAnalysisContext since it's used as a member.
     */
    struct LSensitivityResultSimple
    {
      bool ran{false};        ///< True if the grid analysis was performed
      bool pass{false};       ///< True if pass criteria were met
      size_t numTested{0};    ///< Number of L values tested in the grid
      size_t numPassed{0};    ///< Number of L values that passed the hurdle
      size_t L_at_min{0};     ///< L value that produced the minimum lower bound
      Num minLbAnn{Num(0)};   ///< Minimum annualized lower bound across the grid
      double relVar{0.0};     ///< Relative variance of lower bounds across grid
    };

    /**
     * @brief Context carrying inputs and intermediate state for per-strategy analysis
     *
     * Note: stores shared_ptr references to existing project types to avoid
     * unnecessary copies and preserve ownership semantics used elsewhere.
     */
    struct StrategyAnalysisContext
    {
      std::shared_ptr<PalStrategy<Num>> strategy;
      std::shared_ptr<Security<Num>> baseSecurity;
      mkc_timeseries::DateRange inSampleDates;
      mkc_timeseries::DateRange oosDates;
      mkc_timeseries::TimeFrame::Duration timeFrame;
      /// The trade cost model the returns are net of; null means the fixed 0.10% per side, profit
      /// targets exempt (BacktestingStage).
      std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel;

      // Populated during analysis
      std::shared_ptr<Portfolio<Num>> portfolio;
      std::shared_ptr<PalStrategy<Num>> clonedStrategy;
      std::shared_ptr<BackTester<Num>> backtester;
      std::vector<Num> highResReturns;
      std::vector<Trade<Num>> tradeLevelReturns;
      
      // Analysis parameters / outputs
      size_t blockLength{0};
      double annualizationFactor{0.0};
      Num finalRequiredReturn;

      // Cached L-sensitivity grid result (populated by LSensitivityStage if it runs)
      // Used by RobustnessStage to avoid redundant L-sensitivity computation
      std::optional<LSensitivityResultSimple> lgrid_result;

      StrategyAnalysisContext(
        std::shared_ptr<PalStrategy<Num>> strat,
        std::shared_ptr<Security<Num>> sec,
        const mkc_timeseries::DateRange& inSample,
        const mkc_timeseries::DateRange& oos,
        mkc_timeseries::TimeFrame::Duration tf,
        std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> cost = nullptr)
        : strategy(std::move(strat))
        , baseSecurity(std::move(sec))
        , inSampleDates(inSample)
        , oosDates(oos)
        , timeFrame(tf)
        , costModel(std::move(cost))
      {}

      bool hasAnnualizationFactor() const
      {
	return annualizationFactor > 0.0;
      }
    };

    /**
     * @brief Results produced by the BCa bootstrap + annualization step
     */
    struct BootstrapAnalysisResult
    {
      bool        computationSucceeded{false};
      std::string failureReason;

      Num         lbGeoPeriod{0};
      Num         lbMeanPeriod{0};

      Num         annualizedLowerBoundGeo{0};
      Num         annualizedLowerBoundMean{0};

      std::size_t blockLength{0};
      unsigned int medianHoldBars{0};

      // Optional Profit Factor lower bound (per-period). Disengaged for small trade counts.
      std::optional<Num> lbProfitFactor;

      // Bootstrap medians (optional) for diagnostics and two-stage validation
      std::optional<Num> medianGeo;                // median of geometric-mean bootstrap
      std::optional<Num> medianProfitFactor;       // median of profit-factor bootstrap

      // Legacy duel metadata (still present for now).
      double pfDuelRatio{std::numeric_limits<double>::quiet_NaN()};
      bool   pfDuelRatioValid{false};

      // -------------------------------------------------------------------------
      // NEW: AutoCI diagnostics for GeoMean and Profit Factor
      // -------------------------------------------------------------------------

      // Geometric Mean AutoCI diagnostics
      std::string geoAutoCIChosenMethod;  // e.g. "BCa", "MOutOfN", "PercentileT"
      double      geoAutoCIChosenScore{std::numeric_limits<double>::quiet_NaN()};
      double      geoAutoCIStabilityPenalty{std::numeric_limits<double>::quiet_NaN()};
      double      geoAutoCILengthPenalty{std::numeric_limits<double>::quiet_NaN()};
      bool        geoAutoCIHasBCaCandidate{false};
      bool        geoAutoCIBCaChosen{false};
      bool        geoAutoCIBCaRejectedForInstability{false};
      bool        geoAutoCIBCaRejectedForLength{false};
      std::size_t geoAutoCINumCandidates{0};

      // Profit Factor AutoCI diagnostics
      std::string pfAutoCIChosenMethod;   // empty if PF CI was not computed
      double      pfAutoCIChosenScore{std::numeric_limits<double>::quiet_NaN()};
      double      pfAutoCIStabilityPenalty{std::numeric_limits<double>::quiet_NaN()};
      double      pfAutoCILengthPenalty{std::numeric_limits<double>::quiet_NaN()};
      bool        pfAutoCIHasBCaCandidate{false};
      bool        pfAutoCIBCaChosen{false};
      bool        pfAutoCIBCaRejectedForInstability{false};
      bool        pfAutoCIBCaRejectedForLength{false};
      std::size_t pfAutoCINumCandidates{0};
      double      pfAutoCIChosenSeBoot{0.0};

      // -------------------------------------------------------------------------
      // Gate metadata – already present in your codebase
      // -------------------------------------------------------------------------
      bool        gatePassedHurdle{false};
      Num         gateLBGeo{0};
      std::optional<Num> gateLBProfitFactor;
      std::string gatePolicy;

      double annFactorUsed{0.0};

      bool isValid() const { return computationSucceeded; }
    };
    
    /**
     * @brief Hurdle calculation outputs and pass/fail flags
     */
    struct HurdleAnalysisResult
    {
      // Minimal hurdle result needed by pipeline stages.
      // We avoid including CostStressUtils.h here to prevent circular includes;
      // stages that need the full CostStressHurdles should call makeCostStressHurdles()
      // and keep the full struct locally.
      Num annualizedTrades;
      Num meanRoundTripCost;   ///< Mean round-trip cost of the strategy's trades under the cost model
      Num finalRequiredReturn;
      bool passedBase{false};
      bool passed1Qn{false};

      bool passed() const { return passedBase && passed1Qn; }
    };

    /**
     * @brief The trade cost model of a strategy analysis: the context's, or without one the earlier
     *        fixed 0.10% per side with profit targets exempt (DESIGN.md 9.7).
     * @param ctx The strategy analysis context.
     * @return The model; valid for the life of the context.
     */
    inline const mkc_timeseries::TradeCostModel<Num>& effectiveCostModel(const StrategyAnalysisContext& ctx)
    {
      static const mkc_timeseries::FixedPerSideCostModel<Num> kFixedDefault(
        mkc_timeseries::DecimalConstants<Num>::DefaultEquitySlippage, true);
      if (ctx.costModel)
        return *ctx.costModel;
      return kFixedDefault;
    }

    /**
     * @brief Canonical filter decision returned by stages and pipeline
     */
    enum class FilterDecisionType
    {
      Pass,
      FailInsufficientData,  ///< Too few data points to run bootstrap at all
      FailBootstrap,         ///< Bootstrap tournament ran but no method survived hard gates
      FailHurdle,
      FailRobustness,
      FailLSensitivity,
      FailRegimeMix,
      FailFragileEdge
    };

    struct FilterDecision
    {
      FilterDecisionType decision{FilterDecisionType::Pass};
      std::string rationale;

      static FilterDecision Pass(const std::string& reason = "")
      {
        return FilterDecision{FilterDecisionType::Pass, reason};
      }

      static FilterDecision Fail(FilterDecisionType type, const std::string& reason = "")
      {
        return FilterDecision{type, reason};
      }

      bool passed() const { return decision == FilterDecisionType::Pass; }
    };

  } // namespace filtering
} // namespace palvalidator
