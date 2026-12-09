// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file main.cpp
 *
 * @brief Entry point for the palholdinganalysis tool.
 *
 * The current build implements:
 *   - Trajectory extraction (per-pattern backtests at HP=max_hp,
 *     harvest of MFE/MAE trajectories).
 *   - Decay analysis (conditional expected P&L curve and HP recommendation).
 *   - OOS validation (per-pattern backtests at baseline and recommended HP,
 *     composed into per-direction paired daily metastrategy series).
 *   - Bootstrap inference (BCa with sensitivity scan, supplementary statistics).
 *   - Final report (markdown report.md, validation CSVs, run metadata).
 *
 * Single-threaded throughout. Parallelization is added in a later sub-phase.
 *
 * Usage:
 *   palholdinganalysis --config <full-validation-config.cfg> \
 *                      --output-dir <results/> \
 *                      [--max-hp 20] \
 *                      [--baseline-hp 8] \
 *                      [--num-resamples 2000] \
 *                      [--confidence-level 0.95] \
 *                      [--seed N] \
 *                      [--dump-trajectories] \
 *                      [--weight-by-edge]
 */

#include <iostream>
#include <fstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <filesystem>
#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

#include <boost/program_options.hpp>

#include "ValidatorConfiguration.h"
#include "TrajectoryExtractor.h"
#include "DecayAnalyzer.h"
#include "ValidationOrchestrator.h"
#include "MetastrategyComposer.h"
#include "ValidationBootstrap.h"
#include "ReportWriter.h"

namespace po = boost::program_options;

namespace
{
  /**
   * @class CliOptions
   * @brief Parsed command-line arguments. Constructed by parseCommandLine.
   */
  class CliOptions
  {
  public:
    CliOptions(std::string configPath,
               std::string outputDir,
               unsigned int maxHoldingPeriod,
               unsigned int baselineHoldingPeriod,
               unsigned int numResamples,
               double confidenceLevel,
               unsigned int blockLengthOverride,
               uint64_t seed,
               bool dumpTrajectories,
               bool weightByEdge,
               double plateauThresholdFraction,
               unsigned int plateauSustainmentBars)
      : mConfigPath(std::move(configPath)),
        mOutputDir(std::move(outputDir)),
        mMaxHoldingPeriod(maxHoldingPeriod),
        mBaselineHoldingPeriod(baselineHoldingPeriod),
        mNumResamples(numResamples),
        mConfidenceLevel(confidenceLevel),
        mBlockLengthOverride(blockLengthOverride),
        mSeed(seed),
        mDumpTrajectories(dumpTrajectories),
        mWeightByEdge(weightByEdge),
        mPlateauThresholdFraction(plateauThresholdFraction),
        mPlateauSustainmentBars(plateauSustainmentBars)
    {}

    const std::string& getConfigPath()              const { return mConfigPath; }
    const std::string& getOutputDir()               const { return mOutputDir; }
    unsigned int       getMaxHoldingPeriod()        const { return mMaxHoldingPeriod; }
    unsigned int       getBaselineHoldingPeriod()   const { return mBaselineHoldingPeriod; }
    unsigned int       getNumResamples()            const { return mNumResamples; }
    double             getConfidenceLevel()         const { return mConfidenceLevel; }
    unsigned int       getBlockLengthOverride()     const { return mBlockLengthOverride; }
    uint64_t           getSeed()                    const { return mSeed; }
    bool               getDumpTrajectories()        const { return mDumpTrajectories; }
    bool               getWeightByEdge()            const { return mWeightByEdge; }
    double             getPlateauThresholdFraction() const { return mPlateauThresholdFraction; }
    unsigned int       getPlateauSustainmentBars()  const { return mPlateauSustainmentBars; }

  private:
    std::string  mConfigPath;
    std::string  mOutputDir;
    unsigned int mMaxHoldingPeriod;
    unsigned int mBaselineHoldingPeriod;
    unsigned int mNumResamples;
    double       mConfidenceLevel;
    unsigned int mBlockLengthOverride;
    uint64_t     mSeed;
    bool         mDumpTrajectories;
    bool         mWeightByEdge;
    double       mPlateauThresholdFraction;
    unsigned int mPlateauSustainmentBars;
  };

  CliOptions parseCommandLine(int argc, char** argv)
  {
    std::string  configPath;
    std::string  outputDir;
    unsigned int maxHoldingPeriod         = 20;
    unsigned int baselineHoldingPeriod    = 8;
    unsigned int numResamples             = 2000;
    double       confidenceLevel          = 0.95;
    unsigned int blockLengthOverride      = 0;
    uint64_t     seed                     = 0;
    bool         dumpTrajectories         = false;
    bool         weightByEdge             = false;
    double       plateauThresholdFraction = 0.75;
    unsigned int plateauSustainmentBars   = 3;

    po::options_description desc("palholdinganalysis options");
    desc.add_options()
      ("help,h", "Show this help message")
      ("config",            po::value<std::string>(&configPath)->required(),
                            "Path to the validator configuration file")
      ("output-dir",        po::value<std::string>(&outputDir),
                            "Directory for output files. Default: <ticker>_holdinganalysis_<timestamp>/")
      ("max-hp",            po::value<unsigned int>(&maxHoldingPeriod)->default_value(20),
                            "Maximum holding period for unconstrained replay (default: 20)")
      ("baseline-hp",       po::value<unsigned int>(&baselineHoldingPeriod)->default_value(8),
                            "Baseline holding period for OOS validation comparison (default: 8)")
      ("num-resamples",     po::value<unsigned int>(&numResamples)->default_value(2000),
                            "Number of bootstrap resamples (default: 2000)")
      ("confidence-level",  po::value<double>(&confidenceLevel)->default_value(0.95),
                            "BCa confidence level (default: 0.95)")
      ("block-length",      po::value<unsigned int>(&blockLengthOverride)->default_value(0),
                            "Override bootstrap block length; 0 = auto-select (default: 0)")
      ("seed",              po::value<uint64_t>(&seed)->default_value(0),
                            "RNG seed; 0 = derive from clock (default: 0)")
      ("dump-trajectories", po::bool_switch(&dumpTrajectories),
                            "Write per-bar trajectory CSV to output dir")
      ("weight-by-edge",    po::bool_switch(&weightByEdge),
                            "Weight trajectories in decay analysis by short-window win rate")
      ("plateau-threshold", po::value<double>(&plateauThresholdFraction)->default_value(0.75),
                            "Plateau-end rule threshold as a fraction of bar-2 conditional E[PnL]. "
                            "A bar's cond E[PnL] dropping below threshold * cond_E[bar 2] "
                            "and staying below for plateau-sustainment bars signals a structural "
                            "break (default: 0.75 = 25% drop)")
      ("plateau-sustainment", po::value<unsigned int>(&plateauSustainmentBars)->default_value(3),
                            "Number of consecutive bars below threshold required to confirm a "
                            "structural break (default: 3)");

    po::variables_map vm;
    try
    {
      po::store(po::parse_command_line(argc, argv, desc), vm);

      if (vm.count("help"))
      {
        std::cout << desc << "\n";
        std::exit(0);
      }

      po::notify(vm);
    }
    catch (const po::error& e)
    {
      std::cerr << "Error: " << e.what() << "\n\n" << desc << "\n";
      std::exit(2);
    }

    return CliOptions(std::move(configPath),
                      std::move(outputDir),
                      maxHoldingPeriod,
                      baselineHoldingPeriod,
                      numResamples,
                      confidenceLevel,
                      blockLengthOverride,
                      seed,
                      dumpTrajectories,
                      weightByEdge,
                      plateauThresholdFraction,
                      plateauSustainmentBars);
  }

  void ensureOutputDirExists(const std::string& path)
  {
    std::filesystem::path p(path);
    if (!std::filesystem::exists(p))
    {
      std::filesystem::create_directories(p);
    }
    else if (!std::filesystem::is_directory(p))
    {
      throw std::runtime_error("Output path exists but is not a directory: " + path);
    }
  }

  /**
   * Build the default output directory name from a ticker symbol and the
   * current local time. Form: <ticker>_holdinganalysis_YYYYMMDD_HHMMSS/
   *
   * The timestamp ensures repeated runs don't overwrite earlier results.
   * Users who want a stable directory can pass --output-dir explicitly.
   */
  std::string makeDefaultOutputDir(const std::string& ticker)
  {
    using std::chrono::system_clock;
    auto now = system_clock::to_time_t(system_clock::now());
    std::tm localTm{};
#ifdef _WIN32
    localtime_s(&localTm, &now);
#else
    localtime_r(&now, &localTm);
#endif

    std::ostringstream oss;
    oss << ticker
        << "_holdinganalysis_"
        << std::put_time(&localTm, "%Y%m%d_%H%M%S");
    return oss.str();
  }
}

int main(int argc, char** argv)
{
  using namespace palholdinganalysis;

  try
  {
    CliOptions opts = parseCommandLine(argc, argv);

    // Load the validator configuration. This parses the IR file, reads the
    // historical data, and assembles the security plus DateRange pair. We
    // do this before resolving the output directory because the default
    // directory name is derived from the configured ticker symbol.
    mkc_timeseries::ValidatorConfigurationFileReader reader(opts.getConfigPath());
    auto config = reader.readConfigurationFile();

    // Resolve the effective output directory: explicit --output-dir wins;
    // otherwise synthesize <ticker>_holdinganalysis_<timestamp>/.
    std::string effectiveOutputDir = opts.getOutputDir();
    if (effectiveOutputDir.empty())
    {
      effectiveOutputDir = makeDefaultOutputDir(config->getSecurity()->getSymbol());
    }
    ensureOutputDirExists(effectiveOutputDir);

    std::cout << "palholdinganalysis (trajectory extraction)\n\n";
    std::cout << "Inputs:\n";
    std::cout << "  config:           " << opts.getConfigPath()  << "\n";
    std::cout << "  output-dir:       " << effectiveOutputDir   << "\n";
    std::cout << "  max-hp:           " << opts.getMaxHoldingPeriod() << "\n";
    std::cout << "  dump-trajectories: " << (opts.getDumpTrajectories() ? "yes" : "no") << "\n\n";

    // Run the extractor.
    TrajectoryExtractionRequest request(config, opts.getMaxHoldingPeriod());
    TrajectoryExtractor extractor(request, std::cout);
    TrajectoryExtractionResult result = extractor.extract();

    // Optional: dump trajectories to CSV for inspection.
    if (opts.getDumpTrajectories())
    {
      const std::string longCsv  = effectiveOutputDir + "/trajectories_long.csv";
      const std::string shortCsv = effectiveOutputDir + "/trajectories_short.csv";

      std::cout << "\nWriting trajectory dumps...\n";
      writeTrajectoryPoolCsv(result.getLongPool(),  longCsv);
      writeTrajectoryPoolCsv(result.getShortPool(), shortCsv);
      std::cout << "  " << longCsv  << "\n";
      std::cout << "  " << shortCsv << "\n";
    }

    // ----------------------------------------------------------------
    // Decay analysis: per-direction conditional expected P&L curves
    // and recommended holding period.
    // ----------------------------------------------------------------

    std::cout << "\n=== Long decay analysis ===\n";
    DecayAnalysisRequest longRequest(
        result.getLongPool(),
        opts.getMaxHoldingPeriod(),
        opts.getWeightByEdge(),
        /*numEdgeBuckets*/ 3,
        opts.getPlateauThresholdFraction(),
        opts.getPlateauSustainmentBars());
    DecayAnalyzer longAnalyzer(longRequest, std::cout);
    DecayAnalysisResult longResult = longAnalyzer.analyze();

    std::cout << "\n=== Short decay analysis ===\n";
    DecayAnalysisRequest shortRequest(
        result.getShortPool(),
        opts.getMaxHoldingPeriod(),
        opts.getWeightByEdge(),
        /*numEdgeBuckets*/ 3,
        opts.getPlateauThresholdFraction(),
        opts.getPlateauSustainmentBars());
    DecayAnalyzer shortAnalyzer(shortRequest, std::cout);
    DecayAnalysisResult shortResult = shortAnalyzer.analyze();

    // Always emit the decay-curve CSVs — they're small and inspectable.
    {
      const std::string longCsv  = effectiveOutputDir + "/decay_curve_long.csv";
      const std::string shortCsv = effectiveOutputDir + "/decay_curve_short.csv";
      std::cout << "\nWriting decay curve CSVs...\n";
      writeDecayAnalysisResultCsv(longResult,  longCsv);
      writeDecayAnalysisResultCsv(shortResult, shortCsv);
      std::cout << "  " << longCsv  << "\n";
      std::cout << "  " << shortCsv << "\n";
    }

    std::cout << "\n=== Recommendations ===\n";
    std::cout << "  Long  HP: " << longResult.getRecommendedHoldingPeriod()
              << (longResult.isAtBoundary() ? " (at boundary)" : "") << "\n";
    std::cout << "  Short HP: " << shortResult.getRecommendedHoldingPeriod()
              << (shortResult.isAtBoundary() ? " (at boundary)" : "") << "\n";

    // ----------------------------------------------------------------
    // OOS validation: per-direction paired daily metastrategy series.
    // Runs per-pattern OOS backtests at the baseline HP and at each
    // direction's recommended HP, composes per-direction daily
    // metastrategy series, and pairs them by date.
    //
    // Bootstrap inference and the final report are added in the
    // next sub-phase. This sub-phase stops at producing the paired
    // daily series CSVs as an inspectable checkpoint.
    // ----------------------------------------------------------------

    std::cout << "\n=== OOS validation ===\n";
    // The OOS returns are net of palvalidator's default trade cost model,
    // estimated in-sample (DESIGN.md 9.7).
    const auto costModel = std::make_shared<mkc_timeseries::TickAtrCostModel<Decimal>>(
        mkc_timeseries::TickAtrCostModel<Decimal>::fromInSample(
            *config->getSecurity()->getTimeSeries(),
            config->getInsampleDateRange(),
            config->getSecurity()->getTick()));
    std::cout << "Trade costs: " << costModel->describe() << "\n";
    ValidationRequest validationRequest(
        config,
        opts.getBaselineHoldingPeriod(),
        longResult.getRecommendedHoldingPeriod(),
        shortResult.getRecommendedHoldingPeriod(),
        costModel);
    ValidationOrchestrator orchestrator(validationRequest, std::cout);
    ValidationResult validationResult = orchestrator.run();

    {
      const std::string longCsv  = effectiveOutputDir + "/metastrategy_returns_long.csv";
      const std::string shortCsv = effectiveOutputDir + "/metastrategy_returns_short.csv";
      std::cout << "\nWriting paired daily metastrategy series CSVs...\n";
      writePairedSeriesCsv(validationResult.getLongPairedSeries(),  longCsv);
      writePairedSeriesCsv(validationResult.getShortPairedSeries(), shortCsv);
      std::cout << "  " << longCsv  << "\n";
      std::cout << "  " << shortCsv << "\n";
    }

    // ----------------------------------------------------------------
    // Bootstrap inference: BCa with sensitivity scan and supplementary
    // statistics, per direction. Per the design Section 6.3, the block
    // length is auto-selected from the baseline series with maxL=30,
    // and the L sensitivity scan repeats the primary statistic at L/2
    // and 2L. Supplementary statistics (PF ratio, arithmetic mean) run
    // at L_auto only.
    // ----------------------------------------------------------------

    std::cout << "\n=== Long bootstrap inference ===\n";
    ValidationBootstrapRequest longBootRequest(
        validationResult.getLongPairedSeries(),
        opts.getNumResamples(),
        opts.getConfidenceLevel(),
        opts.getBlockLengthOverride(),
        /*blockLengthMaxCap*/ 30,
        opts.getSeed());
    ValidationBootstrap longBootstrap(longBootRequest, std::cout);
    ValidationBootstrapResult longBootResult = longBootstrap.run();

    std::cout << "\n=== Short bootstrap inference ===\n";
    ValidationBootstrapRequest shortBootRequest(
        validationResult.getShortPairedSeries(),
        opts.getNumResamples(),
        opts.getConfidenceLevel(),
        opts.getBlockLengthOverride(),
        /*blockLengthMaxCap*/ 30,
        opts.getSeed());
    ValidationBootstrap shortBootstrap(shortBootRequest, std::cout);
    ValidationBootstrapResult shortBootResult = shortBootstrap.run();

    // ----------------------------------------------------------------
    // Final outputs: validation CSVs, run metadata, and the markdown report.
    // ----------------------------------------------------------------

    {
      const std::string longCsv  = effectiveOutputDir + "/validation_long.csv";
      const std::string shortCsv = effectiveOutputDir + "/validation_short.csv";
      std::cout << "\nWriting validation CSVs...\n";
      writeValidationCsv(longBootResult,  longCsv);
      writeValidationCsv(shortBootResult, shortCsv);
      std::cout << "  " << longCsv  << "\n";
      std::cout << "  " << shortCsv << "\n";
    }

    const std::string tickerSymbol = config->getSecurity()->getSymbol();
    ReportInputs reportInputs(
        opts.getConfigPath(),
        effectiveOutputDir,
        tickerSymbol,
        opts.getMaxHoldingPeriod(),
        opts.getBaselineHoldingPeriod(),
        longResult,
        shortResult,
        validationResult,
        longBootResult,
        shortBootResult,
        opts.getNumResamples(),
        opts.getConfidenceLevel(),
        opts.getSeed());

    {
      const std::string metadataPath = effectiveOutputDir + "/run_metadata.json";
      std::cout << "\nWriting run metadata...\n";
      writeRunMetadata(reportInputs, metadataPath);
      std::cout << "  " << metadataPath << "\n";
    }

    {
      const std::string reportPath = effectiveOutputDir + "/report.md";
      std::cout << "\nWriting report...\n";
      writeReport(reportInputs, reportPath);
      std::cout << "  " << reportPath << "\n";
    }

    std::cout << "\nDone.\n";
    return 0;
  }
  catch (const std::exception& e)
  {
    std::cerr << "Error: " << e.what() << "\n";
    return 1;
  }
}
