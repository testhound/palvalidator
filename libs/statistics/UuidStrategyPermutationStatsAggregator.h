// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, December 2024
//

/**
 * @file UuidStrategyPermutationStatsAggregator.h
 * @brief Per-strategy, per-metric statistics aggregator for permutation testing.
 *
 * Uses a combined hash (pattern + name) as a stable key across strategy clones,
 * backed by ThreadSafeAccumulator for thread-safe concurrent collection.
 */

#ifndef __UUID_STRATEGY_PERMUTATION_STATS_AGGREGATOR_H
#define __UUID_STRATEGY_PERMUTATION_STATS_AGGREGATOR_H 1

#include <unordered_map>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <vector>
#include <functional>
#include <boost/uuid/uuid.hpp>
#include <boost/uuid/nil_generator.hpp>
#include "PermutationTestObserver.h"
#include "ThreadSafeAccumulator.h"
#include "PalStrategy.h"
#include "StrategyIdentificationHelper.h"

namespace mkc_timeseries
{
    /**
     * @class UuidStrategyPermutationStatsAggregator
     * @brief Advanced statistics aggregator using combined hash strategy identification
     *
     * This class provides a sophisticated statistics collection system that uses
     * combined hash strategy identification (pattern hash + strategy name hash) with
     * Boost.Accumulators for efficient statistics computation. It's designed for
     * high-performance permutation testing where strategies are cloned with new UUIDs
     * but need stable identification with proper disambiguation.
     *
     * Key Features:
     * - **Combined Hash Identification**: Uses pattern hash + strategy name hash for stable identification with disambiguation
     * - **Monte Carlo Compatibility**: Statistics collected during permutation tests can be retrieved later
     * - **Strategy Disambiguation**: Different strategies with same pattern are properly distinguished
     * - **Boost.Accumulators Integration**: 75% code reduction, 90% memory efficiency
     * - **Thread-Safe Design**: Concurrent permutation testing support
     * - **Debugging Support**: Maps combined hashes back to UUIDs and strategy pointers
     * - **Pattern Analysis**: Groups strategies by pattern for comparative analysis
     *
     * Architecture:
     * - Primary key: Combined hash (pattern hash ^ (strategy name hash << 1))
     * - Secondary mappings: Combined hash → Strategy pointer, UUID, pattern hash
     * - Statistics storage: Per-combined-hash, per-metric ThreadSafeAccumulator instances
     *
     * @tparam Decimal Numeric type for calculations (e.g., double)
     */
    template <class Decimal>
    class UuidStrategyPermutationStatsAggregator {
    private:
        using MetricType = typename PermutationTestObserver<Decimal>::MetricType;

        /**
         * @class StrategyEntry
         * @brief Everything recorded for one strategy (one combined hash): its metric accumulators
         *        and the debugging mappings (the last strategy instance, UUID and pattern hash seen).
         *
         * Each entry has its own mutex, so threads recording different strategies never wait for
         * each other; only the creation of an entry takes the aggregator's exclusive lock.
         *
         * @param strategy The first strategy instance recorded under this entry's hash.
         */
        class StrategyEntry {
        public:
            explicit StrategyEntry(const PalStrategy<Decimal>* strategy)
                : mStrategy(strategy),
                  mUuid(strategy->getInstanceId()),
                  mPatternHash(strategy->getPatternHash())
            {
            }

            StrategyEntry(const StrategyEntry&) = delete;
            StrategyEntry& operator=(const StrategyEntry&) = delete;

            /**
             * @brief Records one value and refreshes the debugging mappings from this instance.
             * @param strategy The strategy instance that produced the value.
             * @param metric The metric the value belongs to.
             * @param value The value.
             */
            void addValue(const PalStrategy<Decimal>* strategy, MetricType metric, const Decimal& value)
            {
                const boost::uuids::uuid uuid = strategy->getInstanceId();
                const unsigned long long patternHash = strategy->getPatternHash();
                std::lock_guard<std::mutex> lock(mMutex);
                mStrategy = strategy;
                mUuid = uuid;
                mPatternHash = patternHash;
                mMetrics[metric].addValue(value);
            }

            /**
             * @brief Applies a reader to the accumulator of one metric.
             * @param metric The metric.
             * @param reader Called with the accumulator when the metric has one.
             * @param missing Returned when the metric has no accumulator.
             * @return The reader's result, or missing.
             */
            template <class Result, class Reader>
            Result readMetric(MetricType metric, Reader reader, Result missing) const
            {
                std::lock_guard<std::mutex> lock(mMutex);
                auto it = mMetrics.find(metric);
                return it == mMetrics.end() ? missing : reader(it->second);
            }

            /// @brief Returns the last strategy instance recorded under this entry.
            const PalStrategy<Decimal>* getStrategy() const
            {
                std::lock_guard<std::mutex> lock(mMutex);
                return mStrategy;
            }

            /// @brief Returns the UUID of the last strategy instance recorded under this entry.
            boost::uuids::uuid getUuid() const
            {
                std::lock_guard<std::mutex> lock(mMutex);
                return mUuid;
            }

            /// @brief Returns the pattern hash of the last strategy instance recorded under this entry.
            unsigned long long getPatternHash() const
            {
                std::lock_guard<std::mutex> lock(mMutex);
                return mPatternHash;
            }

        private:
            mutable std::mutex mMutex;
            const PalStrategy<Decimal>* mStrategy;
            boost::uuids::uuid mUuid;
            unsigned long long mPatternHash;
            std::unordered_map<MetricType, ThreadSafeAccumulator<Decimal>> mMetrics;
        };

        // Combined hash -> entry. Entries are never removed except by clear(), so a pointer to one
        // stays valid while the map lock is held in either mode.
        std::unordered_map<unsigned long long, std::unique_ptr<StrategyEntry>> mEntries;

        mutable std::shared_mutex mMapMutex;

        /// Returns the entry for a hash, or null; the caller holds mMapMutex in either mode.
        const StrategyEntry* findEntry(unsigned long long hash) const
        {
            auto it = mEntries.find(hash);
            return it == mEntries.end() ? nullptr : it->second.get();
        }

        /// Applies a reader to one strategy's metric accumulator under a shared map lock.
        template <class Result, class Reader>
        Result readMetric(const PalStrategy<Decimal>* strategy, MetricType metric, Reader reader,
                          Result missing) const
        {
            if (!strategy) return missing;

            // Use centralized combined hash computation for consistency
            unsigned long long hash = StrategyIdentificationHelper<Decimal>::extractCombinedHash(strategy);
            std::shared_lock<std::shared_mutex> mapLock(mMapMutex);
            const StrategyEntry* entry = findEntry(hash);
            return entry ? entry->readMetric(metric, reader, missing) : missing;
        }

    public:
        /**
         * @brief Add a value to the statistics for a specific strategy and metric
         * @param strategyHash Combined hash identifying the strategy (pattern hash + strategy name hash for stable identification across clones)
         * @param strategy Pointer to the PalStrategy instance
         * @param metric Type of metric being recorded
         * @param value The value to add to the accumulator
         *
         * This method stores the value in the appropriate ThreadSafeAccumulator and
         * maintains the debugging mappings for analysis purposes. Uses combined hash
         * (pattern hash + strategy name hash) for stable identification across strategy
         * clones with proper disambiguation during permutation testing.
         *
         * Only the first value for a hash takes the exclusive map lock (to create its entry);
         * later values take the shared lock and the entry's own mutex.
         */
        void addValue(unsigned long long strategyHash,
                      const PalStrategy<Decimal>* strategy,
                      MetricType metric,
                      const Decimal& value) {
            {
                std::shared_lock<std::shared_mutex> mapLock(mMapMutex);
                auto it = mEntries.find(strategyHash);
                if (it != mEntries.end()) {
                    it->second->addValue(strategy, metric, value);
                    return;
                }
            }

            std::unique_lock<std::shared_mutex> mapLock(mMapMutex);
            auto& entry = mEntries[strategyHash];
            if (!entry)
                entry = std::make_unique<StrategyEntry>(strategy);
            entry->addValue(strategy, metric, value);
        }

        /**
         * @brief Get minimum value for a strategy and metric
         * @param strategy Pointer to the PalStrategy
         * @param metric Type of metric to retrieve
         * @return Minimum value, or nullopt if no data available
         */
        std::optional<Decimal> getMin(const PalStrategy<Decimal>* strategy, MetricType metric) const {
            return readMetric(strategy, metric,
                              [](const ThreadSafeAccumulator<Decimal>& a) { return a.getMin(); },
                              std::optional<Decimal>());
        }

        /**
         * @brief Get maximum value for a strategy and metric
         * @param strategy Pointer to the PalStrategy
         * @param metric Type of metric to retrieve
         * @return Maximum value, or nullopt if no data available
         */
        std::optional<Decimal> getMax(const PalStrategy<Decimal>* strategy, MetricType metric) const {
            return readMetric(strategy, metric,
                              [](const ThreadSafeAccumulator<Decimal>& a) { return a.getMax(); },
                              std::optional<Decimal>());
        }

        /**
         * @brief Get median value for a strategy and metric
         * @param strategy Pointer to the PalStrategy
         * @param metric Type of metric to retrieve
         * @return Median value, or nullopt if no data available
         */
        std::optional<double> getMedian(const PalStrategy<Decimal>* strategy, MetricType metric) const {
            return readMetric(strategy, metric,
                              [](const ThreadSafeAccumulator<Decimal>& a) { return a.getMedian(); },
                              std::optional<double>());
        }

        /**
         * @brief Get standard deviation for a strategy and metric
         * @param strategy Pointer to the PalStrategy
         * @param metric Type of metric to retrieve
         * @return Standard deviation, or nullopt if insufficient data
         */
        std::optional<double> getStdDev(const PalStrategy<Decimal>* strategy, MetricType metric) const {
            return readMetric(strategy, metric,
                              [](const ThreadSafeAccumulator<Decimal>& a) { return a.getStdDev(); },
                              std::optional<double>());
        }

        /**
         * @brief Clear all accumulated statistics
         * 
         * Resets all accumulators and clears all mapping tables. Thread-safe operation.
         */
        void clear() {
            std::unique_lock<std::shared_mutex> lock(mMapMutex);
            mEntries.clear();
        }

        // Debug/monitoring methods
        
        /**
         * @brief Get the number of unique strategies being tracked
         * @return Count of unique strategy instances
         */
        size_t getStrategyCount() const {
            std::shared_lock<std::shared_mutex> lock(mMapMutex);
            return mEntries.size();
        }

        /**
         * @brief Get the number of permutations recorded for a strategy and metric
         * @param strategy Pointer to the PalStrategy
         * @param metric Type of metric to check
         * @return Number of permutation samples, or 0 if no data
         */
        size_t getPermutationCount(const PalStrategy<Decimal>* strategy, MetricType metric) const {
            return readMetric(strategy, metric,
                              [](const ThreadSafeAccumulator<Decimal>& a) { return static_cast<size_t>(a.getCount()); },
                              static_cast<size_t>(0));
        }

        // Analysis methods for debugging
        
        /**
         * @brief Get the UUID for a strategy (debugging/logging)
         * @param strategy Pointer to the PalStrategy
         * @return UUID of the strategy instance, or nil UUID if not found
         */
        boost::uuids::uuid getStrategyUuid(const PalStrategy<Decimal>* strategy) const {
            if (!strategy) return boost::uuids::nil_uuid();
            
            // Use centralized combined hash computation for consistency
            unsigned long long hash = StrategyIdentificationHelper<Decimal>::extractCombinedHash(strategy);
            std::shared_lock<std::shared_mutex> lock(mMapMutex);
            const StrategyEntry* entry = findEntry(hash);
            return entry ? entry->getUuid() : boost::uuids::nil_uuid();
        }

        /**
         * @brief Get the pattern hash for a strategy (analysis)
         * @param strategy Pointer to the PalStrategy
         * @return Pattern hash, or 0 if not found
         */
        unsigned long long getPatternHash(const PalStrategy<Decimal>* strategy) const {
            if (!strategy) return 0;
            
            // Use centralized combined hash computation for consistency
            unsigned long long hash = StrategyIdentificationHelper<Decimal>::extractCombinedHash(strategy);
            std::shared_lock<std::shared_mutex> lock(mMapMutex);
            const StrategyEntry* entry = findEntry(hash);
            return entry ? entry->getPatternHash() : 0;
        }

        /**
         * @brief Get all strategies with the same pattern (different UUIDs)
         * @param patternHash The pattern hash to search for
         * @return Vector of strategy pointers with matching pattern
         * 
         * Useful for comparative analysis of different instances of the same pattern.
         */
        std::vector<const PalStrategy<Decimal>*> getStrategiesWithSamePattern(unsigned long long patternHash) const {
            std::shared_lock<std::shared_mutex> lock(mMapMutex);
            std::vector<const PalStrategy<Decimal>*> result;
            
            for (const auto& pair : mEntries) {
                if (pair.second->getPatternHash() == patternHash) {
                    result.push_back(pair.second->getStrategy());
                }
            }
            
            return result;
        }
    };
}

#endif
