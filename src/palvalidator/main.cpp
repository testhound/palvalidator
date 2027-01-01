#include <string>
#include <vector>
#include <stdio.h>
#include <iostream>
#include <fstream>
#include <memory>
#include <variant>
#include <algorithm>
#include <set>
#include <numeric>
#include <iomanip>
#include <cmath>
#include <chrono>
#include <sstream>
#include <filesystem>
#include <iomanip>
#include <streambuf>
#include <optional>
#include "ValidatorConfiguration.h"
#include "ExitRulesPrompt.h"
#include "ValidationSettings.h"
#include "ValidationProfile.h"
#include "SettingsReport.h"
#include "SettingsMode.h"
#include "PolicyFileLookup.h"
#include "SecurityAttributesFactory.h"
#include "PALMastersMonteCarloValidation.h"
#include "PALRomanoWolfMonteCarloValidation.h"
#include "PALMonteCarloValidation.h"
#include "MonteCarloPermutationTest.h"
#include "MultipleTestingCorrection.h"
#include "PermutationTestComputationPolicy.h"
#include "PermutationTestResultPolicy.h"
#include "MonteCarloTestPolicy.h"
#include "PalProfitabilityThreshold.h"
#include "PermutationStatisticsCollector.h"
#include "LogPalPattern.h"
#include "PalParseDriver.h"
#include "PalAst.h"
#include "number.h"
#include "BidAskSpread.h"
#include "StatUtils.h"
#include "TimeSeriesIndicators.h"
#include "utils/StrategyRunOptions.h"
#include <cstdlib>
#include "version.h"

// New policy architecture includes
#include "PolicyRegistry.h"
#include "PolicyConfiguration.h"
#include "PolicyFactory.h"
#include "PolicySelector.h"
#include "PolicyRegistration.h"
#include "ValidationInterface.h"
#include "BiasCorrectedBootstrap.h"

// Utility modules
#include "utils/ValidationTypes.h"
#include "utils/TimeUtils.h"
#include "utils/OutputUtils.h"

// Analysis modules
#include "analysis/StatisticalTypes.h"
#include "analysis/RobustnessAnalyzer.h"
#include "analysis/DivergenceAnalyzer.h"
#include "analysis/FragileEdgeAnalyzer.h"

// Filtering modules
#include "filtering/FilteringTypes.h"
#include "filtering/PerformanceFilter.h"
#include "filtering/MetaStrategyAnalyzer.h"
#include "filtering/TradingHurdleCalculator.h"
#include "diagnostics/DetectableEdge.h"
#include "diagnostics/PermutationPValueSummary.h"
#include "diagnostics/PermutationPowerSummary.h"
#include "holdout/HoldoutDecision.h"
#include "holdout/HoldoutPlan.h"
#include "holdout/HoldoutReadLog.h"
#include "holdout/HoldoutRequest.h"
#include "filtering/BootstrapRobustnessAnalyzer.h"

// Reporting modules
#include "reporting/PerformanceReporter.h"
#include "reporting/PatternReporter.h"
#include "diagnostics/CsvBootstrapCollector.h"
#include "diagnostics/NullBootstrapCollector.h"
#include "filtering/ConfigSeeds.h"

using namespace mkc_timeseries;
using namespace palvalidator::utils;
using namespace palvalidator::analysis;
using namespace palvalidator::filtering;
using namespace palvalidator::reporting;

using Num = num::DefaultNumber;

// Global risk parameters (set once from user input)
static RiskParameters g_riskParameters;
// The trade cost model's settings (set once from the settings; DESIGN.md 9.7)
static palvalidator::CostModelKind g_costModelKind = palvalidator::CostModelKind::kTickAtr;
static Num g_costPerSide = Num("0.001");
// Global flag to control whether BCa bootstrap statistics are collected
static bool g_enableBcaStats = false;

// Legacy function - now delegated to PerformanceReporter
void writeBacktestPerformanceReport(std::ofstream& file, std::shared_ptr<BackTester<Num>> backtester)
{
    PerformanceReporter::writeBacktestReport(file, backtester);
}

// Calculate theoretical PAL profitability based on strategy's risk/reward parameters
template<typename Num>
Num calculateTheoreticalPALProfitability(std::shared_ptr<PalStrategy<Num>> strategy,
                                         Num targetProfitFactor = DecimalConstants<Num>::DecimalTwo)
{
    auto pattern = strategy->getPalPattern();
    Num target = pattern->getProfitTargetAsDecimal();
    Num stop = pattern->getStopLossAsDecimal();
    
    if (stop == DecimalConstants<Num>::DecimalZero) {
        return DecimalConstants<Num>::DecimalZero;
    }
    
    // The threshold formula shared with palsetup and MonteCarloTestPolicy.
    return palProfitabilityThreshold(target, stop, targetProfitFactor);
}





// Centralized function to get risk parameters
const RiskParameters& getRiskParameters()
{
    return g_riskParameters;
}

template<typename Num>
std::vector<std::shared_ptr<PalStrategy<Num>>>
filterSurvivingStrategiesByPerformance(
    const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    std::shared_ptr<Security<Num>> baseSecurity,
    const DateRange& inSampleBacktestingDates,
    const DateRange& oosBacktestingDates,
    TimeFrame::Duration theTimeFrame,
    std::ostream& os,
    unsigned int numResamples,
    bool tradeLevelBootstrapping = false,
    std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel = nullptr)
{
    const Num confidenceLevel = Num("0.95");

    bool enableRobustnessAnalysis = true;
    unsigned int numBootstrapRounds = 10;
    double minPassRate = 1.0;

    if (!enableRobustnessAnalysis)
      {
        // Original single-seed path (UNCHANGED)

      std::shared_ptr<palvalidator::diagnostics::IBootstrapObserver> collector;
      if (g_enableBcaStats)
	{
        // When enabled, write CSV diagnostics to a file
	collector = std::make_shared<palvalidator::diagnostics::CsvBootstrapCollector>("/home/collison/tournament_runs.csv",
										       "/home/collison/candidates.csv");
      }
      else
	{
	  // No-op collector to avoid any diagnostic output
	  collector = std::make_shared<palvalidator::diagnostics::NullBootstrapCollector>();
	}
      
        PerformanceFilter filter(confidenceLevel, numResamples,
                                palvalidator::config::kDefaultCrnMasterSeed,
                                collector, tradeLevelBootstrapping);
        
        return filter.filterByPerformance(survivingStrategies, baseSecurity,
                                          inSampleBacktestingDates,
                                          oosBacktestingDates, theTimeFrame, 
                                          os, costModel);
    }
    
    // Bootstrap robustness analysis path
    BootstrapConfig config(numBootstrapRounds, minPassRate, false, false, tradeLevelBootstrapping);
    
    BootstrapRobustnessAnalyzer analyzer(
        palvalidator::config::kDefaultCrnMasterSeed,
        config
    );
    
    auto results = analyzer.analyze(
        survivingStrategies,
        baseSecurity,
        inSampleBacktestingDates,
        oosBacktestingDates,
        theTimeFrame,
        os,
        confidenceLevel,
        numResamples,
        costModel
    );
    
    return results.getAcceptedStrategies();
}

/**
 * @brief The holdout a --holdout run reads: the settings file's reserved period, checked.
 * @param setup The settings file's contents.
 * @param config The run's configuration (security, out-of-sample range).
 * @param pipelineMode The run's pipeline mode.
 * @return The request, with the read log next to the settings file.
 * @throws std::runtime_error if the reserve is empty, is not after the out-of-sample period or
 *         goes past the data, or the pipeline does not run the bootstrap stage.
 */
palvalidator::holdout::HoldoutRequest makeHoldoutRequest(const palvalidator::SettingsModeSetup& setup,
                                                         const ValidatorConfiguration<Num>& config,
                                                         PipelineMode pipelineMode)
{
    if (pipelineMode == PipelineMode::PermutationOnly)
        throw std::runtime_error("the permutation-only pipeline runs no meta-strategy, so there is nothing to read "
                                 "the holdout for");
    if (setup.reservedStartDate.empty())
        throw std::runtime_error("the settings file " + setup.settingsFile +
                                 " has no reserved period (split.reserved is empty); make one with palsetup's reserve "
                                 "percentage or palsearch --setup --oos-end");
    const std::string& first = setup.reservedStartDate;
    const std::string& last = setup.reservedEndDate;
    if ((first.size() > 8) != (last.size() > 8))
        throw std::runtime_error("the reserved period's dates " + first + " and " + last + " are not in the same form");
    const DateRange dates = (first.size() > 8)
        ? DateRange(boost::posix_time::from_iso_string(first), boost::posix_time::from_iso_string(last))
        : DateRange(boost::gregorian::from_undelimited_string(first), boost::gregorian::from_undelimited_string(last));
    if (dates.getFirstDateTime() <= config.getOosDateRange().getLastDateTime())
        throw std::runtime_error("the reserved period starts at " + first +
                                 ", not after the out-of-sample period");
    if (dates.getLastDateTime() > config.getSecurity()->getTimeSeries()->getLastDateTime())
        throw std::runtime_error("the reserved period ends at " + last + ", after the data's last bar");
    const std::string symbol = config.getSecurity()->getSymbol();
    const std::filesystem::path readLog =
        (std::filesystem::absolute(setup.settingsFile).lexically_normal().parent_path() / (symbol + "_holdout_reads.txt"));
    return palvalidator::holdout::HoldoutRequest(dates, first, last, symbol, setup.dataContentHash, readLog);
}

// The power the holdout decision's detectable edge is stated at, before the holdout is read.
constexpr double kHoldoutDetectionPower = 0.80;

namespace
{
  /// A date range's length in years, as BackTester::getBacktestDurationYears() measures it.
  double rangeYears(const DateRange& range)
  {
    const auto seconds = (range.getLastDateTime() - range.getFirstDateTime()).total_seconds();
    return seconds > 0 ? static_cast<double>(seconds) / (365.25 * 24.0 * 3600.0) : 0.0;
  }

  std::string percentText(double fraction)
  {
    std::ostringstream os;
    os << std::fixed << std::setprecision(2) << 100.0 * fraction << "%";
    return os.str();
  }
}

/**
 * @brief The holdout decision (pal-validation-pipeline-assessment.md, section 3.1): the level-0
 *        meta-strategy, backtested once over the settings file's reserved period.
 *
 * The holdout is read only if the meta-strategy passed out of sample; otherwise it stays unread.
 * Before reading, the decision rule and its power (from the out-of-sample trades) are written,
 * and earlier reads of any of the reserved bars are listed from the read log: a repeat read is
 * still made, but reported as no longer unbiased. After reading, the read is recorded in the log.
 * @param analyzer The analyzer that analyzed the meta-strategy out of sample.
 * @param strategies The meta-strategy's strategies.
 * @param baseSecurity The security.
 * @param oosDates The out-of-sample range.
 * @param timeFrame The bars' time frame.
 * @param metaStrategyOptions The meta-strategy's options (holding periods).
 * @param sameDayExits Whether same-day exits are allowed.
 * @param holdout The reserved period and the read log.
 * @param alpha The t-test's significance level (the run's p-value threshold).
 * @param os Where the report goes.
 */
void readHoldout(const MetaStrategyAnalyzer& analyzer,
                 const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies,
                 std::shared_ptr<Security<Num>> baseSecurity,
                 const DateRange& oosDates,
                 TimeFrame::Duration timeFrame,
                 const mkc_timeseries::StrategyOptions& metaStrategyOptions,
                 bool sameDayExits,
                 const palvalidator::holdout::HoldoutRequest& holdout,
                 double alpha,
                 std::ostream& os)
{
    using namespace palvalidator::holdout;

    os << "\n" << std::string(80, '=') << "\n";
    os << "HOLDOUT (reserved period " << holdout.getFirstText() << " to " << holdout.getLastText() << ")\n";
    os << std::string(80, '=') << "\n";

    if (!analyzer.didMetaStrategyPass())
    {
        os << "Not read: the level-0 meta-strategy did not pass out of sample. The reserved period stays unread.\n";
        return;
    }

    // The decision rule and its power, stated before the holdout is read.
    const double holdoutYears = rangeYears(holdout.getDates());
    const auto oos = analyzer.backTestLevelZero(strategies, baseSecurity, oosDates, timeFrame, metaStrategyOptions,
                                                sameDayExits);
    const HoldoutPlan plan(oos.getTradeLogReturns(), oos.getTradesPerYear(), holdoutYears, alpha,
                           kHoldoutDetectionPower);
    os << "Decision rule, stated before reading: the level-0 meta-strategy (" << strategies.size()
       << " patterns), net of the run's cost model, passes if\n"
       << "  1. a one-sided t-test finds its mean trade log return above 0 at p <= " << alpha << ", and\n"
       << "  2. its annualized return is above the hurdle (the larger of the base and the stress hurdle\n"
       << "     for its holdout trades, as the meta-strategy's gates use).\n";
    os << "Out of sample: " << plan.getOosTradeCount() << " trades, " << std::fixed << std::setprecision(1)
       << plan.getTradesPerYear() << " per year, annualized return " << percentText(plan.getOosAnnualizedReturn())
       << ", hurdle " << percentText(oos.getBindingHurdle()) << ".\n";
    os << "Reserved period: " << std::setprecision(2) << holdoutYears << " years, about "
       << std::setprecision(0) << plan.getExpectedTradeCount() << " trades expected.\n";
    os.unsetf(std::ios::floatfield);
    os << std::setprecision(6);
    if (plan.isDefined())
    {
        os << "Power: the t-test detects, with probability " << percentText(plan.getPower())
           << ", an annualized edge of about " << percentText(plan.getDetectableAnnualizedReturn())
           << ". If the out-of-sample edge were the true edge, it would find it with probability about "
           << percentText(plan.getPowerAtOosEdge())
           << " (an upper estimate: the out-of-sample edge is what survived selection).\n";
    }
    else
    {
        os << "Power: not computed (too few out-of-sample trades with different returns, or fewer than 2 "
              "trades expected in the reserved period).\n";
    }

    // Earlier reads of any of the reserved bars.
    std::vector<std::string> patternTexts;
    for (const auto& strategy : strategies)
    {
        std::ostringstream text;
        LogPalPattern::LogPattern(strategy->getPalPattern(), text);
        patternTexts.push_back(text.str());
    }
    const std::string patternsHash = patternSetHash(patternTexts);
    const HoldoutReadLog readLog(holdout.getReadLogFile());
    try
    {
        const auto earlier = readLog.findEarlierReads(holdout.getSymbol(), holdout.getFirstText(),
                                                      holdout.getLastText());
        if (earlier.empty())
            os << "Earlier reads: none recorded in " << readLog.getFile().string() << ".\n";
        else
        {
            os << "\n*** WARNING: this holdout has been read before (" << earlier.size() << " time"
               << (earlier.size() == 1 ? "" : "s") << ", " << readLog.getFile().string() << "). ***\n"
               << "*** Its result is no longer an unbiased test: anything changed after an earlier read   ***\n"
               << "*** was chosen with knowledge of these bars.                                            ***\n";
            for (const auto& read : earlier)
                os << "    " << read.getTime() << ": " << read.getFirst() << " to " << read.getLast() << ", "
                   << (read.getPatternsHash() == patternsHash ? "the same patterns" : "different patterns") << ", "
                   << (read.getDataContentHash() == holdout.getDataContentHash() ? "the same data" : "different data")
                   << ", " << read.getVerdict() << "\n";
            os << "\n";
        }
    }
    catch (const std::exception& e)
    {
        os << "*** WARNING: the holdout read log cannot be read (" << e.what()
           << "); earlier reads are unknown. ***\n";
    }

    // The one read.
    const auto trades = analyzer.backTestLevelZero(strategies, baseSecurity, holdout.getDates(), timeFrame,
                                                   metaStrategyOptions, sameDayExits);
    const HoldoutDecision decision(trades.getTradeLogReturns(), trades.getYears(), trades.getBindingHurdle(), alpha);
    os << "Holdout: " << decision.getTradeCount() << " trades over " << std::fixed << std::setprecision(2)
       << decision.getYears() << " years";
    os.unsetf(std::ios::floatfield);
    os << std::setprecision(6);
    os << "; mean trade log return " << decision.getMeanLogReturn() << ", standard deviation "
       << decision.getStdDev();
    if (decision.getTStatistic())
        os << ", t = " << *decision.getTStatistic() << ", p = " << *decision.getPValue();
    os << ".\n";
    os << "Annualized return " << percentText(decision.getAnnualizedReturn()) << "; hurdles: base "
       << percentText(trades.getBaseHurdle()) << ", stress " << percentText(trades.getStressHurdle()) << ".\n";
    os << "HOLDOUT VERDICT: " << verdictText(decision.getVerdict()) << " (" << decision.getReason() << ")\n";

    try
    {
        readLog.record(HoldoutRead(localTimeNow(), holdout.getSymbol(), holdout.getDataContentHash(),
                                   holdout.getFirstText(), holdout.getLastText(), patternsHash, strategies.size(),
                                   decision.getTradeCount(), decision.getPValue(), decision.getAnnualizedReturn(),
                                   decision.getHurdle(), verdictText(decision.getVerdict())));
        os << "This read is recorded in " << readLog.getFile().string() << ".\n";
    }
    catch (const std::exception& e)
    {
        os << "*** WARNING: this read could not be recorded (" << e.what() << "). ***\n";
    }
}

// Analyze meta-strategy performance using unified PalMetaStrategy approach
template<typename Num>
void filterMetaStrategy(
    const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
    std::shared_ptr<Security<Num>> baseSecurity,
    const DateRange& backtestingDates,
    TimeFrame::Duration theTimeFrame,
    std::ostream& os,
    unsigned int numResamples,
    ValidationMethod validationMethod,
    std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> costModel,
    const DateRange& inSampleDates,
    bool performTradeLevelBootstrapping = false,
    bool sameDayExits = false,
    const mkc_timeseries::StrategyOptions& metaStrategyOptions =
        mkc_timeseries::defaultStrategyOptions,
    mkc_timeseries::SyntheticNullModel nullModel = mkc_timeseries::SyntheticNullModel::N1_MaxDestruction,
    const std::vector<std::shared_ptr<PalStrategy<Num>>>& selectionCandidates = {},
    const std::optional<palvalidator::holdout::HoldoutRequest>& holdout = std::nullopt,
    double holdoutAlpha = 0.05,
    std::ostream* holdoutReport = nullptr)
{
    const Num confidenceLevel = Num("0.95");
 
    os << "\n" << std::string(80, '=') << std::endl;
    os << "META-STRATEGY ANALYSIS" << std::endl;
    os << std::string(80, '=') << std::endl;
 
    // The meta-strategy's returns are net of the run's cost model; its hurdles are the risk-free
    // rate plus the premium, and that plus the costs once more (DESIGN.md 9.7).
    MetaStrategyAnalyzer analyzer(getRiskParameters(), confidenceLevel, numResamples,
                                  costModel,
                                  performTradeLevelBootstrapping,
                                  palvalidator::config::kDefaultCrnMasterSeed);
    analyzer.analyzeMetaStrategy(survivingStrategies, baseSecurity,
                                 backtestingDates, theTimeFrame,
                                 os, validationMethod,
                                 inSampleDates,
                                 sameDayExits,
                                 metaStrategyOptions,
                                 nullModel,
                                 selectionCandidates);
 
    os << std::string(80, '=') << std::endl;

    if (holdout)
    {
        std::ostream& report = holdoutReport ? *holdoutReport : os;
        readHoldout(analyzer, survivingStrategies, baseSecurity, backtestingDates, theTimeFrame, metaStrategyOptions,
                    sameDayExits, *holdout, holdoutAlpha, report);
        report << std::string(80, '=') << std::endl;
    }
}

// Legacy function - now delegated to PatternReporter
void writeDetailedSurvivingPatternsFile(std::shared_ptr<Security<Num>> baseSecurity,
                                        ValidationMethod method,
                                        ValidationInterface* validation,
                                        const DateRange& backtestingDates,
                                        TimeFrame::Duration theTimeFrame)
{
    auto survivingStrategies = validation->getSurvivingStrategies();
    PatternReporter::writeSurvivingPatterns(survivingStrategies, baseSecurity->getSymbol(), method);
}

// Legacy function - now delegated to PatternReporter (overloaded version)
void writeDetailedSurvivingPatternsFile(std::shared_ptr<Security<Num>> baseSecurity,
                                         ValidationMethod method,
                                         const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies,
                                         const DateRange& backtestingDates,
                                         TimeFrame::Duration theTimeFrame,
                                         const std::string& policyName,
                                         const ValidationParameters& params,
                                         const palvalidator::utils::StrategyRunOptions& runOptions)
{
    PatternReporter reporter;
    reporter.writeDetailedSurvivingPatterns(baseSecurity, method, strategies, backtestingDates, theTimeFrame,
                                            policyName, params, runOptions.getSameDayExits(),
                                            runOptions.describeExitRules());
}

// Legacy function - now delegated to PatternReporter
void writeDetailedRejectedPatternsFile(const std::string& securitySymbol,
                                       ValidationMethod method,
                                       ValidationInterface* validation,
                                       const DateRange& backtestingDates,
                                       TimeFrame::Duration theTimeFrame,
                                       const Num& pValueThreshold,
                                       std::shared_ptr<Security<Num>> baseSecurity,
                                       const std::vector<std::shared_ptr<PalStrategy<Num>>>& performanceFilteredStrategies = {})
{
    PatternReporter::writeRejectedPatterns(securitySymbol, method, validation, backtestingDates,
                                         theTimeFrame, pValueThreshold, baseSecurity, performanceFilteredStrategies);
}



// ---- Core Logic ----

// The run's trade cost model (DESIGN.md 9.7), from the settings and the in-sample bars, written
// to the bootstrap log.
std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>>
makeTradeCostModel(std::shared_ptr<ValidatorConfiguration<Num>> config, std::ostream& logStream)
{
    logStream << "\n=== Trade Cost Model ===" << std::endl;
    std::shared_ptr<const mkc_timeseries::TradeCostModel<Num>> model;
    if (g_costModelKind == palvalidator::CostModelKind::kFixedPerSide)
        model = std::make_shared<mkc_timeseries::FixedPerSideCostModel<Num>>(g_costPerSide, true);
    else
    {
        const auto& security = config->getSecurity();
        const double atr = mkc_timeseries::TickAtrCostModel<Num>::averageTrueRangeFraction(
            *security->getTimeSeries(), config->getInsampleDateRange());
        model = std::make_shared<mkc_timeseries::TickAtrCostModel<Num>>(
            mkc_timeseries::TickAtrCostModel<Num>::fromInSample(*security->getTimeSeries(),
                                                                config->getInsampleDateRange(),
                                                                security->getTick()));
        logStream << "In-sample average true range: " << atr * 100.0 << "% of the previous close ("
                  << config->getInsampleDateRange().getFirstDateTime() << " to "
                  << config->getInsampleDateRange().getLastDateTime() << ")" << std::endl;
    }
    logStream << "Model: " << model->describe() << std::endl;

    // The in-sample EDGE spread estimate, reported only: from daily bars it is reliable for spreads
    // of about 0.10% or more, and noise for one-tick markets (DESIGN.md 9.7).
    try
    {
        const auto inSample = FilterTimeSeries(*config->getSecurity()->getTimeSeries(), config->getInsampleDateRange());
        const auto edge = mkc_timeseries::EdgeSpreadEstimator::estimate(mkc_timeseries::OhlcPriceVectors(inSample));
        if (edge)
            logStream << "EDGE spread estimate (in-sample, reported only, not a cost): " << *edge * 100.0
                      << "% round trip" << std::endl;
        else
            logStream << "EDGE spread estimate (in-sample): not available" << std::endl;
    }
    catch (const std::exception& e)
    {
        logStream << "EDGE spread estimate (in-sample): not available (" << e.what() << ")" << std::endl;
    }
    logStream << "=== End Trade Cost Model ===" << std::endl;
    return model;
}

// Helper function for bootstrap analysis
void runBootstrapAnalysis(const std::vector<std::shared_ptr<PalStrategy<Num>>>& survivingStrategies,
                          std::shared_ptr<ValidatorConfiguration<Num>> config,
                          ValidationMethod validationMethod,
                          const std::string& policyName,
                          const ValidationParameters& params,
                          unsigned int numBootstrapSamples,
                          ValidationInterface* validation,
                          bool tradeLevelBootstrapping,
                          const palvalidator::utils::StrategyRunOptions& runOptions)
{
    const bool sameDayExits = runOptions.getSameDayExits();
    const mkc_timeseries::StrategyOptions metaStrategyOptions = runOptions.toStrategyOptions();

    // CRITICAL VALIDATION: Ensure OOS dates occur after in-sample dates
    const auto& inSampleRange = config->getInsampleDateRange();
    const auto& oosRange = config->getOosDateRange();
 
    if (oosRange.getFirstDateTime() <= inSampleRange.getLastDateTime())
    {
        std::ostringstream errorMsg;
        errorMsg << "FATAL ERROR: Out-of-sample date range must occur AFTER in-sample date range.\n"
                 << "  In-Sample: " << inSampleRange.getFirstDateTime() << " to " << inSampleRange.getLastDateTime() << "\n"
                 << "  Out-of-Sample: " << oosRange.getFirstDateTime() << " to " << oosRange.getLastDateTime() << "\n"
                 << "  The OOS start date (" << oosRange.getFirstDateTime() << ") must be > in-sample end date ("
                 << inSampleRange.getLastDateTime() << ")";
        throw std::invalid_argument(errorMsg.str());
    }
 
    // Create bootstrap log file and tee to both cout and file
    const std::string bootstrapPath = createBootstrapFileName(
        config->getSecurity()->getSymbol(), validationMethod, sameDayExits, params.nullModel);
    std::ofstream bootstrapFile(bootstrapPath);
    // The run's settings at the head of the log file (DESIGN.md 9.6); stdout has them in the
    // configuration summary.
    if (!params.settingsReport.empty())
        bootstrapFile << "=== Validation Settings ===\n" << params.settingsReport << "===========================\n";
    TeeStream bootlog(std::cout, bootstrapFile);
 
    bootlog << "\nApplying performance-based filtering to Monte Carlo surviving strategies..." << std::endl;
    bootlog << "Date Range Validation: OOS period (" << oosRange.getFirstDateTime() << " to "
            << oosRange.getLastDateTime() << ") occurs after in-sample period ("
            << inSampleRange.getFirstDateTime() << " to " << inSampleRange.getLastDateTime() << ")" << std::endl;
    bootlog << "Exit rules: " << runOptions.describeExitRules() << std::endl;
 
    // The trade cost model every bootstrap return is net of
    const auto costModel = makeTradeCostModel(config, bootlog);
 
    // Apply performance-based filtering to Monte Carlo surviving strategies
    auto timeFrame = config->getSecurity()->getTimeSeries()->getTimeFrame();
    auto filteredStrategies = filterSurvivingStrategiesByPerformance<Num>(
        survivingStrategies,
        config->getSecurity(),
        config->getInsampleDateRange(),
        config->getOosDateRange(),
        timeFrame,
        bootlog,
        numBootstrapSamples,
        tradeLevelBootstrapping,
        costModel
    );
 
    // Identify strategies that were filtered out due to performance criteria
    std::vector<std::shared_ptr<PalStrategy<Num>>> performanceFilteredStrategies;
    std::set<std::shared_ptr<PalStrategy<Num>>> filteredSet(filteredStrategies.begin(), filteredStrategies.end());
    for (const auto& strategy : survivingStrategies) {
        if (filteredSet.find(strategy) == filteredSet.end()) {
            performanceFilteredStrategies.push_back(strategy);
        }
    }
 
    // --holdout: its report goes to the bootstrap log and to a file of its own.
    std::ofstream holdoutFile;
    std::unique_ptr<TeeStream> holdoutReport;
    if (params.holdout)
    {
        const std::string holdoutPath = createHoldoutFileName(config->getSecurity()->getSymbol(), validationMethod,
                                                              sameDayExits, params.nullModel);
        holdoutFile.open(holdoutPath);
        if (!holdoutFile)
            throw std::runtime_error("cannot write the holdout report " + holdoutPath);
        holdoutReport = std::make_unique<TeeStream>(bootlog, holdoutFile);
        bootlog << "Holdout report: " << holdoutPath << std::endl;
    }

    if (!filteredStrategies.empty())
    {
        filterMetaStrategy<Num>(filteredStrategies,
                                config->getSecurity(),
                                config->getOosDateRange(),
                                timeFrame,
                                bootlog,
                                numBootstrapSamples,
                                validationMethod,
                                costModel,
                                config->getInsampleDateRange(),
                                tradeLevelBootstrapping,
                                sameDayExits,
                                metaStrategyOptions,
                                params.nullModel,
                                survivingStrategies,    // the permutation survivors (DESIGN.md 9.12)
                                params.holdout,
                                num::to_double(params.pValueThreshold),
                                holdoutReport.get());
    }
    else if (holdoutReport)
    {
        *holdoutReport << "\nHOLDOUT (reserved period " << params.holdout->getFirstText() << " to "
                       << params.holdout->getLastText() << ")\n"
                       << "Not read: no strategy passed the bootstrap stage. The reserved period stays unread."
                       << std::endl;
    }
 
    bootlog << "Performance filtering results: " << filteredStrategies.size() << " passed, "
            << performanceFilteredStrategies.size() << " filtered out" << std::endl;
    bootlog << "Bootstrap details written to: " << bootstrapPath << std::endl;
 
    // Write the performance-filtered surviving patterns to the basic file
    if (!filteredStrategies.empty()) {
        std::string fn = createSurvivingPatternsFileName(config->getSecurity()->getSymbol(), validationMethod, sameDayExits,
                                                     params.nullModel);
        std::ofstream survivingPatternsFile(fn);
        std::cout << "Writing surviving patterns to file: " << fn << std::endl;
 
        for (const auto& strategy : filteredStrategies)
        {
            LogPalPattern::LogPattern(strategy->getPalPattern(), survivingPatternsFile);
        }
    }
 
    // Write detailed report using filtered strategies
    if (!filteredStrategies.empty()) {
        std::cout << "Writing detailed surviving patterns report for " << filteredStrategies.size()
                  << " performance-filtered strategies..." << std::endl;
        writeDetailedSurvivingPatternsFile(config->getSecurity(), validationMethod, filteredStrategies,
                                           config->getOosDateRange(), timeFrame, policyName, params, runOptions);
    } else {
        std::cout << "No strategies passed performance filtering criteria. Skipping detailed report." << std::endl;
    }
}

// Helper function for generating reports
void generateReports(const std::vector<std::shared_ptr<PalStrategy<Num>>>& strategies,
                    ValidationInterface* validation,
                    std::shared_ptr<ValidatorConfiguration<Num>> config,
                    ValidationMethod validationMethod,
                    const ValidationParameters& params)
{
    // Rejected patterns file writing has been disabled per user request
    // The function is kept for potential future reporting functionality
}

// The power the permutation diagnostics' detectable edge is computed at.
constexpr double kDetectionPower = 0.80;

/**
 * @brief The permutation stage's diagnostics (pal-validation-pipeline-assessment.md, sections 3.6
 *        and 3.7): the tested patterns' p-values against what data with no edge gives, and the
 *        test's power by trade count.
 *
 * Each tested pattern is backtested again over the out-of-sample range, as the bootstrap stage
 * does, for its closed trades' gross log returns (the spread for the detectable edge) and its
 * trades per year; the detectable edge is compared with the pattern's profit target. Reporting
 * only: nothing is selected.
 * @param outcomes Every pattern's permutation-test outcome.
 * @param config The run's configuration (security, date ranges).
 * @param pValueThreshold The selection threshold, also the detectable edge's alpha.
 * @param stopping The sequential test's stopping rule, for each pattern's p-value distribution
 *        with no edge.
 * @param maxDraws The sequential test's cap on permutation draws.
 * @param os The stream the reports are written to.
 */
void writePermutationDiagnostics(
    const std::vector<std::pair<std::shared_ptr<PalStrategy<Num>>, mkc_timeseries::PermutationTestOutcome<Num>>>&
        outcomes,
    std::shared_ptr<ValidatorConfiguration<Num>> config, double pValueThreshold,
    const mkc_timeseries::SequentialStoppingPolicy& stopping, std::uint32_t maxDraws, std::ostream& os)
{
    using palvalidator::diagnostics::DetectableEdge;
    using palvalidator::diagnostics::PatternPower;

    const auto timeFrame = config->getSecurity()->getTimeSeries()->getTimeFrame();

    std::vector<palvalidator::diagnostics::TestedPValue> pValues;
    std::vector<PatternPower> powers;
    std::size_t untested = 0;
    for (const auto& [strategy, outcome] : outcomes)
    {
        if (!outcome.isTested())
        {
            ++untested;
            continue;
        }
        pValues.emplace_back(
            num::to_double(outcome.getPValue()),
            palvalidator::diagnostics::SequentialNullDistribution::forTestedPattern(
                stopping.getBesagCliffordExtremes(), stopping.getTargetAccepted(), stopping.getMinAcceptedAtCap(),
                maxDraws, outcome.getStopReason() == mkc_timeseries::PermutationStopReason::kBesagClifford,
                outcome.getStopReason() == mkc_timeseries::PermutationStopReason::kCap, outcome.getAccepted(),
                outcome.getDraws()));

        auto portfolio = std::make_shared<Portfolio<Num>>(strategy->getStrategyName() + " Portfolio");
        portfolio->addSecurity(config->getSecurity());
        auto clone = strategy->clone2(portfolio);
        auto backtester =
            mkc_timeseries::BackTesterFactory<Num>::backTestStrategy(clone, timeFrame, config->getOosDateRange());

        std::vector<double> tradeLogReturns;
        for (const auto& trade : backtester->getClosedTradeLevelReturns(clone.get()))
        {
            double logReturn = 0.0;
            for (const auto& r : trade.getDailyReturns())
                logReturn += std::log1p(num::to_double(r));
            tradeLogReturns.push_back(logReturn);
        }
        const double tradesPerYear = tradeLogReturns.empty() ? 0.0 : backtester->getEstimatedAnnualizedTrades();
        const DetectableEdge edge(tradeLogReturns, tradesPerYear, pValueThreshold, kDetectionPower);
        const double profitTarget = strategy->getPalPattern()->getProfitTargetAsDecimal().getAsDouble() / 100.0;
        powers.emplace_back(tradeLogReturns.size(),
                            edge.isDefined() ? std::optional<double>(edge.getPerTradeEdge()) : std::nullopt,
                            edge.isDefined() ? std::optional<double>(edge.getAnnualizedEdge()) : std::nullopt,
                            profitTarget);
    }

    palvalidator::diagnostics::PermutationPValueSummary(std::move(pValues), pValueThreshold).write(os);
    os << "\n";
    palvalidator::diagnostics::PermutationPowerSummary(std::move(powers), untested, pValueThreshold, kDetectionPower)
        .write(os);
}

// This is the common worker function that runs the validation and prints results.
// It is called by the higher-level functions AFTER the validation object has been created.
void runValidationWorker(std::unique_ptr<ValidationInterface> validation,
                         std::shared_ptr<ValidatorConfiguration<Num>> config,
                         const ValidationParameters& params,
                         ValidationMethod validationMethod,
                         const std::string& policyName,
                         unsigned int numBootstrapSamples,
                         bool partitionByFamily,
                         bool tradeLevelBootstrapping,
                         const palvalidator::utils::StrategyRunOptions& runOptions)
{
    const bool sameDayExits = runOptions.getSameDayExits();
    std::vector<std::shared_ptr<PalStrategy<Num>>> survivingStrategies;
    std::string survivorFileName;
 
    // Phase 1: Permutation Testing (if required)
    if (params.pipelineMode == PipelineMode::PermutationAndBootstrap ||
        params.pipelineMode == PipelineMode::PermutationOnly)
    {
        std::cout << "Starting Monte Carlo validation...\n" << std::endl;
 
        validation->runPermutationTests(config->getSecurity(),
            config->getPricePatterns(),
            config->getOosDateRange(),
            params.pValueThreshold,
            true, // Enable verbose logging by default
            partitionByFamily);
 
        std::cout << "\nMonte Carlo validation completed." << std::endl;

        // Every pattern's permutation-test outcome (the Unadjusted method's sequential test): the
        // per-pattern p-value file, and the counts by status. Only tested patterns were selected
        // from; the p-value of 1 given to the others is a placeholder.
        const auto outcomes = validation->getPermutationOutcomes();
        if (!outcomes.empty())
        {
            std::size_t tested = 0, belowMinimum = 0, untestable = 0, bc = 0, target = 0, cap = 0;
            unsigned long long draws = 0;
            for (const auto& entry : outcomes)
            {
                const auto& outcome = entry.second;
                tested += outcome.isTested();
                belowMinimum += outcome.getStatus() == mkc_timeseries::PermutationTestStatus::kBelowMinimum;
                untestable += outcome.getStatus() == mkc_timeseries::PermutationTestStatus::kUntestable;
                bc += outcome.getStopReason() == mkc_timeseries::PermutationStopReason::kBesagClifford;
                target += outcome.getStopReason() == mkc_timeseries::PermutationStopReason::kTarget;
                cap += outcome.getStopReason() == mkc_timeseries::PermutationStopReason::kCap;
                draws += outcome.getDraws();
            }
            std::cout << "Patterns: " << outcomes.size() << "; tested " << tested << ", below the minimum trade count "
                      << belowMinimum << " (not permuted), untestable at the cap " << untestable << std::endl;
            std::cout << "Sampling stopped by: Besag-Clifford " << bc << ", target " << target << ", cap " << cap
                      << "; permutations drawn " << draws << std::endl;
            const std::string pValueFileName = createPermutationPValuesFileName(
                config->getSecurity()->getSymbol(), validationMethod, sameDayExits, params.nullModel);
            writePermutationPValues(outcomes, pValueFileName);
            std::cout << "Per-pattern permutation p-values written to: " << pValueFileName << std::endl;

            const std::string diagnosticsFileName = createPermutationDiagnosticsFileName(
                config->getSecurity()->getSymbol(), validationMethod, sameDayExits, params.nullModel);
            std::ofstream diagnosticsFile(diagnosticsFileName);
            TeeStream diagnosticsLog(std::cout, diagnosticsFile);
            diagnosticsLog << std::endl;
            writePermutationDiagnostics(outcomes, config, num::to_double(params.pValueThreshold),
                                        params.sequentialParameters.getStoppingPolicy(),
                                        static_cast<std::uint32_t>(params.maxPermutations), diagnosticsLog);
            diagnosticsLog << std::flush;
            std::cout << "Permutation diagnostics written to: " << diagnosticsFileName << std::endl;
        }

        std::cout << "Number of surviving strategies = " << validation->getNumSurvivingStrategies() << std::endl;
 
        if (validation->getNumSurvivingStrategies() > 0)
        {
            survivingStrategies = validation->getSurvivingStrategies();
 
            // Write Monte Carlo permutation survivors to file for potential future use
            survivorFileName = createPermutationTestSurvivorsFileName(config->getSecurity()->getSymbol(),
                                                                      validationMethod, sameDayExits,
                                                                      params.nullModel);
            writePermutationTestSurvivors(survivingStrategies, survivorFileName);
            std::cout << "Monte Carlo permutation survivors written to: " << survivorFileName << std::endl;
            std::cout << "These can be used later for bootstrap-only analysis." << std::endl;
        }
        else
        {
            std::cout << "No strategies survived Monte Carlo permutation testing." << std::endl;
        }
    }
 
    // Phase 2: Load survivors (if bootstrap-only mode)
    else if (params.pipelineMode == PipelineMode::BootstrapOnly)
    {
        if (params.survivorInputFile.empty())
        {
            throw std::invalid_argument("Bootstrap-only mode requires survivor input file");
        }
 
        if (!validateSurvivorFile(params.survivorInputFile))
        {
            throw std::invalid_argument("Invalid or missing survivor file: " + params.survivorInputFile);
        }
 
        std::cout << "Loading Monte Carlo permutation survivors from: " << params.survivorInputFile << std::endl;
        survivingStrategies = loadPermutationTestSurvivors<Num>(params.survivorInputFile, config->getSecurity(),
                                                                sameDayExits, runOptions.toStrategyOptions());
        std::cout << "Loaded " << survivingStrategies.size() << " Monte Carlo surviving strategies" << std::endl;
    }
 
    // Phase 3: Bootstrap Analysis (if required)
    if (params.pipelineMode == PipelineMode::PermutationAndBootstrap ||
        params.pipelineMode == PipelineMode::BootstrapOnly)
    {
        if (!survivingStrategies.empty())
        {
            runBootstrapAnalysis(survivingStrategies, config, validationMethod,
                                 policyName, params, numBootstrapSamples, validation.get(),
                                 tradeLevelBootstrapping, runOptions);
        }
        else
        {
            std::cout << "No Monte Carlo surviving strategies available for bootstrap analysis." << std::endl;
        }
    }
 
    // Generate reports based on available data
    generateReports(survivingStrategies, validation.get(), config, validationMethod, params);
 
    std::cout << "Validation run finished." << std::endl;
}
// ---- Validation Method Specific Orchestrators ----

// Prints the exit rules a run uses: every method builds its strategies with them (DESIGN.md 9.2).
void printStrategyRunOptions(const palvalidator::utils::StrategyRunOptions& runOptions)
{
    std::cout << "Same day exits: "
              << (runOptions.getSameDayExits() ? "enabled" : "disabled") << std::endl;
    if (runOptions.isHoldingPeriodSymmetric()) {
        std::cout << "Max holding period: "
                  << runOptions.getMaxHoldingPeriodLong() << " bars (symmetric)" << std::endl;
    } else {
        std::cout << "Max holding period: long="
                  << runOptions.getMaxHoldingPeriodLong()
                  << " bars, short="
                  << runOptions.getMaxHoldingPeriodShort()
                  << " bars (asymmetric)" << std::endl;
    }
}

/**
 * @brief Warns that a method's permutation p-values still use the old counting.
 *
 * Benjamini-Hochberg, Masters and Romano-Wolf still compare the real pattern with every permutation,
 * including those on which the statistic is undefined or whose trade count is far from the real
 * pattern's, so their p-values are miscalibrated (U-shaped on real data). The Unadjusted method's
 * trade-count-matched sequential test fixes this; moving these methods to it is the follow-up listed
 * in PR #367 ("Clients still on the old counting").
 * @param methodName The method's name as printed.
 */
void printOldPermutationCountingWarning(const std::string& methodName)
{
    std::cout << "\nWARNING: " << methodName << " p-values still use the old permutation counting (every "
              << "permutation counts, including those on which the statistic is undefined or whose trade count "
              << "is far from the real pattern's). They are miscalibrated: on real data they pile up near 0 and 1. "
              << "The Unadjusted method (--method unadjusted) uses the corrected trade-count-matched test; moving "
              << methodName << " to it is the follow-up listed in PR #367 (\"Clients still on the old counting\")."
              << std::endl;
}

// Orchestrator for Masters Validation
void runValidationForMasters(std::shared_ptr<ValidatorConfiguration<Num>> config,
                             const ValidationParameters& params,
                             const std::string& policyName,
                             unsigned int numBootstrapSamples,
                             bool partitionByFamily,
                             bool tradeLevelBootstrapping,
                             const palvalidator::utils::StrategyRunOptions& runOptions)
{
    std::cout << "\nUsing Masters validation with " << policyName
              << " and " << params.permutations << " permutations." << std::endl;
    printOldPermutationCountingWarning("Masters");
    
    if (partitionByFamily) {
        std::cout << "Pattern partitioning: By detailed family (Category, SubType, Direction)" << std::endl;
    } else {
        std::cout << "Pattern partitioning: By direction only (Long vs Short)" << std::endl;
    }
    printStrategyRunOptions(runOptions);
    
    try {
        auto validation = statistics::PolicyFactory::createMastersValidation(
            policyName, params.permutations, runOptions.getSameDayExits(), runOptions.toStrategyOptions());
        runValidationWorker(std::move(validation), config, params, ValidationMethod::Masters, policyName,
                            numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, runOptions);
    } catch (const std::exception& e) {
        std::cerr << "Error creating Masters validation with policy '" << policyName << "': " << e.what() << std::endl;
        throw;
    }
}

// Orchestrator for Romano-Wolf Validation
void runValidationForRomanoWolf(std::shared_ptr<ValidatorConfiguration<Num>> config,
                               const ValidationParameters& params,
                               const std::string& policyName,
                               unsigned int numBootstrapSamples,
                               bool partitionByFamily,
                               bool tradeLevelBootstrapping,
                               const palvalidator::utils::StrategyRunOptions& runOptions)
{
    std::cout << "\nUsing Romano-Wolf validation with " << policyName
              << " and " << params.permutations << " permutations." << std::endl;
    printOldPermutationCountingWarning("Romano-Wolf");

    if (partitionByFamily) {
        std::cout << "Pattern partitioning: By detailed family (Category, SubType, Direction)" << std::endl;
    } else {
        std::cout << "Pattern partitioning: By direction only (Long vs Short)" << std::endl;
    }
    printStrategyRunOptions(runOptions);

    try {
        auto validation = statistics::PolicyFactory::createRomanoWolfValidation(
            policyName, params.permutations, runOptions.getSameDayExits(), runOptions.toStrategyOptions());
        runValidationWorker(std::move(validation), config, params, ValidationMethod::RomanoWolf, policyName,
                            numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, runOptions);
    } catch (const std::exception& e) {
        std::cerr << "Error creating Romano-Wolf validation with policy '" << policyName << "': " << e.what() << std::endl;
        throw;
    }
}

// Orchestrator for Benjamini-Hochberg Validation
void runValidationForBenjaminiHochberg(std::shared_ptr<ValidatorConfiguration<Num>> config,
                                       const ValidationParameters& params,
                                       const std::string& policyName,
                                       unsigned int numBootstrapSamples,
                                       bool partitionByFamily,
                                       bool tradeLevelBootstrapping,
                                       const palvalidator::utils::StrategyRunOptions& runOptions)
{
    std::cout << "\nUsing Benjamini-Hochberg validation with " << policyName
              << " and " << params.permutations << " permutations." << std::endl;
    printOldPermutationCountingWarning("Benjamini-Hochberg");
    
    std::cout << "[INFO] False Discovery Rate (FDR) set to: " << params.falseDiscoveryRate << std::endl;

    if (partitionByFamily) {
        std::cout << "Pattern partitioning: By detailed family (Category, SubType, Direction)" << std::endl;
    } else {
        std::cout << "Pattern partitioning: None (all patterns tested together)" << std::endl;
    }
    printStrategyRunOptions(runOptions);

    try {
        auto validation = statistics::PolicyFactory::createBenjaminiHochbergValidation(
            policyName, params.permutations, params.falseDiscoveryRate.getAsDouble(),
            runOptions.getSameDayExits(), runOptions.toStrategyOptions());
        runValidationWorker(std::move(validation), config, params, ValidationMethod::BenjaminiHochberg, policyName,
                            numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, runOptions);
    } catch (const std::exception& e) {
        std::cerr << "Error creating Benjamini-Hochberg validation with policy '" << policyName << "': " << e.what() << std::endl;
        throw;
    }
}

// Orchestrator for Unadjusted Validation
void runValidationForUnadjusted(std::shared_ptr<ValidatorConfiguration<Num>> config,
                                const ValidationParameters& params,
                                const std::string& policyName,
                                unsigned int numBootstrapSamples,
                                bool partitionByFamily,
                                bool tradeLevelBootstrapping,
                                const palvalidator::utils::StrategyRunOptions& runOptions)
{
    std::cout << "\nUsing Unadjusted validation with " << policyName
              << ", sequential permutations (" << (params.matchedPermutationDesign ? "matched" : "valid-only")
              << " design; Besag-Clifford " << params.sequentialParameters.getStoppingPolicy().getBesagCliffordExtremes()
              << ", target " << params.sequentialParameters.getStoppingPolicy().getTargetAccepted()
              << ", cap " << params.maxPermutations << " with at least "
              << params.sequentialParameters.getStoppingPolicy().getMinAcceptedAtCap() << " accepted)." << std::endl;
 
    if (partitionByFamily) {
        std::cout << "Pattern partitioning: By detailed family (Category, SubType, Direction)" << std::endl;
    }
    printStrategyRunOptions(runOptions);
 
    try {
        auto validation = params.matchedPermutationDesign
            ? statistics::PolicyFactory::createUnadjustedMatchedValidation(
                  params.maxPermutations,
                  runOptions.getSameDayExits(),
                  runOptions.toStrategyOptions(),
                  params.nullModel,
                  params.permutationSeed,
                  params.sequentialParameters)
            : statistics::PolicyFactory::createUnadjustedValidation(
                  policyName,
                  params.maxPermutations,
                  runOptions.getSameDayExits(),
                  runOptions.toStrategyOptions(),
                  params.nullModel,
                  params.permutationSeed,
                  params.sequentialParameters);
        runValidationWorker(std::move(validation), config, params, ValidationMethod::Unadjusted, policyName,
                            numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, runOptions);
    } catch (const std::exception& e) {
        std::cerr << "Error creating Unadjusted validation with policy '" << policyName
                  << "': " << e.what() << std::endl;
        throw;
    }
}

// ---- Main Application Entry Point ----

void usage()
{
    printf("Usage: PalValidator [OPTIONS] <config file>\n");
    printf("       PalValidator [OPTIONS] --settings <SYM>_settings.json [--target-multiple 0.5|1.0|2.0] [--ir FILE]\n");
    printf("Options:\n");
    printf("  --help, -h  : Display this help and exit\n");
    printf("  --version   : Display version information and exit\n");
    printf("  --bcastats  : Enable writing BCa bootstrap statistics to CSV (default: disabled)\n");
    printf("  --settings  : Settings-file mode: data, split dates, target/stop and exit rules from the\n");
    printf("                settings file palsetup or palsearch --setup wrote (instead of a config file)\n");
    printf("  --target-multiple : Settings-file mode: which Risk_Reward files to use when the settings\n");
    printf("                file records no search (default 1.0)\n");
    printf("  --ir        : Settings-file mode: the pattern file (default: the one the settings file records)\n");
    printf("  --holdout   : Settings-file mode: after the meta-strategy passes out of sample, read the\n");
    printf("                settings file's reserved period once as a final go/no-go: a one-sided t-test\n");
    printf("                on its trades at the p-value threshold, and its annualized return above the\n");
    printf("                hurdle. Each read is recorded in <SYM>_holdout_reads.txt next to the settings\n");
    printf("                file; a repeat read is reported as no longer unbiased. Needs a non-empty\n");
    printf("                reserve and a pipeline that runs the bootstrap stage.\n");
    printf("  --permutation-policy-file FILE : The permutation-test policies offered for selection, and the\n");
    printf("                default (default: PALVALIDATOR_PERMUTATION_POLICIES, else\n");
    printf("                ./permutation_test_policies.json, else the installed\n");
    printf("                <prefix>/share/palvalidator/permutation_test_policies.json, else the copy next to\n");
    printf("                the executable; built-in defaults if none is found). The old spelling\n");
    printf("                --permutation-policies is accepted with a warning until the end of step 11.\n");
    printf("  --profile NAME|FILE : A validation profile: a JSON file of the settings below (DESIGN.md 9.6).\n");
    printf("                A FILE (with '/' or ending in .json) is used as given; a NAME is looked for as\n");
    printf("                NAME.json in the working directory, ~/.config/palvalidator/profiles\n");
    printf("                ($XDG_CONFIG_HOME), <prefix>/share/palvalidator/profiles, then next to the\n");
    printf("                executable. Options come first, then the profile, then the questions.\n");
    printf("                The installed profile \"standard\" answers every question with its default.\n");
    printf("  --no-prompts  : Ask nothing: a setting the run needs that no option or profile gives is an\n");
    printf("                error (the policy is the policy file's default unless given).\n");
    printf("\nValidation settings (DESIGN.md 9.6). Each answers one question, which is then not asked;\n");
    printf("an option the run does not use (for example --false-discovery-rate with Masters) is an error.\n");
    printf("  --pipeline full|permutation-only|bootstrap-only : Pipeline mode (default full)\n");
    printf("  --survivor-file FILE      : Bootstrap-only: the Monte Carlo permutation survivors file\n");
    printf("  --permutations N          : Number of permutations (default 10000). Masters, Romano-Wolf,\n");
    printf("                BH: the fixed count. Unadjusted: given here, the cap on draws unless\n");
    printf("                --max-permutations is also given (a profile's value does not set the cap)\n");
    printf("  --p-value-threshold P     : p-value threshold, 0 < P < 1 (default 0.05)\n");
    printf("  --bootstrap-samples N     : Number of bootstrap samples (default 15000)\n");
    printf("  --bootstrap-type trade|bar : Bootstrap type (default trade)\n");
    printf("  --same-day-exits yes|no   : Same-day exits (default no)\n");
    printf("  --max-hold-long N         : Max holding period for long positions in bars, 0 = unlimited (default 8)\n");
    printf("  --max-hold-short N        : Max holding period for short positions in bars (default 8)\n");
    printf("  --max-hold N              : Both holding periods\n");
    printf("  --method masters|romano-wolf|benjamini-hochberg|unadjusted : Validation method (default unadjusted)\n");
    printf("  --false-discovery-rate Q  : Benjamini-Hochberg's false discovery rate, 0 < Q < 1 (default 0.10);\n");
    printf("                alias --fdr\n");
    printf("  --partition-by-family yes|no : Masters, Romano-Wolf, BH: partition by detailed family (default\n");
    printf("                no: by direction for Masters and Romano-Wolf, none for BH)\n");
    printf("  --permutation-policy NAME|default : The permutation-test policy, by class name (for example\n");
    printf("                RegularizedLogProfitFactorPolicy), instead of the prompt; it must be enabled\n");
    printf("                in the policy file. default: the policy file's \"default\", without the prompt.\n");
    printf("                At the prompt, Enter selects the file's \"default\"\n");
    printf("  --null-model N1|N0|N2 : The Unadjusted method's synthetic null model (how the permuted\n");
    printf("                series are shuffled): N1 (N1_MaxDestruction, the default; Masters' method, as\n");
    printf("                the other methods use) shuffles gaps and day shapes independently; N0\n");
    printf("                (N0_PairedDay) shuffles whole days; N2 (N2_BlockDays) shuffles blocks of days.\n");
    printf("                N0 and N2 are for robustness checks. Only with the Unadjusted method.\n");
    printf("  --permutation-seed N      : The Unadjusted method's permutation master seed, decimal or 0x hex\n");
    printf("                (default 0xbeefbeefc0ffee00, the bootstraps' master seed). Each strategy's\n");
    printf("                permutations come from streams keyed on it and the pattern, so the results do\n");
    printf("                not depend on the thread count or scheduling\n");
    printf("  --permutation-design matched|valid-only : The Unadjusted method's permutation design.\n");
    printf("                matched (the default): the total log return, counting only permutations\n");
    printf("                whose trade count is within --match-tolerance of the real pattern's.\n");
    printf("                valid-only: the chosen policy's statistic, counting permutations on which\n");
    printf("                it is defined\n");
    printf("  --match-tolerance T       : Matched design: the trade-count tolerance, 0 < T < 10 (default\n");
    printf("                0.25: from real/1.25 to real*1.25 trades)\n");
    printf("  --bc-extremes H           : Unadjusted: stop when H permutations are as extreme as the real\n");
    printf("                pattern (Besag-Clifford; default 10)\n");
    printf("  --target-permutations N   : Unadjusted: stop after N accepted permutations (default 1000)\n");
    printf("  --max-permutations N      : Unadjusted: the cap on permutations drawn (default 20000).\n");
    printf("                Precedence: --max-permutations, then --permutations (command line only),\n");
    printf("                then the profile's maxPermutations, then 20000\n");
    printf("  --risk-free-rate PCT      : Full and bootstrap-only: risk-free rate in %% (default 3)\n");
    printf("  --risk-premium PCT        : Full and bootstrap-only: risk premium in %% (default 5)\n");
    printf("  --cost-model tick-atr|fixed : Full and bootstrap-only: the trade cost model the bootstrap\n");
    printf("                returns are net of. tick-atr (the default): one tick on entries and time exits,\n");
    printf("                none on profit targets, stops 5%% of the in-sample average true range. fixed:\n");
    printf("                --cost-per-side on every side, profit targets exempt\n");
    printf("  --cost-per-side PCT       : With --cost-model fixed: the cost per side in %% (default 0.10)\n");
    printf("  Settings not given are asked interactively.\n");
}

int main(int argc, char **argv)
{
    // Display version information at startup
    std::cout << "PalValidator version " << palvalidator::Version::getVersion() << std::endl;

    // Flexible argument parsing: accept optional flags and a config file path
    std::string configurationFileName;
    std::optional<palvalidator::SettingsModeRequest> settingsRequest;
    std::optional<std::string> targetMultipleArg, irFileArg, policiesArg;
    // Every validation question's setting, from its option or, later, its question (DESIGN.md 9.6).
    palvalidator::ValidationSettings settings;
    // --profile NAME|FILE and --no-prompts (DESIGN.md 9.6).
    std::optional<std::string> profileArg;
    bool noPrompts = false;
    // --holdout (pal-validation-pipeline-assessment.md, section 3.1).
    bool holdoutRequested = false;
    for (int i = 1; i < argc; ++i) {
        std::string a(argv[i]);
        if (a == "--help" || a == "-h") {
            usage();
            return 0;
        }
        if (a == "--version") {
            std::cout << palvalidator::Version::getAboutString() << std::endl;
            return 0;
        }
        if (a == "--bcastats") {
            g_enableBcaStats = true;
            continue;
        }
        if (a == "--no-prompts") {
            noPrompts = true;
            continue;
        }
        if (a == "--holdout") {
            holdoutRequested = true;
            continue;
        }
        if (a == "--profile") {
            if (i + 1 >= argc) {
                std::cout << "Error: --profile needs a value." << std::endl;
                usage();
                return 1;
            }
            if (profileArg) {
                std::cout << "Error: --profile given twice; profiles are not combined." << std::endl;
                return 1;
            }
            profileArg = argv[++i];
            continue;
        }
        if (a == "--settings" || a == "--target-multiple" || a == "--ir" || a == "--permutation-policy-file" ||
            a == "--permutation-policies" || palvalidator::isValidationSettingOption(a)) {
            if (i + 1 >= argc) {
                std::cout << "Error: " << a << " needs a value." << std::endl;
                usage();
                return 1;
            }
            const std::string value(argv[++i]);
            if (a == "--settings")
                settingsRequest = palvalidator::SettingsModeRequest{value, std::nullopt, std::nullopt};
            else if (a == "--target-multiple")
                targetMultipleArg = value;
            else if (a == "--permutation-policy-file" || a == "--permutation-policies") {
                // --permutation-policies was renamed (DESIGN.md 9.6); the old spelling is accepted
                // until the end of step 11.
                if (a == "--permutation-policies")
                    std::cout << "Warning: --permutation-policies was renamed --permutation-policy-file; use "
                                 "--permutation-policy-file (the old spelling is accepted only until the end of "
                                 "step 11 of the implementation plan, DESIGN.md 9)" << std::endl;
                if (policiesArg) {
                    std::cout << "Error: --permutation-policy-file given twice." << std::endl;
                    return 1;
                }
                policiesArg = value;
            }
            else if (a == "--ir")
                irFileArg = value;
            else {
                try {
                    palvalidator::parseValidationSettingOption(a, value, settings);
                }
                catch (const palvalidator::ValidationSettingsError& e) {
                    std::cout << "Error: " << e.what() << std::endl;
                    return 1;
                }
            }
            continue;
        }
        if (a == "--policies") {
            std::cout << "Error: --policies was renamed --permutation-policies (DESIGN.md 9.3)." << std::endl;
            return 1;
        }
        if (a.rfind("--", 0) == 0) {
            std::cout << "Error: unknown option " << a << "." << std::endl;
            usage();
            return 1;
        }
        // first non-flag argument is treated as the configuration file
        if (configurationFileName.empty()) configurationFileName = a;
    }

    if (settingsRequest && !configurationFileName.empty()) {
        std::cout << "Error: give either a configuration file (" << configurationFileName
                  << ") or --settings (" << settingsRequest->settingsFile << "), not both." << std::endl;
        return 1;
    }
    if (!settingsRequest && holdoutRequested) {
        std::cout << "Error: --holdout is used only with --settings (the reserved period comes from the settings file)."
                  << std::endl;
        return 1;
    }
    if (!settingsRequest && (targetMultipleArg || irFileArg)) {
        std::cout << "Error: --target-multiple and --ir are used only with --settings." << std::endl;
        return 1;
    }
    if (targetMultipleArg && *targetMultipleArg != "0.5" && *targetMultipleArg != "1.0" &&
        *targetMultipleArg != "2.0") {
        std::cout << "Error: --target-multiple must be 0.5, 1.0 or 2.0 (got " << *targetMultipleArg << ")." << std::endl;
        return 1;
    }
    if (settingsRequest) {
        settingsRequest->targetMultiple = targetMultipleArg;
        settingsRequest->irFile = irFileArg;
    }

    if (configurationFileName.empty() && !settingsRequest) {
        usage();
        return 1;
    }

    // The validation profile (DESIGN.md 9.6): its settings come after the command line's. Found,
    // read and checked before anything else is asked.
    std::optional<palvalidator::ValidationProfile> profile;
    if (profileArg) {
        try {
            profile = palvalidator::readValidationProfile(
                palvalidator::locateProfile(*profileArg, mkc_palsetup::executableDirectory(argv[0])));
        }
        catch (const std::exception& e) {
            std::cout << "Error: " << e.what() << std::endl;
            return 1;
        }
        std::cout << profile->summaryLines();
        palvalidator::mergeSettings(settings, profile->settings);
    }

    // Initialize the policy registry with all available policies
    std::cout << "Initializing policy registry..." << std::endl;
    statistics::initializePolicyRegistry();

    // The permutation-test policy configuration: --permutation-policy-file,
    // PALVALIDATOR_PERMUTATION_POLICIES, the working directory, the installed file, the copy next to
    // the executable (DESIGN.md 9.3); built-in defaults if none.
    // A named but missing file, or a file found that does not load, is an error.
    palvalidator::PolicyConfiguration policyConfig;
    // The policies offered, the configured default (it must be offered) and --permutation-policy,
    // all checked before any prompt (DESIGN.md 8.13).
    std::vector<std::string> policyMenu;
    std::string defaultPolicy;
    std::optional<std::string> commandLinePolicy;
    try {
        policyConfig = palvalidator::loadPolicyConfiguration(
            policiesArg, mkc_palsetup::executableDirectory(argv[0]), std::cout);
        policyMenu = statistics::PolicySelector::menuPolicies(palvalidator::PolicyRegistry::getAvailablePolicies(),
                                                              &policyConfig);
        defaultPolicy = statistics::PolicySelector::defaultPolicy(policyConfig, policyMenu);
        // --permutation-policy (or the profile's permutationPolicy) default: the policy file's
        // default, without the prompt.
        if (settings.permutationPolicy.isSet())
            commandLinePolicy = *settings.permutationPolicy.value == "default"
                ? defaultPolicy
                : statistics::PolicySelector::resolvePolicyName(*settings.permutationPolicy.value, policyMenu);
    }
    catch (const std::exception& e) {
        std::cout << "Error: " << e.what() << std::endl;
        return 1;
    }

    // -- Configuration File Reading with existence check --
    // configurationFileName was populated from argv parsing above
    std::shared_ptr<ValidatorConfiguration<Num>> config;

    // Settings-file mode (DESIGN.md 9.2): the nine config fields come from the settings file.
    std::optional<palvalidator::SettingsModeSetup> settingsSetup;
    if (settingsRequest) {
        try {
            settingsSetup = palvalidator::readSettingsModeSetup(*settingsRequest);
            std::cout << "Settings file: " << settingsSetup->settingsFile << std::endl;
            std::cout << "Target multiple: " << settingsSetup->targetMultiple << " ("
                      << settingsSetup->targetMultipleSource << ")" << std::endl;
            std::cout << "IR file: " << settingsSetup->fields.irFilePath << " (" << settingsSetup->irFileSource
                      << ")" << std::endl;
            std::cout << "Data file: " << settingsSetup->fields.historicDataFilePath << " (FNV-1a 64 "
                      << settingsSetup->dataContentHash << ", as recorded)" << std::endl;
            for (const auto& warning : settingsSetup->warnings)
                std::cout << "Warning: " << warning << std::endl;
            config = palvalidator::loadSettingsModeConfiguration(*settingsSetup);
            std::cout << "Targets and stops: every pattern has the settings file's values (long "
                      << settingsSetup->longSide.target << " / " << settingsSetup->longSide.stop << ", short "
                      << settingsSetup->shortSide.target << " / " << settingsSetup->shortSide.stop << ")"
                      << std::endl;
        }
        catch (const palvalidator::SettingsModeError& e) {
            std::cout << "Settings file error: " << e.what() << std::endl;
            return 1;
        }
        catch (const SecurityAttributesFactoryException& e) {
            std::cout << "SecurityAttributesFactoryException: Error reading configuration: " << e.what() << std::endl;
            return 1;
        }
        catch (const ValidatorConfigurationException& e) {
            std::cout << "ValidatorConfigurationException thrown when reading the settings file's configuration: "
                      << e.what() << std::endl;
            return 1;
        }
    }
    else {
        // Check if configuration file exists before asking for other inputs
        if (!std::filesystem::exists(configurationFileName)) {
            std::cout << "Error: Configuration file '" << configurationFileName << "' does not exist." << std::endl;
            if (noPrompts)
                return 1;
            std::cout << "Please enter the correct configuration file path: ";
            std::getline(std::cin, configurationFileName);
        }

        // Try to read the configuration file
        ValidatorConfigurationFileReader reader(configurationFileName);
        try {
            config = reader.readConfigurationFile();
        }
        catch (const SecurityAttributesFactoryException& e) {
            std::cout << "SecurityAttributesFactoryException: Error reading configuration file: " << e.what() << std::endl;
            return 1;
        }
        catch (const ValidatorConfigurationException& e) {
            std::cout << "ValidatorConfigurationException thrown when reading configuration file: " << e.what() << std::endl;
            return 1;
        }
    }

    // -- The validation settings: each from its option, otherwise its question, in palvalidator's
    // order and words (DESIGN.md 9.6). An option the run does not use is an error, found as soon as
    // the pipeline mode and the method are known.
    // In settings mode the search's exit rules (the file's exits section) are shown in the exit
    // questions for reference only (DESIGN.md 9.2, decision 2, reversed).
    const std::optional<mkc_palsetup::TradeExitSettings> searchExits =
        settingsSetup ? settingsSetup->exits : std::nullopt;
    // --no-prompts: nothing is asked; every setting the run needs must be given.
    if (noPrompts) {
        const std::vector<std::string> missing = palvalidator::missingSettings(settings);
        if (!missing.empty()) {
            std::cout << "Error: --no-prompts: the run needs these settings, and "
                      << (profile ? "neither the options nor the profile give them" : "no option gives them (no --profile)")
                      << ":";
            for (std::size_t k = 0; k < missing.size(); ++k)
                std::cout << (k ? ", " : " ") << missing[k];
            if (missing.front() == "pipeline")
                std::cout << " (the settings each pipeline mode needs depend on it)";
            std::cout << "." << std::endl;
            return 1;
        }
    }
    try {
        palvalidator::askValidationSettings(std::cin, std::cout, settings, searchExits);
    }
    catch (const palvalidator::ValidationSettingsError& e) {
        std::cout << "Error: " << e.what() << std::endl;
        return 1;
    }

    ValidationParameters params;
    params.pipelineMode = *settings.pipeline.value;
    params.survivorInputFile = settings.survivorFile.value.value_or("");
    // Settings a mode does not use keep the values they always had there.
    params.permutations = settings.permutations.value.value_or(10000);
    params.pValueThreshold = Num(settings.pValueThreshold.value.value_or(0.05));
    params.falseDiscoveryRate = Num(settings.falseDiscoveryRate.value.value_or(0.10));
    const PipelineMode pipelineMode = params.pipelineMode;
    const bool permutationMode = palvalidator::isPermutationMode(pipelineMode);
    const unsigned int numBootstrapSamples = settings.bootstrapSamples.value.value_or(15000u);
    const bool tradeLevelBootstrapping = settings.tradeLevelBootstrapping.value.value_or(true);
    // Exit rules, used by every validation method, stage and report.
    const palvalidator::utils::StrategyRunOptions strategyRunOptions = palvalidator::strategyRunOptions(settings);
    const ValidationMethod validationMethod = *settings.method.value;
    const bool partitionByFamily = settings.partitionByFamily.value.value_or(false);

    // --holdout: the settings file's reserved period, checked now so a long run does not end in
    // an error (pal-validation-pipeline-assessment.md, section 3.1).
    if (holdoutRequested) {
        try {
            params.holdout = makeHoldoutRequest(*settingsSetup, *config, pipelineMode);
        }
        catch (const std::exception& e) {
            std::cout << "Error: --holdout: " << e.what() << std::endl;
            return 1;
        }
        std::cout << "Holdout: the reserved period " << params.holdout->getFirstText() << " to "
                  << params.holdout->getLastText()
                  << " is read once at the end, only if the level-0 meta-strategy passes out of sample; reads "
                     "are recorded in " << params.holdout->getReadLogFile().string() << std::endl;
    }

    // The permutation-test policy: --permutation-policy, else the prompt (permutation modes, when
    // interactive_mode), else the configured default (DESIGN.md 8.13).
    // A profile's policy is dropped in a mode without permutations (dropUnusedProfileSettings).
    if (!settings.permutationPolicy.isSet())
        commandLinePolicy.reset();
    std::string selectedPolicy = commandLinePolicy ? *commandLinePolicy : defaultPolicy;
    std::string selectedPolicySource = "configured default";
    if (commandLinePolicy) {
        selectedPolicySource = settings.permutationPolicy.source;
        if (*settings.permutationPolicy.value == "default")
            selectedPolicySource += settings.permutationPolicy.fromCommandLine()
                ? " default: the configured default" : ": the configured default";
    }

    // The Unadjusted method's permutation design (--permutation-design; default matched). The
    // matched design's statistic is the total log return (TotalLogReturnPolicy), not a policy
    // chosen here: the policy question is not asked, and a policy other than "default" is an error.
    const bool matchedUnadjusted = permutationMode && validationMethod == ValidationMethod::Unadjusted &&
        palvalidator::permutationDesign(settings) == palvalidator::PermutationDesign::kMatched;
    if (matchedUnadjusted) {
        if (settings.permutationPolicy.isSet() && *settings.permutationPolicy.value != "default") {
            std::cout << "Error: " << settings.permutationPolicy.source
                      << " is not used by this run: the Unadjusted method's matched permutation design (the "
                         "default) uses the total log return; give --permutation-design valid-only to choose "
                         "a policy." << std::endl;
            return 1;
        }
        selectedPolicy = "TotalLogReturnPolicy";
        selectedPolicySource = "the matched permutation design";
        std::cout << "\nPermutation-test statistic: total log return [TotalLogReturnPolicy] ("
                  << selectedPolicySource << ")" << std::endl;
    }

    if (permutationMode && !matchedUnadjusted) {
        if (commandLinePolicy) {
            std::cout << "\nPermutation-test policy: " << statistics::PolicySelector::describe(selectedPolicy)
                      << " (" << selectedPolicySource << ")" << std::endl;
        } else if (noPrompts) {
            selectedPolicySource = "configured default; --no-prompts";
            std::cout << "\nPermutation-test policy: " << statistics::PolicySelector::describe(selectedPolicy)
                      << " (" << selectedPolicySource << ")" << std::endl;
        } else if (policyConfig.getPolicySettings().interactiveMode) {
            selectedPolicy = statistics::PolicySelector::selectPolicy(
                palvalidator::PolicyRegistry::getAvailablePolicies(), &policyConfig);
            selectedPolicySource = selectedPolicy == defaultPolicy ? "prompt, the configured default" : "prompt";
        } else {
            std::cout << "\nPermutation-test policy: " << statistics::PolicySelector::describe(selectedPolicy)
                      << " (configured default; interactive_mode is off)" << std::endl;
        }

        // Display selected policy information
        try {
            auto metadata = palvalidator::PolicyRegistry::getPolicyMetadata(selectedPolicy);
            std::cout << "\nSelected Policy: " << metadata.displayName << std::endl;
            std::cout << "Description: " << metadata.description << std::endl;
            std::cout << "Category: " << metadata.category << std::endl;
            if (metadata.isExperimental) {
                std::cout << "⚠️  WARNING: This is an experimental policy!" << std::endl;
            }
        } catch (const std::exception& e) {
            std::cout << "Warning: Could not retrieve policy metadata: " << e.what() << std::endl;
        }
    }

    // The Unadjusted method's synthetic null model (--null-model; default N1_MaxDestruction). The
    // other methods always use N1_MaxDestruction, and bootstrap-only runs no permutations.
    if (permutationMode && validationMethod == ValidationMethod::Unadjusted && !settings.nullModel.isSet())
        settings.nullModel.set(mkc_timeseries::SyntheticNullModel::N1_MaxDestruction, "default");
    params.nullModel = settings.nullModel.value.value_or(mkc_timeseries::SyntheticNullModel::N1_MaxDestruction);

    // The Unadjusted method's permutation seed (--permutation-seed; default the master seed the
    // bootstraps use): its permutations do not depend on the thread count or scheduling (DESIGN.md 8.9).
    if (permutationMode && validationMethod == ValidationMethod::Unadjusted && !settings.permutationSeed.isSet())
        settings.permutationSeed.set(palvalidator::config::kDefaultCrnMasterSeed, "default");
    if (permutationMode && validationMethod == ValidationMethod::Unadjusted)
        params.permutationSeed = settings.permutationSeed.value;

    // The Unadjusted method's sequential permutation test: the design, the matching tolerance and
    // the stopping rule (Besag-Clifford count, target) and the cap (sequentialPermutationCap).
    params.maxPermutations = palvalidator::sequentialPermutationCap(settings);
    params.matchedPermutationDesign =
        palvalidator::permutationDesign(settings) == palvalidator::PermutationDesign::kMatched;
    try {
        params.sequentialParameters = mkc_timeseries::SequentialTestParameters(
            settings.matchTolerance.value.value_or(0.25),
            settings.besagCliffordExtremes.value.value_or(10u),
            settings.targetPermutations.value.value_or(1000u));
    }
    catch (const std::invalid_argument&) {
        std::cout << "Error: the target number of permutations (--target-permutations, "
                  << settings.targetPermutations.value.value_or(1000u)
                  << ") must be at least the Besag-Clifford count (--bc-extremes, "
                  << settings.besagCliffordExtremes.value.value_or(10u) << ")." << std::endl;
        return 1;
    }

    // Risk parameters, asked in the bootstrap modes only: only the meta-strategy uses them
    // (DESIGN.md 9.6, decision 6).
    palvalidator::askRiskSettings(std::cin, std::cout, settings);
    g_riskParameters = palvalidator::riskParameters(settings);
    g_costModelKind = palvalidator::costModelKind(settings);
    g_costPerSide = palvalidator::costPerSideFraction(settings);

    // -- Summary --
    // The profile, then each validation setting with its source in parentheses: its option,
    // "profile", "prompt", "prompt, default" (Enter). The same lines head the detailed
    // surviving-patterns report and the bootstrap log (DESIGN.md 9.6).
    const std::string profileLines = palvalidator::profileReportLines(profile ? profile->summaryLines() : "");
    const std::string settingsLines = palvalidator::settingsReportLines(
        settings, {statistics::PolicySelector::describe(selectedPolicy) + " (" + selectedPolicySource + ")",
                   searchExits, palvalidator::config::kDefaultCrnMasterSeed});
    params.settingsReport = profileLines + settingsLines;
    std::cout << "\n=== Configuration Summary ===" << std::endl;
    std::cout << profileLines;
    if (settingsSetup) {
        std::cout << "Settings File: " << settingsSetup->settingsFile << std::endl;
        std::cout << "Target Multiple: " << settingsSetup->targetMultiple << " ("
                  << settingsSetup->targetMultipleSource << ")" << std::endl;
        std::cout << "IR File: " << settingsSetup->fields.irFilePath << " (" << settingsSetup->irFileSource
                  << ")" << std::endl;
        std::cout << "Data File Hash (FNV-1a 64): " << settingsSetup->dataContentHash << std::endl;
    }
    std::cout << "Security Ticker: " << config->getSecurity()->getSymbol() << std::endl;
    std::cout << "In-Sample Range: " << config->getInsampleDateRange().getFirstDateTime()
              << " to " << config->getInsampleDateRange().getLastDateTime() << std::endl;
    std::cout << settingsLines;
    std::cout << "=============================" << std::endl;

    // Record start time for validation pipeline
    auto validationStartTime = std::chrono::steady_clock::now();
    std::cout << "\nStarting validation pipeline..." << std::endl;

    // -- Top-level dispatch based on the VALIDATION METHOD --
    try {
        switch (validationMethod)
        {
            case ValidationMethod::Masters:
                runValidationForMasters(config, params, selectedPolicy, numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, strategyRunOptions);
                break;
            case ValidationMethod::RomanoWolf:
                runValidationForRomanoWolf(config, params, selectedPolicy, numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, strategyRunOptions);
                break;
            case ValidationMethod::BenjaminiHochberg:
                runValidationForBenjaminiHochberg(config, params, selectedPolicy, numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, strategyRunOptions);
                break;
            case ValidationMethod::Unadjusted:
                runValidationForUnadjusted(config, params, selectedPolicy, numBootstrapSamples, partitionByFamily, tradeLevelBootstrapping, strategyRunOptions);
                break;
        }
    } catch (const std::exception& e) {
        std::cerr << "Validation failed: " << e.what() << std::endl;
        return 1;
    }

    // Record end time and calculate elapsed time
    auto validationEndTime = std::chrono::steady_clock::now();
    auto elapsedTime = std::chrono::duration_cast<std::chrono::seconds>(validationEndTime - validationStartTime);

    // Convert to hours, minutes, seconds
    auto hours = std::chrono::duration_cast<std::chrono::hours>(elapsedTime);
    auto minutes = std::chrono::duration_cast<std::chrono::minutes>(elapsedTime - hours);
    auto seconds = elapsedTime - hours - minutes;

    // Display elapsed time in HH:MM:SS format
    std::cout << "\nValidation pipeline completed." << std::endl;
    std::cout << "Total elapsed time: "
              << std::setfill('0') << std::setw(2) << hours.count() << ":"
              << std::setfill('0') << std::setw(2) << minutes.count() << ":"
              << std::setfill('0') << std::setw(2) << seconds.count() << std::endl;

    return 0;
}

