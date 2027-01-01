// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//

/**
 * @file PALMonteCarloValidation.h
 * @brief Monte Carlo permutation test framework for PAL strategy validation.
 *
 * Provides the base class PALMonteCarloValidationBase and concrete
 * implementations PALMonteCarloValidation and PALMCPTValidation for
 * assessing strategy significance via permuted market data.
 */

#ifndef __PAL_MONTE_CARLO_VALIDATION_H
#define __PAL_MONTE_CARLO_VALIDATION_H 1

#include <string>
#include <list>
#include <sstream>
#include <thread>
#include <fstream>
#include <ctime>
#include <boost/date_time.hpp>
#include <tuple>
#include <type_traits>  // for std::is_same
#include <utility>      // for std::declval
#include <cstdint>
#include <optional>
#include <vector>
#include "number.h"
#include "DecimalConstants.h"
#include "PalStrategy.h"
#include "BackTester.h"
#include "MonteCarloPermutationTest.h"
#include "PalAst.h"
#include "PermutationTestResultPolicy.h"
#include "PermutationTestOutcome.h"
#include "MultipleTestingCorrection.h"
#include "PermutationStatisticsCollector.h"
#include "PermutationTestSubject.h"
#include "runner.hpp"
#include "LogPalPattern.h"

namespace mkc_timeseries
{
  using boost::gregorian::date;
  using std::list;
  using std::shared_ptr;

  /// @brief Exception thrown when PALMonteCarloValidation encounters an error.
  class PALMonteCarloValidationException : public std::runtime_error
  {
  public:
    PALMonteCarloValidationException(const std::string msg)
      : std::runtime_error(msg)
    {}

    ~PALMonteCarloValidationException()
    {}
  };

  // Base class: parameter-driven Monte Carlo validation
  /*!
   * @class PALMonteCarloValidationBase
   * @brief Base class for parameter-driven Monte Carlo validation of trading strategies.
   *
   * This class provides the fundamental interface and common functionalities for
   * performing Monte Carlo permutation tests to assess the validity of trading strategies.
   * It is designed to be subclassed by concrete implementations that define the
   * specific testing procedures.
   *
   * @tparam Decimal The numeric type used for calculations (e.g., double, mpfr).
   * @tparam McptType The type of Monte Carlo Permutation Test to be used (e.g., OriginalMCPT).
   * @tparam _StrategySelection A template template parameter for the strategy selection policy
   * class, which manages and filters strategies based on test results.
   */
  template <class Decimal,
            typename McptType,
            template <typename> class _StrategySelection>
  class PALMonteCarloValidationBase
  {
  public:
     /*! @brief Iterator type for accessing surviving strategies. */
    using SurvivingStrategiesIterator =
      typename _StrategySelection<Decimal>::ConstSurvivingStrategiesIterator;

    /*!
     * @brief Constructs the PALMonteCarloValidationBase.
     * @param numPermutations The number of permutations to be performed in the Monte Carlo tests.
     * Must be a positive value.
     * @throw std::invalid_argument if numPermutations is zero.
     */
    explicit PALMonteCarloValidationBase(unsigned long numPermutations)
      : mNumPermutations(numPermutations),
        mStrategySelectionPolicy()
    {
      if (mNumPermutations == 0)
        throw std::invalid_argument("Number of permutations must be positive");
    }

    /*!
     * @brief Constructs the PALMonteCarloValidationBase with additional arguments for strategy selection policy.
     * @param numPermutations The number of permutations to be performed in the Monte Carlo tests.
     * Must be a positive value.
     * @param args Additional arguments to be forwarded to the strategy selection policy constructor.
     * @throw std::invalid_argument if numPermutations is zero.
     */
    template<typename... Args>
    explicit PALMonteCarloValidationBase(unsigned long numPermutations, Args&&... args)
      : mNumPermutations(numPermutations),
        mStrategySelectionPolicy(std::forward<Args>(args)...)
    {
      if (mNumPermutations == 0)
        throw std::invalid_argument("Number of permutations must be positive");
    }

    PALMonteCarloValidationBase(const PALMonteCarloValidationBase&) = default;
    PALMonteCarloValidationBase& operator=(const PALMonteCarloValidationBase&) = default;
    virtual ~PALMonteCarloValidationBase() = default;

    /*!
     * @brief Pure virtual method to run permutation tests.
     *
     * Concrete derived classes must implement this method to perform the actual
     * permutation tests on the given security data, set of trading patterns (strategies),
     * and over the specified date range.
     *
     * @param baseSecurity A shared pointer to the security on which strategies will be tested.
     * @param patterns A pointer to the PriceActionLabSystem containing the trading patterns to validate.
     * @param dateRange The date range for which the permutation tests should be run.
     */
    virtual void runPermutationTests(shared_ptr<Security<Decimal>> baseSecurity,
        std::shared_ptr<PriceActionLabSystem> patterns,
        const DateRange& dateRange,
        const Decimal& pValueSignificanceLevel =
        DecimalConstants<Decimal>::SignificantPValue,
        bool verbose = false,
        bool partitionByFamily = false) = 0;

    /*!
     * @brief Gets an iterator to the beginning of the list of surviving strategies.
     *
     * Surviving strategies are those that pass the Monte Carlo validation criteria.
     * This method should be called after runPermutationTests().
     *
     * @return A const iterator pointing to the first surviving strategy.
     */
    SurvivingStrategiesIterator beginSurvivingStrategies() const
    {
      return mStrategySelectionPolicy.beginSurvivingStrategies();
    }

    /*!
     * @brief Gets an iterator to the end of the list of surviving strategies.
     *
     * This method should be called after runPermutationTests().
     *
     * @return A const iterator pointing past the last surviving strategy.
     */
    SurvivingStrategiesIterator endSurvivingStrategies() const
    {
      return mStrategySelectionPolicy.endSurvivingStrategies();
    }

    /*!
     * @brief Gets the number of strategies that survived the validation process.
     *
     * This method should be called after runPermutationTests().
     *
     * @return The total count of surviving strategies.
     */
    unsigned long getNumSurvivingStrategies() const
    {
      return static_cast<unsigned long>(mStrategySelectionPolicy.getNumSurvivingStrategies());
    }

  protected:
    unsigned long                 mNumPermutations;
    _StrategySelection<Decimal>   mStrategySelectionPolicy;
  };

  /*!
   * @class PALMonteCarloValidation
   * @brief A concrete implementation of Monte Carlo validation for trading strategies.
   *
   * This class extends PALMonteCarloValidationBase to provide a specific methodology
   * for running permutation tests. It handles data preparation, executes backtests
   * for each strategy, performs Monte Carlo Permutation Tests (MCPT) potentially in parallel,
   * and applies multiple testing corrections.
   *
   * @tparam Decimal The numeric type used for calculations (e.g., double, mpfr).
   * @tparam McptType The type of Monte Carlo Permutation Test to be used (e.g., OriginalMCPT).
   * It must have a `ResultType` typedef and a `runPermutationTest()` method.
   * @tparam _StrategySelection A template template parameter for the strategy selection policy
   * class (e.g., UnadjustedPValueStrategySelection).
   * @tparam Executor The type of parallel executor to use for running tests.
   * Defaults to concurrency::StdAsyncExecutor.
   */
  template <class Decimal,
            typename McptType,
            template <typename> class _StrategySelection,
            typename Executor = concurrency::StdAsyncExecutor>
  class PALMonteCarloValidation
    : public PALMonteCarloValidationBase<Decimal, McptType, _StrategySelection>
  {
    using Base = PALMonteCarloValidationBase<Decimal, McptType, _StrategySelection>;
    using StrategyPtr = std::shared_ptr<PalStrategy<Decimal>>;
    using ResultType  = typename McptType::ResultType;


  private:
    // SFINAE helper to check if McptType supports observer pattern
    template<typename T>
    static auto test_observer_support(int) -> decltype(
        std::declval<T>().attach(std::declval<PermutationTestObserver<Decimal>*>()),
        std::declval<T>().detach(std::declval<PermutationTestObserver<Decimal>*>()),
        std::true_type{}
    );
    
    template<typename T>
    static std::false_type test_observer_support(...);
    
    // Check if McptType inherits from PermutationTestSubject as an alternative
    template<typename T>
    static auto test_subject_inheritance(int) -> decltype(
        static_cast<PermutationTestSubject<Decimal>*>(std::declval<T*>()),
        std::true_type{}
    );
    
    template<typename T>
    static std::false_type test_subject_inheritance(...);
    
    // Enhanced detection: Use std::is_base_of as primary check since it's more reliable
    // than SFINAE for inheritance detection, especially with template instantiation
    static constexpr bool supports_observer_pattern =
        std::is_base_of_v<PermutationTestSubject<Decimal>, McptType> ||
        decltype(test_observer_support<McptType>(0))::value ||
        decltype(test_subject_inheritance<McptType>(0))::value;

  public:
    static_assert(std::is_same<ResultType,
                  decltype(std::declval<McptType>().runPermutationTest())>::value,
                  "McptType::ResultType must match the return type of runPermutationTest()");

    /*!
     * @brief Constructs the PALMonteCarloValidation object.
     * @param numPermutations The number of permutations to be performed in the Monte Carlo tests.
     * Must be a positive value.
     * @throw std::invalid_argument if numPermutations is zero (via base class constructor).
     */
    explicit PALMonteCarloValidation(unsigned long numPermutations, bool sameDayExits = false)
      : Base(numPermutations),
	mSameDayExits(sameDayExits),
	mStrategyOptions(defaultStrategyOptions)
    {
      // Only initialize statistics collector if MCPT supports observer pattern
      if constexpr (supports_observer_pattern) {
        mStatisticsCollector = std::make_unique<PermutationStatisticsCollector<Decimal>>();
      }
    }

    /*!
     * @brief Constructs the PALMonteCarloValidation object with explicit strategy options.
     *
     * Use this overload to specify asymmetric long/short maximum holding periods, or any
     * other StrategyOptions configuration that differs from defaultStrategyOptions.
     *
     * @param numPermutations The number of permutations to be performed in the Monte Carlo tests.
     *                        Must be a positive value.
     * @param sameDayExits    Whether to enable same-day stop/limit evaluation on the entry bar.
     * @param strategyOptions Strategy-construction options applied to every PalStrategy
     *                        created during permutation testing (max holding period, etc.).
     * @param permutationSeed The permutations' master seed (DESIGN.md 8.9), given to every
     *                        strategy's MCPT so its p-value does not depend on the thread count or
     *                        on scheduling; std::nullopt (the default) for unseeded permutations.
     * @param sequentialParameters The sequential test's matching tolerance and stopping rule, given
     *                        to every strategy's MCPT when it takes them (the Unadjusted method's
     *                        wiring); numPermutations is then the cap on draws.
     *                        Taken by value (like the seed), so this constructor, not the one
     *                        forwarding its arguments to the selection policy, is chosen.
     * @throw std::invalid_argument if numPermutations is zero (via base class constructor), or if
     *        a seed is given and McptType takes none.
     */
    explicit PALMonteCarloValidation(unsigned long numPermutations,
                                     bool sameDayExits,
                                     const StrategyOptions& strategyOptions,
                                     std::optional<std::uint64_t> permutationSeed = std::nullopt,
                                     SequentialTestParameters sequentialParameters = SequentialTestParameters())
      : Base(numPermutations),
        mSameDayExits(sameDayExits),
        mStrategyOptions(strategyOptions),
        mPermutationSeed(permutationSeed),
        mSequentialParameters(sequentialParameters)
    {
        if constexpr (!kMcptTakesSeed)
          if (permutationSeed)
            throw std::invalid_argument("PALMonteCarloValidation: this MCPT type takes no permutation seed");
        if constexpr (supports_observer_pattern) {
            mStatisticsCollector = std::make_unique<PermutationStatisticsCollector<Decimal>>();
        }
    }

    /*!
     * @brief Constructs the PALMonteCarloValidation object with additional arguments for strategy selection policy.
     * @param numPermutations The number of permutations to be performed in the Monte Carlo tests.
     * Must be a positive value.
     * @param args Additional arguments to be forwarded to the strategy selection policy constructor.
     * @throw std::invalid_argument if numPermutations is zero (via base class constructor).
     */
    template<typename... Args>
    explicit PALMonteCarloValidation(unsigned long numPermutations, Args&&... args)
      : Base(numPermutations, std::forward<Args>(args)...),
	mSameDayExits(false),
	mStrategyOptions(defaultStrategyOptions)
    {
      // Only initialize statistics collector if MCPT supports observer pattern
      if constexpr (supports_observer_pattern) {
        mStatisticsCollector = std::make_unique<PermutationStatisticsCollector<Decimal>>();
      }
    }

    /*!
     * @brief Get access to the permutation statistics collector
     * @return Reference to the statistics collector for accessing detailed permutation metrics
     * @note Only available if McptType supports observer pattern
     */
    const PermutationStatisticsCollector<Decimal>& getStatisticsCollector() const {
        static_assert(supports_observer_pattern,
                      "Statistics collector only available for MCPT types that support observer pattern");
        return *mStatisticsCollector;
    }

    /*!
     * @brief Get access to the permutation statistics collector (non-const)
     * @return Reference to the statistics collector for accessing detailed permutation metrics
     * @note Only available if McptType supports observer pattern
     */
    PermutationStatisticsCollector<Decimal>& getStatisticsCollector() {
        static_assert(supports_observer_pattern,
                      "Statistics collector only available for MCPT types that support observer pattern");
        return *mStatisticsCollector;
    }

    /*!
     * @brief Get all tested strategies with their p-values
     * @return Vector of pairs containing strategy and its p-value
     */
    std::vector<std::pair<std::shared_ptr<PalStrategy<Decimal>>, Decimal>> getAllTestedStrategies() const {
        return this->mStrategySelectionPolicy.getAllTestedStrategies();
    }

    /*!
     * @brief Get the p-value for a specific strategy
     * @param strategy The strategy to get the p-value for
     * @return The p-value for the strategy
     */
    Decimal getStrategyPValue(std::shared_ptr<PalStrategy<Decimal>> strategy) const {
        return this->mStrategySelectionPolicy.getStrategyPValue(strategy);
    }

    /**
     * @brief Every pattern's permutation-test outcome from the last run, in pattern-file order,
     *        when McptType returns PermutationTestOutcome (the sequential test); empty otherwise.
     *
     * Includes the patterns that were not tested (below the minimum, untestable at the cap); only
     * tested patterns were given to the strategy selection policy.
     *
     * @return (strategy, outcome) pairs.
     */
    const std::vector<std::pair<StrategyPtr, PermutationTestOutcome<Decimal>>>& getPermutationOutcomes() const
    {
        return mPermutationOutcomes;
    }

    /*!
     * @brief Runs permutation tests for the given strategies.
     *
     * This implementation involves:
     * 1. Preparing the out-of-sample time series data for the base security.
     * 2. Creating a portfolio with the cloned security.
     * 3. Iterating through all patterns (strategies) provided:
     * a. Creating a PalStrategy (long or short) for each pattern.
     * b. Setting up a BackTester for the strategy over the specified date range.
     * c. Running the specified McptType (Monte Carlo Permutation Test) for the strategy.
     * d. Collecting the raw result (e.g., p-value) and the strategy.
     * 4. The tests for each strategy are executed in parallel using the specified Executor.
     * 5. Observer pattern: The statistics collector is attached to each MCPT instance to
     * collect granular permutation statistics (test statistics, trades, bars).
     * 6. After all individual tests are complete, a multiple testing correction (e.g., Bonferroni)
     * is applied to the collected results via the strategy selection policy.
     *
     * @param baseSecurity A shared pointer to the security on which strategies will be tested.
     * Must not be null.
     * @param patterns A pointer to the PriceActionLabSystem containing the trading patterns to validate.
     * Must not be null.
     * @param dateRange The date range for which the permutation tests should be run.
     * @param pValueSignificanceLevel The significance level (alpha) used for the final
     * multiple testing correction. Defaults to a predefined
     * significant p-value from DecimalConstants.
     * @throw std::invalid_argument if baseSecurity or patterns is null.
     * @override
     */
    void runPermutationTests(shared_ptr<Security<Decimal>> baseSecurity,
       std::shared_ptr<PriceActionLabSystem> patterns,
       const DateRange& dateRange,
       const Decimal& pValueSignificanceLevel =
       DecimalConstants<Decimal>::SignificantPValue,
       bool verbose = false,
       bool partitionByFamily = false) override
    {
      if (!baseSecurity)
        throw std::invalid_argument("Base security must not be null");
      if (!patterns)
        throw std::invalid_argument("Pattern set must not be null");

      this->mStrategySelectionPolicy.clearForNewTest();
      mPermutationOutcomes.clear();
      
      // Clear statistics collector for new test run (only if observer pattern is supported)
      if constexpr (supports_observer_pattern) {
        if (mStatisticsCollector) {
          mStatisticsCollector->clear();
        }
      }

      if (verbose) {
        std::cout << "PALMonteCarloValidation starting validation" << std::endl;
        std::cout << "OOS Date Range: " << dateRange.getFirstDateTime()
                  << " to " << dateRange.getLastDateTime() << std::endl;
        if (partitionByFamily) {
          std::cout << "Family partitioning enabled: Long and Short strategies will be corrected separately" << std::endl;
        }
      }

      // 1) Prepare data
      auto oosTS     = FilterTimeSeries<Decimal>(*baseSecurity->getTimeSeries(), dateRange);
      auto tempOosTS = std::make_shared<OHLCTimeSeries<Decimal>>(oosTS);
      auto clonedSec = baseSecurity->clone(tempOosTS);

      // Build portfolio
      auto portfolio = std::make_shared<Portfolio<Decimal>>(clonedSec->getName() + " Portfolio");
      portfolio->addSecurity(clonedSec);

      // Naming prefixes
      const std::string longPrefix  = "PAL Long Strategy ";
      const std::string shortPrefix = "PAL Short Strategy ";

      // 2) Collect patterns
      std::vector<PALPatternPtr> vecPatterns;
      for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
        vecPatterns.push_back(*it);


      // Run MCPT for all strategies; each result is kept at its pattern's position and given to
      // the policy in that order afterwards, so strategies with equal p-values keep the pattern
      // file's order whatever order the tasks finish in (DESIGN.md 8.9).
      std::vector<std::optional<std::pair<ResultType, StrategyPtr>>> results(vecPatterns.size());
      std::atomic<size_t> completedCount{0};
      Executor executor;
      size_t total = vecPatterns.size();

      uint32_t chunkHintOneStrategyPerTask = 1u;
      
      // 3) Parallel backtests and MCPT with observer pattern
      concurrency::parallel_for_chunked(
        total, executor,
        [&](size_t idx) {
          auto pattern = vecPatterns[idx];

          // Build strategy via centralized factory
          std::string name = (pattern->isLongPattern() ? longPrefix : shortPrefix)
            + std::to_string(idx + 1);

	  auto strategy = makePalStrategy<Decimal>(name, pattern, portfolio,
						   mStrategyOptions, mSameDayExits);

          // Use factory to get a backtester for this date range
          auto bt = BackTesterFactory<Decimal>::getBackTester(
                      baseSecurity->getTimeSeries()->getTimeFrame(),
                      dateRange);
          bt->addStrategy(strategy);

          // Create MCPT instance and conditionally attach observer for statistics collection
          McptType mcpt = makeMcpt(bt, pValueSignificanceLevel);
          
          // Attach statistics collector to MCPT for observer pattern (only if supported)
          if constexpr (supports_observer_pattern) {
            if (mStatisticsCollector) {
              mcpt.attach(mStatisticsCollector.get());
            }
          }
          
          ResultType res = mcpt.runPermutationTest();
          
          // Increment completed count and log progress
          size_t currentCompleted = ++completedCount;
          
          // Log strategy name and progress after permutation test completion
          if (verbose) {
            std::cout << "Completed permutation test for strategy: " << name
                      << " (Strategy " << currentCompleted << " of " << total << ")" << std::endl;
          }
          
          // Detach observer after test completion (only if supported)
          if constexpr (supports_observer_pattern) {
            if (mStatisticsCollector) {
              mcpt.detach(mStatisticsCollector.get());
            }
          }

          results[idx].emplace(res, strategy);
        },
	chunkHintOneStrategyPerTask);

      for (auto& result : results)
        if (result)
          {
            if constexpr (kReturnsOutcome)
              {
                // Only tested patterns reach the selection policy (and so its count of tests); the
                // others' p-value of 1 is a placeholder (DESIGN: per-pattern p-value file).
                mPermutationOutcomes.emplace_back(result->second, result->first);
                if (result->first.isTested())
                  this->mStrategySelectionPolicy.addStrategy(result->first.getPValue(), result->second);
              }
            else
              this->mStrategySelectionPolicy.addStrategy(result->first, result->second);
          }

      // 4) Apply multiple testing correction (with family partitioning if requested)
      // All policies now support the partitionByFamily parameter
      this->mStrategySelectionPolicy.correctForMultipleTests(pValueSignificanceLevel, partitionByFamily);

      if (verbose)
        std::cout << "PALMonteCarloValidation finished validation" << std::endl;
    }

    /**
     * @brief Replaces the strategy options and same-day-exits flag given to the constructor; for
     *        selection policies constructed with extra arguments (e.g. Benjamini-Hochberg's FDR),
     *        whose constructor does not take them.
     */
    void setStrategyOptions(const StrategyOptions& strategyOptions, bool sameDayExits)
    {
      mStrategyOptions = strategyOptions;
      mSameDayExits = sameDayExits;
    }

  private:
    static constexpr bool kMcptTakesSeed =
      std::is_constructible_v<McptType, std::shared_ptr<BackTester<Decimal>>, uint32_t, const Decimal&,
                              std::optional<std::uint64_t>>;
    static constexpr bool kMcptTakesSequentialParameters =
      std::is_constructible_v<McptType, std::shared_ptr<BackTester<Decimal>>, uint32_t, const Decimal&,
                              std::optional<std::uint64_t>, const SequentialTestParameters&>;
    static constexpr bool kReturnsOutcome = std::is_same_v<ResultType, PermutationTestOutcome<Decimal>>;

    // One strategy's MCPT, seeded when this validation has a permutation seed.
    McptType makeMcpt(std::shared_ptr<BackTester<Decimal>> bt, const Decimal& pValueSignificanceLevel) const
    {
      if constexpr (kMcptTakesSequentialParameters)
        return McptType(bt, static_cast<uint32_t>(this->mNumPermutations), pValueSignificanceLevel,
                        mPermutationSeed, mSequentialParameters);
      else if constexpr (kMcptTakesSeed)
        return McptType(bt, static_cast<uint32_t>(this->mNumPermutations), pValueSignificanceLevel,
                        mPermutationSeed);
      else
        return McptType(bt, this->mNumPermutations, pValueSignificanceLevel);
    }

    // Observer for collecting granular permutation statistics (only if MCPT supports observer pattern)
    std::unique_ptr<PermutationStatisticsCollector<Decimal>> mStatisticsCollector;
    bool mSameDayExits;
    StrategyOptions mStrategyOptions;
    std::optional<std::uint64_t> mPermutationSeed;
    SequentialTestParameters mSequentialParameters;
    std::vector<std::pair<StrategyPtr, PermutationTestOutcome<Decimal>>> mPermutationOutcomes;

    static std::shared_ptr<PalStrategy<Decimal>> makeStrategy(
      size_t                              idx,
      const PALPatternPtr&                pattern,
      const std::shared_ptr<Portfolio<Decimal>>& portfolio,
      const std::string&                  longPrefix,
      const std::string&                  shortPrefix,
      bool                                sameDayExits = false)
    {
      bool isLong = pattern->isLongPattern();
      std::string name = (isLong ? longPrefix : shortPrefix) + std::to_string(idx);
      if (isLong)
        return std::make_shared<PalLongStrategy<Decimal>>(name, pattern, portfolio, sameDayExits);
      else
        return std::make_shared<PalShortStrategy<Decimal>>(name, pattern, portfolio, sameDayExits);
    }
  };

  /////////////////////////
  // class PALMCPTtValidation
  //
  // Performs validaton using the original Monte Carlo Permutation Test
  // that shuffles the position vectors instead of using synthetic data
  //

  template <class Decimal>
  class PALMCPTValidation
  {
  public:
    using SurvivingStrategiesIterator =
      typename std::list<std::shared_ptr<PalStrategy<Decimal>>>::const_iterator;

    // 1) Constructor now only needs numPermutations
    explicit PALMCPTValidation(unsigned long numPermutations)
      : mNumPermutations(numPermutations)
    {
      if (mNumPermutations == 0)
	throw std::invalid_argument("Number of permutations must be positive");
    }

    // 2) Accessors unchanged
    SurvivingStrategiesIterator beginSurvivingStrategies() const
    {
      return mSurvivingStrategies.begin();
    }
    SurvivingStrategiesIterator endSurvivingStrategies() const
    {
      return mSurvivingStrategies.end();
    }
    unsigned long getNumSurvivingStrategies() const
    {
      return static_cast<unsigned long>(mSurvivingStrategies.size());
    }

    // 3) Signature now parallels PALMonteCarloValidation
    void runPermutationTests(
        std::shared_ptr<Security<Decimal>> baseSecurity,
        std::shared_ptr<PriceActionLabSystem> patterns,
        const DateRange&                  dateRange)
    {
      if (!baseSecurity)
	throw std::invalid_argument("Base security must not be null");
      if (!patterns)
	throw std::invalid_argument("Pattern set must not be null");

      // Prepare out-of-sample series
      auto oosTS     = FilterTimeSeries<Decimal>(*baseSecurity->getTimeSeries(), dateRange);
      auto tempOosTS = std::make_shared<OHLCTimeSeries<Decimal>>(oosTS);
      auto testSec   = baseSecurity->clone(tempOosTS);

      // Build a one-security portfolio
      auto portfolio = std::make_shared<Portfolio<Decimal>>(testSec->getName() + " Portfolio");
      portfolio->addSecurity(testSec);

      // Runner for async dispatch
      runner& Runner = runner::instance();
      std::vector<boost::unique_future<void>> futures;

      // Mutex to protect survivors list
      boost::mutex survivorsMu;

      unsigned long strategyNumber = 1;

      // 3a) Long patterns
      for (auto it = patterns->patternLongsBegin(); it != patterns->patternLongsEnd(); ++it, ++strategyNumber)
	{
	  auto pattern = it->second;
	  std::string name = "PAL Long Strategy " + std::to_string(strategyNumber);
	  auto strat = std::make_shared<PalLongStrategy<Decimal>>(name, pattern, portfolio);

	  auto bt = BackTesterFactory<Decimal>::getBackTester(
							      baseSecurity->getTimeSeries()->getTimeFrame(),
							      dateRange.getFirstDate(),
							      dateRange.getLastDate());
	  bt->addStrategy(strat);

	  futures.emplace_back(Runner.post([this, bt, strat, strategyNumber, &survivorsMu](){
	    OriginalMCPT<Decimal> mcpt(bt, mNumPermutations);
	    Decimal p = mcpt.runPermutationTest();
	    if (p < DecimalConstants<Decimal>::SignificantPValue)
	      {
		boost::mutex::scoped_lock lk(survivorsMu);
		mSurvivingStrategies.push_back(strat);
		std::cout << "Strategy: " << strategyNumber
			  << " Long Pattern found with p-value < " << p << std::endl;
	      }
	  }));
	}

      // Wait for long‐pattern tasks
      for (auto &f : futures) {
	try { f.get(); }
	catch (const std::exception &e) { std::cerr << "Error: " << e.what() << std::endl; }
      }
      futures.clear();

      // 3b) Short patterns
      for (auto it = patterns->patternShortsBegin(); it != patterns->patternShortsEnd(); ++it, ++strategyNumber)
	{
	  auto pattern = it->second;
	  std::string name = "PAL Short Strategy " + std::to_string(strategyNumber);
	  auto strat = std::make_shared<PalShortStrategy<Decimal>>(name, pattern, portfolio);

	  auto bt = BackTesterFactory<Decimal>::getBackTester(
							      baseSecurity->getTimeSeries()->getTimeFrame(),
							      dateRange.getFirstDate(),
							      dateRange.getLastDate());
	  bt->addStrategy(strat);

	  futures.emplace_back(Runner.post([this, bt, strat, strategyNumber, &survivorsMu](){
	    OriginalMCPT<Decimal> mcpt(bt, mNumPermutations);
	    Decimal p = mcpt.runPermutationTest();
	    if (p < DecimalConstants<Decimal>::SignificantPValue)
	      {
		boost::mutex::scoped_lock lk(survivorsMu);
		mSurvivingStrategies.push_back(strat);
		std::cout << "Strategy: " << strategyNumber
			  << " Short Pattern found with p-value < " << p << std::endl;
	      }
	  }));
	}

      // Wait for short‐pattern tasks
      for (auto &f : futures) {
	try { f.get(); }
	catch (const std::exception &e) { std::cerr << "Error: " << e.what() << std::endl; }
      }
    }

  private:
    unsigned long   mNumPermutations;
    std::list<std::shared_ptr<PalStrategy<Decimal>>> mSurvivingStrategies;
  };
  
}

#endif
