// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016
//
/**
 * @file BiasCorrectedBootstrap.h
 * @brief BCa (Bias-Corrected and Accelerated) bootstrap with pluggable resamplers and executors.
 *
 * Implements IIDResampler, StationaryBlockResampler, AccelerationReliability,
 * BCaBootStrap (lazy-evaluated BCa CI engine), and BCaAnnualizer for
 * compounded return annualisation.
 */
// BCa (Bias-Corrected and Accelerated) Bootstrap Implementation
// with pluggable resampling policies + policy-specific jackknife
//
// Default policy: IIDResampler (classic i.i.d. bootstrap)
// Alternative policy: StationaryBlockResampler (mean block length L)
// Statistic: pluggable (default: arithmetic mean via StatUtils)
//
// GENERALIZATION NOTE (trade-level bootstrap):
//   BCaBootStrap now accepts a 5th template parameter SampleType (default: Decimal).
//   When SampleType = Trade<Decimal>, the bootstrap operates on a vector of Trade
//   objects rather than a flat vector of returns. All existing instantiations with
//   fewer than 5 template parameters are 100% backward compatible.
//
//   IIDResampler now uses T in place of Decimal so it can be instantiated as
//   IIDResampler<Trade<Decimal>> for trade-level i.i.d. resampling.
//
// PARALLELISM NOTE:
//   BCaBootStrap now accepts a 6th template parameter Executor
//   (default: concurrency::SingleThreadExecutor). The bootstrap resampling loop
//   (step 2 of calculateBCaBounds) is parallelized via parallel_for_chunked using
//   the supplied executor. All existing instantiations with 1-5 explicit template
//   parameters are 100% backward compatible.
//
//   For the Provider=void path, per-replicate seeds are precomputed in the calling
//   thread so the thread_local RNG is never touched inside the parallel region,
//   matching the seed-precomputation strategy used in PercentileTBootstrap.
//
//   Recommended executors (from ParallelExecutors.h):
//     - SingleThreadExecutor  : default; deterministic, no concurrency overhead
//     - ThreadPoolExecutor<N> : fixed N worker threads; best for high throughput
//     - StdAsyncExecutor      : portable; good for small numbers of long tasks
//     - BoostRunnerExecutor   : integrates with an existing Boost runner thread pool

#ifndef MKC_BCA_BOOTSTRAP_H
#define MKC_BCA_BOOTSTRAP_H

#include <vector>
#include <numeric>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>
#include <iostream>
#include <functional>
#include <limits>
#include <optional>
#include <utility>
#include <cstddef>
#include <type_traits>

#include "BootstrapTypes.h"
#include "DecimalConstants.h"
#include "number.h"
#include "randutils.hpp"
#include "RngUtils.h"
#include "TimeFrame.h"
#include "StatUtils.h"
#include "Annualizer.h"
#include "NormalDistribution.h"
#include "ParallelExecutors.h"
#include "ParallelFor.h"
#include "AutoBootstrapConfiguration.h"

namespace mkc_timeseries
{
  using palvalidator::analysis::IntervalType;
  
  /**
   * @brief Calculates the start and end indices to divide a vector
   * into K nearly equal, contiguous slices.
   *
   * This function does not copy any data from the input vector. Instead, it computes
   * the boundaries of K contiguous, non-overlapping chunks and returns them as a
   * vector of index pairs. The slices are made as equal in size as possible. If the
   * total number of elements `n` is not perfectly divisible by `K`, the first `n % K`
   * slices will be one element larger than the rest.
   *
   * The returned indices follow the standard C++ half-open interval convention, `[start, end)`,
   * where `start` is inclusive and `end` is exclusive.
   *
   * @tparam Decimal The type of elements in the input vector. This type is part of
   * the signature but not used in the function's logic.
   * @param x A constant reference to the input vector to be sliced.
   * @param K The desired number of slices.
   * @param minLen The minimum allowable length for any single slice. If it's not
   * possible to create K slices each of at least this length, the function will fail.
   * @return A std::vector of std::pair<std::size_t, std::size_t>, where each pair
   * represents a slice `[start, end)`. Returns an empty vector if the input
   * cannot be sliced according to the given constraints.
   */
  template <class Decimal>
  std::vector<std::pair<std::size_t, std::size_t>>
  createSliceIndicesForBootstrap(const std::vector<Decimal>& x,
				 std::size_t K,
				 std::size_t minLen)
  {
    std::vector<std::pair<std::size_t, std::size_t>> out;
    const std::size_t n = x.size();

    if (K < 2 || n < 2 || n < K * minLen)
      {
        return out;
      }

    const std::size_t base = n / K;
    const std::size_t rem  = n % K;

    std::size_t start = 0;
    for (std::size_t k = 0; k < K; ++k)
      {
        std::size_t len = base + (k < rem ? 1 : 0);

        if (len < minLen)
	  {
            return {};
	  }

        out.emplace_back(start, start + len);
        start += len;
      }
    return out;
  }

  // --------------------------- Resampling Policies -----------------------------

  /**
 * @struct IIDResampler
 * @brief Classic i.i.d. (independent and identically distributed) bootstrap resampler.
 *
 * This policy creates a new sample of size n by drawing n items with replacement
 * from the original data set. It is suitable for data that is i.i.d., meaning
 * there are no dependencies or serial correlations between elements.
 *
 * GENERALIZATION:
 * The template parameter is T rather than Decimal, allowing this resampler to
 * be used with any copyable element type. In particular:
 *
 *   - IIDResampler<Decimal>        : bar-level bootstrap
 *   - IIDResampler<Trade<Decimal>> : trade-level bootstrap
 *
 * The jackknife method is a function template so it can accept statistics that
 * return a different type than T. For example, a statistic may map
 * std::vector<Trade<Decimal>> -> Decimal.
 *
 * Reference:
 *   - Efron, B. (1987). Better Bootstrap Confidence Intervals.
 *     Journal of the American Statistical Association, 82(397), 171–185.
 *
 * @tparam T   Element type of the sample vector.
 * @tparam Rng Random number generator type.
 */
template <class T, class Rng = randutils::mt19937_rng>
struct IIDResampler
{
  /**
   * @brief Draws an IID bootstrap resample of size n.
   *
   * @param x   The original data vector.
   * @param n   The size of the resampled vector.
   * @param rng A high-quality random number generator.
   * @return    A new vector of size n containing elements sampled with
   *            replacement from x.
   * @throws std::invalid_argument If x is empty.
   */
  std::vector<T>
  operator()(const std::vector<T>& x, std::size_t n, Rng& rng) const
  {
    if (x.empty())
      {
        throw std::invalid_argument("IIDResampler: empty sample.");
      }

    std::vector<T> y;
    y.reserve(n);

    for (std::size_t j = 0; j < n; ++j)
      {
        const std::size_t idx =
          mkc_timeseries::rng_utils::get_random_index(rng, x.size());
        y.push_back(x[idx]);
      }

    return y;
  }

  /**
   * @brief In-place resampling interface for compatibility with callers that
   *        expect an output vector parameter.
   *
   * @param x   The original data vector.
   * @param y   Output vector, resized and filled with n IID bootstrap draws.
   * @param n   Number of elements to resample.
   * @param rng Random number generator.
   * @throws std::invalid_argument If x is empty.
   */
  void operator()(const std::vector<T>& x,
                  std::vector<T>& y,
                  std::size_t n,
                  Rng& rng) const
  {
    y = (*this)(x, n, rng);
  }

  /**
   * @brief Gets the effective block length for IID resampling.
   * @return 1, since IID resampling has no block structure.
   */
  std::size_t getL() const { return 1; }

  /**
 * @brief Performs a classic delete-one jackknife.
 *
 * @details
 * ## Purpose
 *
 * The jackknife is used by BCaBootStrap to estimate the acceleration parameter
 * `â`, which measures the rate of change of the standard error of the statistic
 * with respect to the true parameter value. It does this by quantifying how
 * much influence each individual observation has on the statistic — the
 * so-called influence function.
 *
 * ## Algorithm
 *
 * For a dataset `x` of size `n`, the method produces `n` pseudo-values by
 * systematically removing one observation at a time and evaluating the supplied
 * statistic on the remaining `n - 1` observations:
 *
 * @code
 * for i in [0, n):
 *     leaveOneOutSample = x[0..i-1] + x[i+1..n-1]   // x with x[i] removed
 *     jackknifeValues[i] = stat(leaveOneOutSample)
 * @endcode
 *
 * Each pass through the loop constructs `leaveOneOutSample` using two
 * contiguous copies:
 *
 * @code
 * First insert:   x[0],   x[1],   ... x[i-1]          // elements before i
 * Second insert:  x[i+1], x[i+2], ... x[n-1]          // elements after i
 *                          ^
 *                          x[i] is the gap — never copied
 * @endcode
 *
 * Two separate inserts are required because the elements before and after
 * index `i` are not contiguous in memory once `x[i]` is excluded. The first
 * insert covers the range `[begin, begin+i)` and the second covers
 * `[begin+i+1, end)`, leaving exactly one element — `x[i]` — uncopied.
 *
 * ### Worked example
 *
 * For `x = [A, B, C, D, E]` (n=5) with statistic `mean`:
 *
 * @code
 * i=0: remove A → [B, C, D, E] → mean(B,C,D,E)
 * i=1: remove B → [A, C, D, E] → mean(A,C,D,E)
 * i=2: remove C → [A, B, D, E] → mean(A,B,D,E)
 * i=3: remove D → [A, B, C, E] → mean(A,B,C,E)
 * i=4: remove E → [A, B, C, D] → mean(A,B,C,D)
 * @endcode
 *
 * The returned vector contains all five pseudo-values in the same order.
 *
 * ## Memory strategy
 *
 * `leaveOneOutSample` is allocated once before the loop with capacity `n - 1`
 * and cleared on each iteration rather than re-declared inside the loop. This
 * means the two `insert` calls never trigger a heap reallocation, keeping the
 * inner loop allocation-free across all `n` iterations.
 *
 * ## Return type generalization
 *
 * `StatFunc` is a deduced template parameter rather than a fixed
 * `std::function` typedef. This allows the statistic to return a type `R`
 * that differs from the element type `T`. For example:
 *
 *   - `T = Decimal`,          `R = Decimal`  : bar-level mean or Sharpe ratio
 *   - `T = Trade<Decimal>`,   `R = Decimal`  : trade-level statistic that
 *                                              aggregates trades into a scalar
 *   - `T = Decimal`,          `R = double`   : statistic that returns a
 *                                              plain double
 *
 * The return type `std::vector<R>` is deduced via `decltype(stat(x))`, so the
 * caller does not need to specify it explicitly.
 *
 * ## Reference
 *
 * Efron, B. (1987). Better Bootstrap Confidence Intervals.
 * Journal of the American Statistical Association, 82(397), 171–185.
 * See eq. 6.7 for the acceleration estimate derived from jackknife
 * pseudo-values.
 *
 * @tparam StatFunc Any callable with signature `R(const std::vector<T>&)`.
 * @param  x        The original data vector. Must contain at least 2 elements.
 * @param  stat     Statistic applied to each leave-one-out sample.
 * @return          A vector of `n` jackknife pseudo-values of type `R`,
 *                  where `R = decltype(stat(x))`.
 * @throws std::invalid_argument If `x` has fewer than 2 elements.
 */
  template <class StatFunc>
  auto jackknife(const std::vector<T>& x, const StatFunc& stat) const
    -> std::vector<decltype(stat(x))>
  {
    using ResultType = decltype(stat(x));

    const std::size_t n = x.size();
    if (n < 2)
      {
        throw std::invalid_argument("IIDResampler::jackknife requires n >= 2.");
      }

    std::vector<ResultType> jackknifeValues;
    jackknifeValues.reserve(n);

    std::vector<T> leaveOneOutSample;
    leaveOneOutSample.reserve(n - 1);

    for (std::size_t i = 0; i < n; ++i)
      {
        leaveOneOutSample.clear();

        leaveOneOutSample.insert(leaveOneOutSample.end(),
                                 x.begin(),
                                 x.begin() + static_cast<std::ptrdiff_t>(i));

        leaveOneOutSample.insert(leaveOneOutSample.end(),
                                 x.begin() + static_cast<std::ptrdiff_t>(i + 1),
                                 x.end());

        jackknifeValues.push_back(stat(leaveOneOutSample));
      }

    return jackknifeValues;
  }

  // Backward-compatible typedef. This preserves existing code that refers to
  // IIDResampler<T>::StatFn explicitly, even though jackknife() itself supports
  // statistics whose return type differs from T.
  using StatFn = std::function<T(const std::vector<T>&)>;
};

    /**
   * @struct StationaryBlockResampler
   * @brief Stationary Block Bootstrap resampler (Politis & Romano, 1994).
   *
   * @details
   * This policy is designed for time series data with serial correlation. It
   * resamples blocks of data rather than individual observations. The blocks
   * have a variable length drawn from a geometric distribution, with mean
   * block length `L`.
   *
   * The resampling process treats the time series as circular. If a block
   * continues past the end of the series, it wraps around to the beginning.
   *
   * IMPLEMENTATION NOTES
   * --------------------
   * 1. Thread safety:
   *    The geometric distribution is constructed locally inside operator()
   *    rather than stored as mutable shared state. This keeps the resampler
   *    safe when the enclosing bootstrap runs in parallel and multiple threads
   *    invoke operator() on the same resampler instance concurrently.
   *
   * 2. Block-length cap:
   *    A sampled geometric block length may exceed the source sample size `xn`.
   *    We cap each copied block at `xn`, so a single block never wraps more
   *    than once around the circular sample. This avoids duplicating the same
   *    observations repeatedly within one block when L is large relative to n.
   *
   * 3. Jackknife design:
   *    The jackknife uses a circular, non-overlapping delete-block scheme
   *    (Künsch 1989), producing floor(n / L_eff) pseudo-values. When n is not
   *    divisible by L_eff, the trailing observations do not form a standalone
   *    deleted block; this is standard for the non-overlapping construction.
   *
   * 4. Order of retained observations in jackknife replicates:
   *    After deleting a block, the retained sample is assembled circularly:
   *    observations after the deleted block come first, then the observations
   *    before it. This preserves circular adjacency but does rotate the series.
   *    For order-insensitive statistics (e.g. mean-like summaries) this is
   *    typically harmless. For order-sensitive statistics, callers should be
   *    aware of this behaviour.
   *
   * NOTE: This resampler is appropriate for bar-level bootstrapping where
   * consecutive bars exhibit serial correlation. For trade-level bootstrapping,
   * use IIDResampler<Trade<Decimal>> since trades are the independent atomic unit
   * and no block structure is required.
   *
   * Reference:
   *   - Politis, D. N., & Romano, J. P. (1994). The stationary bootstrap.
   *     Journal of the American Statistical Association, 89(428), 1303–1313.
   *   - Künsch, H. R. (1989). The Jackknife and the Bootstrap for General
   *     Stationary Observations. The Annals of Statistics, 17(3), 1217–1241.
   *
   * @tparam Decimal The numeric type used for the data (e.g., double, number).
   * @tparam Rng     The random number generator type.
   */
  template <class Decimal, class Rng = randutils::mt19937_rng>
  struct StationaryBlockResampler
  {
    explicit StationaryBlockResampler(size_t L = 3)
      : m_L(std::max<size_t>(2, L))
    {}

    /**
     * @brief Draws a stationary-bootstrap resample of size n.
     *
     * @param x   Original sample.
     * @param n   Requested resample size.
     * @param rng Random number generator.
     * @return    Resampled vector of size n.
     * @throws std::invalid_argument if x is empty.
     */
    std::vector<Decimal>
    operator()(const std::vector<Decimal>& x, size_t n, Rng& rng) const
    {
      if (x.empty())
        {
          throw std::invalid_argument("StationaryBlockResampler: empty sample.");
        }

      const size_t xn = x.size();
      std::vector<Decimal> y(n);

      // Local distribution keeps operator() thread-safe even when the same
      // resampler instance is used concurrently by multiple worker threads.
      std::geometric_distribution<size_t> geometricBlockLength(
        1.0 / static_cast<double>(m_L));

      size_t pos = 0;
      while (pos < n)
        {
          const size_t idx = mkc_timeseries::rng_utils::get_random_index(rng, xn);

          // Geometric distribution returns the number of failures before the
          // first success, so 1 + draw gives a block length with mean m_L.
          const size_t sampledLen =
            1 + geometricBlockLength(mkc_timeseries::rng_utils::get_engine(rng));

          const size_t remaining = n - pos;

          // Cap at xn so one copied block never wraps more than once around the
          // circular source sample.
          const size_t k = std::min({sampledLen, remaining, xn});

          const size_t roomToEnd = xn - idx;
          if (k <= roomToEnd)
            {
              std::copy_n(x.begin() + static_cast<std::ptrdiff_t>(idx),
                          static_cast<std::ptrdiff_t>(k),
                          y.begin() + static_cast<std::ptrdiff_t>(pos));
            }
          else
            {
              std::copy_n(x.begin() + static_cast<std::ptrdiff_t>(idx),
                          static_cast<std::ptrdiff_t>(roomToEnd),
                          y.begin() + static_cast<std::ptrdiff_t>(pos));

              const size_t rem = k - roomToEnd;
              std::copy_n(x.begin(),
                          static_cast<std::ptrdiff_t>(rem),
                          y.begin() + static_cast<std::ptrdiff_t>(pos + roomToEnd));
            }

          pos += k;
        }

      return y;
    }

    /**
     * @brief In-place resampling interface for compatibility with callers that
     *        expect an output vector parameter.
     */
    void operator()(const std::vector<Decimal>& x,
                    std::vector<Decimal>& y,
                    size_t m,
                    Rng& rng) const
    {
      y = (*this)(x, m, rng);
    }

    /**
     * @brief Performs a circular non-overlapping delete-block jackknife
     *        (Künsch 1989) for BCa acceleration estimation.
     *
     * @details
     * Uses effective block length L_eff = min(m_L, n - minKeep), where minKeep=2,
     * then forms ceil(n / L_eff) pseudo-values by deleting the blocks
     * [b*L_eff, min(b*L_eff + L_eff, n)). When L_eff does not divide n, the last
     * n mod L_eff observations form a final, shorter block, so every observation
     * is deleted exactly once and each contributes to the acceleration.
     *
     * This implementation does not silently fall back to delete-one IID
     * jackknife when the number of blocks is small, because that changes the
     * dependence model used to estimate the BCa acceleration parameter.
     * Instead, it returns the block jackknife implied by the chosen L and n.
     * Callers may inspect the resulting acceleration diagnostics upstream if
     * they wish to reject or degrade such cases.
     *
     * @tparam StatFunc Any callable with signature R(const std::vector<Decimal>&).
     * @param x    Original time-series sample.
     * @param stat Statistic evaluated on each delete-block replicate.
     * @return     Vector of ceil(n / L_eff) jackknife pseudo-values.
     * @throws std::invalid_argument if x has fewer than 3 elements.
     */
    template <class StatFunc>
    auto jackknife(const std::vector<Decimal>& x, const StatFunc& stat) const
      -> std::vector<decltype(stat(x))>
    {
      using ResultType = decltype(stat(x));

      const std::size_t n = x.size();
      constexpr std::size_t minKeep = 2;

      if (n < minKeep + 1)
        {
          throw std::invalid_argument(
            "StationaryBlockResampler::jackknife requires n >= 3.");
        }

      const std::size_t L_eff = std::min<std::size_t>(m_L, n - minKeep);
      // The last block is shorter when L_eff does not divide n.
      const std::size_t numBlocks = (n + L_eff - 1) / L_eff;

      // Defensive guard. Given the construction of L_eff and n >= 3,
      // numBlocks should always be at least 1, but keep the check explicit.
      if (numBlocks == 0)
        {
          throw std::invalid_argument(
            "StationaryBlockResampler::jackknife could not form any delete-block replicates.");
        }

      std::vector<ResultType> jk(numBlocks);
      std::vector<Decimal> y;
      y.reserve(n);

      for (std::size_t b = 0; b < numBlocks; ++b)
        {
          const std::size_t start = b * L_eff;
          const std::size_t len = std::min<std::size_t>(L_eff, n - start);
          const std::size_t keep = n - len;
          y.resize(keep);

          // Keep the complement of the deleted block, beginning immediately
          // after it and wrapping circularly if needed.
          const std::size_t startKeep = (start + len) % n;
          const std::size_t tail = std::min<std::size_t>(keep, n - startKeep);

          std::copy_n(x.begin() + static_cast<std::ptrdiff_t>(startKeep),
                      static_cast<std::ptrdiff_t>(tail),
                      y.begin());

          const std::size_t head = keep - tail;
          if (head != 0)
            {
              std::copy_n(x.begin(),
                          static_cast<std::ptrdiff_t>(head),
                          y.begin() + static_cast<std::ptrdiff_t>(tail));
            }

          jk[b] = stat(y);
        }

      return jk;
    }

    size_t meanBlockLen() const { return m_L; }
    size_t getL()         const { return m_L; }

    // Backward-compatible typedef
    using StatFn = std::function<Decimal(const std::vector<Decimal>&)>;

  private:
    size_t m_L;
  };

  /**
   * @class AccelerationReliability
   * @brief Encapsulates the result of a jackknife influence analysis on the BCa
   * acceleration parameter â.
   *
   * The BCa acceleration parameter is estimated from n jackknife leave-one-out
   * values via:
   *
   *   â = Σd³ / (6 × (Σd²)^1.5)
   *
   * where d_i = jk_avg − jk_i. This class diagnoses stability of that estimate
   * and exposes several related diagnostics:
   *
   * -----------------------------------------------------------------------
   * AUTHORITATIVE RELIABILITY DECISION — isReliable()
   * -----------------------------------------------------------------------
   * The reliability flag is determined by a two-stage rule:
   *
   *   1. MATERIALITY SHORT-CIRCUIT
   *      If |â| < kAccelMaterialThreshold, the BCa correction applied by
   *      â is numerically negligible (the adjusted-percentile denominator
   *      1 − â·(z₀ + z_α) stays within roughly [0.84, 1.16] at 95% CI).
   *      In this regime BCa is essentially equivalent to plain BC, so the
   *      acceleration cannot meaningfully destabilise the interval
   *      regardless of any dominance pathology. isReliable() returns true.
   *
   *   2. LEAVE-ONE-OUT SENSITIVITY TEST
   *      If |â| is material, reliability is determined by the direct
   *      stability test: recompute â with the top-|d³| observation removed
   *      and compare to â on the full sample:
   *
   *        relChange = |â_full − â_minus_top| / max(|â_full|, ε)
   *
   *      isReliable() returns true iff relChange ≤ kSensitivityThreshold.
   *      This test directly measures "is â driven by one observation?"
   *      rather than inferring it from the cubic-share proxy, and it
   *      auto-scales with both n and |â|.
   *
   * Rationale for the two-stage rule: a fixed cubic-share threshold
   * (e.g. kDominanceThreshold = 0.5) is known to produce 16–49% Type-I
   * error at n=18 on well-behaved i.i.d. data, because cubic amplification
   * of order-statistic fluctuations concentrates naturally at small n.
   * Gating on |â| eliminates the spurious rejections whose underlying â
   * would not actually move the interval, and the sensitivity test
   * measures the real quantity of interest when â is large enough to
   * matter.
   *
   * -----------------------------------------------------------------------
   * RELATED DIAGNOSTICS (not folded into isReliable)
   * -----------------------------------------------------------------------
   * Dominance:      maxInfluenceFraction = max_i(|d_i³|) / Σ|d_j³|
   *                 Retained as an observability-only metric. Note the
   *                 denominator is Σ|d³|, NOT |Σd³|: using the signed net
   *                 sum would cause fractions to inflate under cancellation.
   *                 getMaxInfluenceFraction(), getMaxInfluenceIndex(),
   *                 getNDominant() expose the raw values for logging.
   *
   * Cancellation:   cancellationRatio = |Σd³| / Σ|d³|
   *                 Near 1.0 → cubic terms agree in sign (well-conditioned).
   *                 Near 0.0 → large opposite-sign terms cancel, â ≈ 0 and
   *                 BCa degenerates to plain BC. isCancellationHeavy() flags
   *                 this as a soft warning; it is NOT a hard failure.
   *
   * -----------------------------------------------------------------------
   * There is no default constructor. Every instance is produced by
   * JackknifeInfluence::compute() via the parameterised constructor, which
   * guarantees that all members reflect a real computation.
   */
  class AccelerationReliability
  {
  public:
    /// Legacy dominance threshold. RETAINED for the diagnostic-only
    /// getNDominant() counter and any external code that inspects it.
    /// No longer used by isReliable(); the leave-one-out sensitivity test
    /// (kSensitivityThreshold) is the authoritative criterion.
    static constexpr double kDominanceThreshold = 0.5;

    /// Cancellation ratio below which the signed cubic sum is considered
    /// heavily cancelled: cancellationRatio = |Σd³| / Σ|d³|.
    static constexpr double kCancellationThreshold = 0.1;

    /// Materiality threshold for |â|. Below this, the BCa correction applied
    /// by â is numerically negligible relative to plain BC, so any dominance
    /// or sensitivity finding is not actionable. isReliable() short-circuits
    /// to true whenever |â| < kAccelMaterialThreshold.
    ///
    /// Derivation: at |â| = 0.10, the adjusted-percentile denominator
    /// 1 − â·(z₀ + z_α) at 95% CI (z_α ≈ ±1.96, small z₀) stays within
    /// [0.84, 1.16], corresponding to a <3 percentage-point shift in the
    /// adjusted CDF — below the second-order accuracy floor BCa is trying
    /// to achieve. Well below Efron's |â| > 0.25 Edgeworth-expansion concern.
    static constexpr double kAccelMaterialThreshold = 0.10;

    /// Relative-change threshold for the leave-one-out sensitivity test.
    /// When |â| is material, â is considered driven by a single observation
    /// iff |â_full − â_minus_top| / max(|â_full|, ε) exceeds this value.
    ///
    /// Rationale: removing ~50% of the cubic share (the old dominance
    /// threshold) typically changes â by ~40%, so 0.30 is comparable in
    /// strictness but more directly interpretable. Callers may tighten or
    /// loosen this after validation against their actual distributions.
    static constexpr double kSensitivityThreshold = 0.30;

    /**
     * @brief Constructs a fully-computed reliability result.
     *
     * @param isReliable            Authoritative reliability flag: true iff
     *                              |â| < kAccelMaterialThreshold OR the
     *                              leave-one-out sensitivity test passes.
     * @param maxInfluenceFraction  max_i( |d_i³| / Σ|d_j³| ) — diagnostic only.
     * @param maxInfluenceIndex     Index of the top-|d³| observation
     *                              (the one removed in the sensitivity test).
     * @param nDominant             Number of observations whose fraction exceeds
     *                              kDominanceThreshold. Diagnostic only.
     * @param cancellationRatio     |Σd³| / Σ|d³|. Near 1 = well-conditioned,
     *                              near 0 = heavy cancellation.
     * @param accel                 â computed from the full jackknife.
     * @param accelWithoutTop       â recomputed with the top-|d³| observation
     *                              removed (perturbed jackknife).
     * @param accelRelativeChange   |accel − accelWithoutTop| / max(|accel|, ε).
     *                              ∞ when either value is non-finite.
     * @param accelMaterial         |accel| ≥ kAccelMaterialThreshold.
     * @param sensitivityOk         accelRelativeChange ≤ kSensitivityThreshold.
     */
    AccelerationReliability(bool        isReliable,
                            double      maxInfluenceFraction,
                            std::size_t maxInfluenceIndex,
                            std::size_t nDominant,
                            double      cancellationRatio,
                            double      accel,
                            double      accelWithoutTop,
                            double      accelRelativeChange,
                            bool        accelMaterial,
                            bool        sensitivityOk)
      : m_isReliable(isReliable),
        m_maxInfluenceFraction(maxInfluenceFraction),
        m_maxInfluenceIndex(maxInfluenceIndex),
        m_nDominant(nDominant),
        m_cancellationRatio(cancellationRatio),
        m_accel(accel),
        m_accelWithoutTop(accelWithoutTop),
        m_accelRelativeChange(accelRelativeChange),
        m_accelMaterial(accelMaterial),
        m_sensitivityOk(sensitivityOk)
    {}

    /// Authoritative reliability flag. True iff:
    ///   (|â| < kAccelMaterialThreshold)   — BCa correction is negligible
    ///   OR
    ///   (relative change under top-observation removal ≤ kSensitivityThreshold)
    ///
    /// See the class comment for the rationale behind the two-stage rule.
    bool        isReliable()              const { return m_isReliable; }

    /// Largest fraction of Σ|d³| contributed by any single LOO observation.
    /// Diagnostic only — no longer a gate. Range [0, 1].
    double      getMaxInfluenceFraction() const { return m_maxInfluenceFraction; }

    /// Index (into the original sample) of the most influential LOO observation.
    /// This is the observation removed by the sensitivity test.
    std::size_t getMaxInfluenceIndex()    const { return m_maxInfluenceIndex; }

    /// Number of observations whose absolute cubic fraction exceeds kDominanceThreshold.
    /// Diagnostic only.
    std::size_t getNDominant()            const { return m_nDominant; }

    /// |Σd³| / Σ|d³|. Near 1.0: cubic terms agree in sign (well-conditioned).
    /// Near 0.0: strong cancellation. Always in [0, 1]. Set to 1.0 when Σ|d³|
    /// is negligible (no cubic signal).
    double      getCancellationRatio()    const { return m_cancellationRatio; }

    /// BCa acceleration â from the full jackknife. Numerically identical (up
    /// to floating-point rounding) to BCaBootStrap::getAcceleration().
    double      getAccel()                const { return m_accel; }

    /// BCa acceleration â recomputed with the top-|d³| observation removed.
    /// The reliability decision (when |â| is material) is based on how far
    /// this has drifted from getAccel().
    double      getAccelWithoutTop()      const { return m_accelWithoutTop; }

    /// Relative change in â when the top-influence observation is removed:
    ///   |accel − accelWithoutTop| / max(|accel|, ε).
    /// Small values → â is robust to single-point perturbation.
    /// Large values → â is driven by one observation (BCa unreliable).
    /// Returns ∞ if either accel or accelWithoutTop is non-finite.
    double      getAccelRelativeChange()  const { return m_accelRelativeChange; }

    /// True iff |â| ≥ kAccelMaterialThreshold. When false, the BCa correction
    /// is negligible and isReliable() is forced to true regardless of any
    /// dominance or sensitivity finding.
    bool        isAccelMaterial()         const { return m_accelMaterial; }

    /// True iff the leave-one-out sensitivity test passes. Meaningful only
    /// when isAccelMaterial() is true.
    bool        isSensitivityOk()         const { return m_sensitivityOk; }

    /// True if cancellationRatio < kCancellationThreshold, indicating that the
    /// signed cubic sum is severely eroded by cancellation. When true, â is
    /// near zero and BCa degenerates toward plain BC. This is a separate
    /// diagnostic from isReliable() and is NOT a hard failure: degeneration to
    /// BC is acceptable; callers may choose to use it as a soft warning.
    bool        isCancellationHeavy()     const
    {
      return m_cancellationRatio < kCancellationThreshold;
    }

  private:
    bool        m_isReliable;
    double      m_maxInfluenceFraction;
    std::size_t m_maxInfluenceIndex;
    std::size_t m_nDominant;
    double      m_cancellationRatio;
    double      m_accel;
    double      m_accelWithoutTop;
    double      m_accelRelativeChange;
    bool        m_accelMaterial;
    bool        m_sensitivityOk;
  };

  /**
   * @class JackknifeInfluence
   * @brief Computes jackknife influence diagnostics and the authoritative
   * reliability decision for the BCa acceleration parameter â.
   *
   * Given the raw leave-one-out jackknife deviations d_i = jk_avg − jk_i,
   * this class computes:
   *
   *   1. â from the full jackknife, using the same formula as
   *      BCaBootStrap::calculateBCaBounds:
   *          â = Σd³ / (6 × (Σd²)^1.5)
   *
   *   2. Dominance and cancellation diagnostics (reported, not gating):
   *          maxInfluenceFraction = max_i(|d_i³|) / Σ|d_j³|
   *          cancellationRatio    = |Σd³| / Σ|d³|
   *      The denominator for dominance is Σ|d³| (total absolute cubic
   *      influence), NOT |Σd³|; the signed net sum would inflate fractions
   *      under cancellation.
   *
   *   3. Leave-one-out sensitivity test on â itself:
   *          â_minus_top = (Σd³ − top_d³) / (6 × (Σd² − top_d²)^1.5)
   *          relChange   = |â − â_minus_top| / max(|â|, ε)
   *      where top_d is the observation with the largest |d³|. This measures
   *      directly whether a single observation drives â, rather than
   *      inferring it from the cubic-share proxy.
   *
   *   4. The authoritative isReliable() flag:
   *          reliable = (|â| < kAccelMaterialThreshold)
   *                     OR (relChange ≤ kSensitivityThreshold)
   *      The materiality short-circuit prevents spurious rejections when â
   *      is too small for any correction it applies to affect the interval.
   *      When â is material, the sensitivity test is the primary criterion.
   *
   * Called from BCaBootStrap::calculateBCaBounds() after the jackknife loop.
   * The result is stored and exposed via BCaBootStrap::getAccelerationReliability().
   *
   * Reference: Efron, B. (1987). JASA 82(397), eq. 6.7.
   */
  class JackknifeInfluence
  {
  public:
    /**
     * @brief Computes the full reliability result from raw jackknife deviations.
     *
     * @param d  Per-observation jackknife deviations d_i = jk_avg − jk_i from
     *           the jackknife loop.
     * @return   AccelerationReliability populated with â, the perturbed â
     *           (top-observation removed), their relative change, the
     *           materiality flag, the sensitivity flag, the legacy dominance
     *           diagnostics, and the authoritative reliability decision.
     */
    static AccelerationReliability compute(const std::vector<double>& d)
    {
      const std::size_t n = d.size();

      // Empty input: no jackknife information. No dominance possible,
      // â = 0 by convention, reliability vacuously true.
      if (n == 0)
        {
          return AccelerationReliability(true, 0.0, 0, 0, 1.0,
                                         0.0, 0.0, 0.0, false, true);
        }

      // Single pass: accumulate signed cubic, absolute cubic, and squared
      // sums while tracking the top-|d³| observation.
      double      sumSignedCubic = 0.0;
      double      sumAbsCubic    = 0.0;
      double      sumD2          = 0.0;
      double      maxAbsCubic    = 0.0;
      std::size_t maxIdx         = 0;

      for (std::size_t i = 0; i < n; ++i)
        {
          const double di   = d[i];
          const double d2i  = di * di;
          const double d3i  = d2i * di;
          const double abs3 = std::fabs(d3i);

          sumSignedCubic += d3i;
          sumAbsCubic    += abs3;
          sumD2          += d2i;

          if (abs3 > maxAbsCubic)
            {
              maxAbsCubic = abs3;
              maxIdx      = i;
            }
        }

      // Total absolute cubic influence negligible: every LOO contribution is
      // negligible, so â ≈ 0 and BCa degenerates to plain BC. No meaningful
      // dominance or sensitivity possible. Cancellation ratio 1.0 by
      // convention; material/sensitivityOk reflect the near-zero â.
      if (sumAbsCubic <= 1e-100)
        {
          return AccelerationReliability(true, 0.0, 0, 0, 1.0,
                                         0.0, 0.0, 0.0, false, true);
        }

      // Cancellation ratio: |Σd³| / Σ|d³|. Near 1 → well-conditioned.
      const double cancellationRatio = std::fabs(sumSignedCubic) / sumAbsCubic;

      // Dominance fraction (diagnostic only — no longer a gate).
      const double maxFrac = maxAbsCubic / sumAbsCubic;

      // Legacy dominance count: observations with fraction >= the old
      // kDominanceThreshold. Retained for observability; no effect on
      // the reliability decision.
      std::size_t nDominant = 0;
      for (std::size_t i = 0; i < n; ++i)
        {
          const double d2i  = d[i] * d[i];
          const double abs3 = std::fabs(d2i * d[i]);
          if (abs3 / sumAbsCubic > AccelerationReliability::kDominanceThreshold)
            ++nDominant;
        }

      // â from the full jackknife. Matches BCaBootStrap's computation
      // byte-for-byte (modulo Decimal↔double rounding).
      double a = 0.0;
      if (sumD2 > 1e-100)
        {
          const double d15 = std::pow(sumD2, 1.5);
          if (d15 > 1e-100)
            a = sumSignedCubic / (6.0 * d15);
        }

      // TIER 1 — materiality short-circuit condition.
      const bool accelMaterial =
        std::isfinite(a) &&
        std::fabs(a) >= AccelerationReliability::kAccelMaterialThreshold;

      // TIER 2 — leave-one-out sensitivity test. Recompute â with the
      // top-|d³| observation removed and compare magnitude.
      double aWithoutTop = 0.0;
      {
        const double topD  = d[maxIdx];
        const double topD2 = topD * topD;
        const double topD3 = topD2 * topD;
        const double numR  = sumSignedCubic - topD3;
        const double denR  = sumD2          - topD2;

        if (denR > 1e-100)
          {
            const double dr15 = std::pow(denR, 1.5);
            if (dr15 > 1e-100)
              aWithoutTop = numR / (6.0 * dr15);
          }
      }

      // Floor on the relative-change denominator so that tiny â values do
      // not produce spuriously large relChange from numerical noise.
      // In practice accelMaterial gates this downstream, but computing a
      // sensible value keeps the diagnostic output interpretable.
      constexpr double kAccelFloor = 1e-6;
      const double relChange =
        (std::isfinite(a) && std::isfinite(aWithoutTop))
          ? std::fabs(a - aWithoutTop)
              / std::max(std::fabs(a), kAccelFloor)
          : std::numeric_limits<double>::infinity();

      const bool sensitivityOk =
        std::isfinite(relChange) &&
        relChange <= AccelerationReliability::kSensitivityThreshold;

      // AUTHORITATIVE RELIABILITY DECISION
      //   If â is not material, BCa correction is negligible regardless of
      //   any dominance pathology, so the interval is not at risk → reliable.
      //   Otherwise, use the sensitivity test as the primary criterion.
      const bool reliable = !accelMaterial || sensitivityOk;

      return AccelerationReliability(reliable,
                                     maxFrac,
                                     maxIdx,
                                     nDominant,
                                     cancellationRatio,
                                     a,
                                     aWithoutTop,
                                     relChange,
                                     accelMaterial,
                                     sensitivityOk);
    }
  };

  /**
   * @class BcaTransformStability
   * @brief Diagnostic result for the BCa percentile-transform step.
   *
   * The BCa adjusted percentiles are computed via (Efron 1987, eq. 6.8):
   *
   *   α₁ = Φ( z₀ + (z₀ + zα_lo) / (1 − a·(z₀ + zα_lo)) )
   *   α₂ = Φ( z₀ + (z₀ + zα_hi) / (1 − a·(z₀ + zα_hi)) )
   *
   * The denominator  1 − a·(z₀ + zα)  can approach zero when |a| is large and
   * z₀ + zα ≈ 1/a.  Near that singularity the adjusted z-score explodes in
   * magnitude and can flip sign abruptly as the denominator crosses zero,
   * causing the adjusted percentile to jump toward 0 or 1 very aggressively.
   *
   * This class captures two diagnostics around that singularity, following the
   * same pattern as AccelerationReliability for the jackknife/acceleration step:
   *
   *   isStable()   — false if either denominator is within kSingularityEpsilon
   *                  of zero.  When false the BCa transform is near-singular;
   *                  the clamped bounds are a best-effort fallback, not a
   *                  statistically reliable interval.
   *
   *   isMonotone() — false if α₁ > α₂ after the transform.  A well-behaved BCa
   *                  mapping must be monotone (α₁ ≤ α₂).  Inversion signals
   *                  severe numerical instability or a sign-flip through the
   *                  singularity.  The bound computation silently swaps the
   *                  indices in this case; this flag makes the event visible.
   *
   * getDenomLo() / getDenomHi() expose the raw denominator values so callers
   * can assess the proximity to the singularity quantitatively.
   *
   * In practice, isStable() is false only when the acceleration parameter |a|
   * is large (which AccelerationReliability already flags independently) and
   * the nominal quantile z_alpha happens to nearly cancel 1/a.  Both conditions
   * must hold simultaneously, so near-singularity in the transform is rare for
   * well-behaved data.  The diagnostic exists for observability, not for altering
   * the computation itself.
   */
  class BcaTransformStability
  {
  public:
    /// Denominators whose absolute value is below this threshold are considered
    /// near-singular.  Matches the guard value recommended by the code review.
    static constexpr double kSingularityEpsilon = 1e-10;

    /**
     * @brief Constructs a fully-computed stability result.
     *
     * @param isStable    True if both |denom_lo| and |denom_hi| exceed
     *                    kSingularityEpsilon.
     * @param isMonotone  True if α₁ ≤ α₂ (mapping is order-preserving).
     * @param denomLo     1 − a·(z₀ + zα_lo): lower denominator value.
     * @param denomHi     1 − a·(z₀ + zα_hi): upper denominator value.
     */
    BcaTransformStability(bool   isStable,
                          bool   isMonotone,
                          double denomLo,
                          double denomHi)
      : m_isStable(isStable),
        m_isMonotone(isMonotone),
        m_denomLo(denomLo),
        m_denomHi(denomHi)
    {}

    /// True if both BCa transform denominators are safely away from zero.
    /// False signals near-singular behaviour; the clamped bounds are a
    /// best-effort fallback.
    bool   isStable()    const { return m_isStable; }

    /// True if the BCa mapping preserved order (α₁ ≤ α₂).
    /// False signals a sign-flip through the singularity or severe instability.
    bool   isMonotone()  const { return m_isMonotone; }

    /// 1 − a·(z₀ + zα_lo).  Values near zero indicate near-singularity on the
    /// lower tail.
    double getDenomLo()  const { return m_denomLo; }

    /// 1 − a·(z₀ + zα_hi).  Values near zero indicate near-singularity on the
    /// upper tail.
    double getDenomHi()  const { return m_denomHi; }

  private:
    bool   m_isStable;
    bool   m_isMonotone;
    double m_denomLo;
    double m_denomHi;
  };

  /**
   * @class BCaBootStrap
   * @brief Bias-Corrected and Accelerated (BCa) bootstrap confidence intervals.
   *
   * Implements the BCa method from Efron & Tibshirani (1993), which provides
   * second-order accurate confidence intervals by correcting for bias (z0) and
   * skewness (acceleration parameter a).
   *
   * VALIDITY CONSTRAINTS:
   * BCa assumes the statistic's sampling distribution can be approximated by
   * an Edgeworth expansion. This assumption breaks down when:
   *
   *   - |z0| > 0.6:  Extreme bias in the bootstrap distribution
   *   - |a|  > 0.25: Extreme skewness (Hall 1992, Efron 1987)
   *
   * When these thresholds are exceeded, the BCa interval may have poor coverage.
   * Users should:
   *   1. Check getZ0() and getAcceleration() after calculation
   *   2. Consider using PercentileT or MOutOfN bootstrap for extreme cases
   *   3. Or use AutoBootstrapSelector, which automatically handles these checks
   *
   * TRANSFORM STABILITY:
   * After calculation, getBcaTransformStability() exposes two additional
   * diagnostics about the BCa percentile-transform step (Efron 1987, eq. 6.8):
   *
   *   isStable()   — false if either denominator 1 − a·(z₀ + zα) was within
   *                  BcaTransformStability::kSingularityEpsilon of zero.
   *                  The computation still proceeds (bounds are clamped), but
   *                  the result should be treated as unreliable.
   *
   *   isMonotone() — false if the adjusted percentiles were inverted (α₁ > α₂).
   *                  The bound indices are silently swapped to prevent an invalid
   *                  result; this flag makes the event visible to the caller.
   *
   * GENERALIZATION (trade-level bootstrap):
   *   The 5th template parameter SampleType (default: Decimal) controls the
   *   element type of the input data vector and the resampler's output type.
   *
   *   Bar-level (existing, default):
   *     BCaBootStrap<Decimal>
   *     BCaBootStrap<Decimal, StationaryBlockResampler<Decimal>>
   *     -- SampleType defaults to Decimal; behaviour is identical to before.
   *
   *   Trade-level (new):
   *     BCaBootStrap<Decimal,
   *                  IIDResampler<Trade<Decimal>>,
   *                  randutils::mt19937_rng,
   *                  void,
   *                  Trade<Decimal>>
   *     -- m_returns holds std::vector<Trade<Decimal>>
   *     -- StatFn maps std::vector<Trade<Decimal>> -> Decimal
   *     -- Sampler produces std::vector<Trade<Decimal>>
   *     -- All BCa math (z0, a, bounds) still operates on Decimal throughout.
   *
   * All existing code with 1–4 explicit template parameters compiles unchanged.
   *
   * @tparam Decimal     Numeric type for statistics and bounds (e.g., dec::decimal<8>).
   * @tparam Sampler     Resampling policy (default: IIDResampler<Decimal>).
   * @tparam Rng         Random number generator type (default: randutils::mt19937_rng).
   * @tparam Provider    Optional per-replicate RNG provider for CRN (default: void).
   * @tparam SampleType  Element type of the input data vector (default: Decimal).
   *                     Set to Trade<Decimal> for trade-level bootstrapping.
   * @tparam Executor    Parallel execution policy for the bootstrap resampling loop
   *                     (default: concurrency::SingleThreadExecutor).
   *                     Any executor from ParallelExecutors.h may be supplied:
   *                       - SingleThreadExecutor  : serial, deterministic (default)
   *                       - ThreadPoolExecutor<N> : fixed N-thread pool
   *                       - StdAsyncExecutor      : std::async per chunk
   *                       - BoostRunnerExecutor   : Boost runner thread pool
   *                     All existing code with 1-5 explicit template parameters
   *                     compiles unchanged.
   *
   * @see AutoBootstrapSelector for automatic method selection based on diagnostics
   *
   * References:
   *   - Efron, B. (1987). JASA 82(397), 171-185
   *   - Efron & Tibshirani (1993). An Introduction to the Bootstrap, Ch. 14
   *   - Hall, P. (1992). The Bootstrap and Edgeworth Expansion, Sec. 3.6
   */
  template <class Decimal,
            class Sampler    = IIDResampler<Decimal>,
            class Rng        = randutils::mt19937_rng,
            class Provider   = void,
            class SampleType = Decimal,
            class Executor   = concurrency::SingleThreadExecutor>
  class BCaBootStrap
  {
  public:
    /**
     * @brief Statistic function type: maps a sample vector to a Decimal result.
     *
     * When SampleType = Decimal (default/bar-level):
     *   StatFn = std::function<Decimal(const std::vector<Decimal>&)>
     *   -- identical to the previous definition; all existing code compiles unchanged.
     *
     * When SampleType = Trade<Decimal> (trade-level):
     *   StatFn = std::function<Decimal(const std::vector<Trade<Decimal>>&)>
     *   -- statistics such as GeoMeanStat provide operator()(const std::vector<Trade<Decimal>>&)
     *      and satisfy this typedef directly, with no adapter needed.
     */
    using StatFn = std::function<Decimal(const std::vector<SampleType>&)>;

    // -------------------------------------------------------------------------
    // Constructors
    //
    // All constructors are identical to the original except that `returns` is
    // now std::vector<SampleType> rather than std::vector<Decimal>. When
    // SampleType = Decimal (the default) the signatures are byte-for-byte
    // identical to the originals and all existing call sites compile unchanged.
    // -------------------------------------------------------------------------

    /**
     * @brief Default-statistic constructor (legacy-compatible).
     *
     * Uses StatUtils<Decimal>::computeMean as the statistic. This constructor
     * is only appropriate when SampleType = Decimal, since computeMean expects
     * a flat vector of Decimal. For trade-level use, supply a statistic explicitly.
     */
    BCaBootStrap(const std::vector<SampleType>& returns,
                 unsigned int num_resamples,
                 double confidence_level = 0.95,
		 IntervalType interval_type = IntervalType::TWO_SIDED,
                 std::shared_ptr<Executor> exec = nullptr)
      : m_returns(returns),
        m_num_resamples(num_resamples),
        m_confidence_level(confidence_level),
        m_statistic(&mkc_timeseries::StatUtils<Decimal>::computeMean),
        m_sampler(Sampler{}),
        m_is_calculated(false),
        m_z0(0.0),
        m_accel(DecimalConstants<Decimal>::DecimalZero),
	m_interval_type(interval_type),
        m_exec(exec ? std::move(exec) : std::make_shared<Executor>())
    {
      validateConstructorArgs();
    }

    /**
     * @brief Custom-statistic constructor (legacy-compatible).
     */
    BCaBootStrap(const std::vector<SampleType>& returns,
                 unsigned int num_resamples,
                 double confidence_level,
                 StatFn statistic,
		 IntervalType interval_type = IntervalType::TWO_SIDED,
                 std::shared_ptr<Executor> exec = nullptr)
      : m_returns(returns),
        m_num_resamples(num_resamples),
        m_confidence_level(confidence_level),
        m_statistic(std::move(statistic)),
        m_sampler(Sampler{}),
        m_is_calculated(false),
        m_z0(0.0),
        m_accel(DecimalConstants<Decimal>::DecimalZero),
	m_interval_type(interval_type),
        m_exec(exec ? std::move(exec) : std::make_shared<Executor>())
    {
      if (!m_statistic)
        throw std::invalid_argument("BCaBootStrap: statistic function must be valid.");
      validateConstructorArgs();
    }

    /**
     * @brief Custom-statistic + custom-sampler constructor (legacy-compatible).
     */
    BCaBootStrap(const std::vector<SampleType>& returns,
                 unsigned int num_resamples,
                 double confidence_level,
                 StatFn statistic,
                 Sampler sampler,
		 IntervalType interval_type = IntervalType::TWO_SIDED,
                 std::shared_ptr<Executor> exec = nullptr)
      : m_returns(returns),
        m_num_resamples(num_resamples),
        m_confidence_level(confidence_level),
        m_statistic(std::move(statistic)),
        m_sampler(std::move(sampler)),
        m_is_calculated(false),
        m_z0(0.0),
        m_accel(DecimalConstants<Decimal>::DecimalZero),
	m_interval_type(interval_type),
        m_exec(exec ? std::move(exec) : std::make_shared<Executor>())
    {
      if (!m_statistic)
        throw std::invalid_argument("BCaBootStrap: statistic function must be valid.");
      validateConstructorArgs();
    }

    /**
     * @brief Full constructor with RNG Provider (CRN-friendly). Enabled only when
     * Provider != void.
     */
    template <class P = Provider, std::enable_if_t<!std::is_void_v<P>, int> = 0>
    BCaBootStrap(const std::vector<SampleType>& returns,
                 unsigned int num_resamples,
                 double confidence_level,
                 StatFn statistic,
                 Sampler sampler,
                 const P& provider,
		 IntervalType interval_type = IntervalType::TWO_SIDED,
                 std::shared_ptr<Executor> exec = nullptr)
      : m_returns(returns),
        m_num_resamples(num_resamples),
        m_confidence_level(confidence_level),
        m_statistic(std::move(statistic)),
        m_sampler(std::move(sampler)),
        m_provider(provider),
        m_is_calculated(false),
        m_z0(0.0),
        m_accel(DecimalConstants<Decimal>::DecimalZero),
	m_interval_type(interval_type),
        m_exec(exec ? std::move(exec) : std::make_shared<Executor>())
    {
      if (!m_statistic)
        throw std::invalid_argument("BCaBootStrap: statistic function must be valid.");
      validateConstructorArgs();
    }

    virtual ~BCaBootStrap() = default;

    // -------------------------------------------------------------------------
    // Public accessors (unchanged from original)
    // -------------------------------------------------------------------------

    Decimal getMean() const
    {
      ensureCalculated();
      return m_theta_hat;
    }

    Decimal getStatistic() const { return getMean(); }

    Decimal getLowerBound() const
    {
      ensureCalculated();
      return m_lower_bound;
    }

    Decimal getUpperBound() const
    {
      ensureCalculated();
      return m_upper_bound;
    }

    double getZ0() const
    {
      ensureCalculated();
      return m_z0;
    }

    Decimal getAcceleration() const
    {
      ensureCalculated();
      return m_accel;
    }

    /**
     * @brief Returns the jackknife influence analysis for the acceleration estimate.
     *
     * Provides two diagnostics:
     *
     *   isReliable()         — false if any single LOO observation contributes
     *                          more than 50% of the total absolute cubic influence
     *                          Σ|d³|. When false, â is that observation's artifact
     *                          rather than a distributional property, regardless of
     *                          â's magnitude, z0, or skew_boot.
     *
     *   isCancellationHeavy() — true if |Σd³| / Σ|d³| < kCancellationThreshold,
     *                          indicating the signed cubic sum is severely eroded
     *                          by opposing-sign contributions. When true, â ≈ 0
     *                          and BCa degenerates toward plain BC. This is a soft
     *                          diagnostic, not a hard failure: degeneration to BC
     *                          is acceptable behaviour.
     *
     * The tournament (AutoBootstrapSelector) uses isReliable() as a hard gate.
     * isCancellationHeavy() is available for inspection or soft-penalty use.
     */
    AccelerationReliability getAccelerationReliability() const
    {
      ensureCalculated();
      return m_accelReliability.value(); // safe: ensureCalculated() guarantees population
    }

    bool isReliable() const
    {
      ensureCalculated();
      if (!std::isfinite(m_z0))
	return false;

      const auto& accelReliability     = m_accelReliability.value();
      const auto& transformStability   = m_bcaTransformStability.value();
      const double absZ0               = std::fabs(m_z0);
      const double absAcceleration     = std::fabs(num::to_double(m_accel));
    
      return accelReliability.isReliable()
	&& absZ0          <= AutoBootstrapConfiguration::kBcaZ0HardLimit
	&& absAcceleration <= AutoBootstrapConfiguration::kBcaAHardLimit
	&& transformStability.isStable()
	&& transformStability.isMonotone();      
    }

    /**
     * @brief Returns stability diagnostics for the BCa percentile-transform step.
     *
     * Provides two diagnostics for the denominator  1 − a·(z₀ + zα)  in the
     * BCa transform (Efron 1987, eq. 6.8):
     *
     *   isStable()   — false if either denominator was within
     *                  BcaTransformStability::kSingularityEpsilon of zero.
     *                  When false the transform was near-singular; the bounds
     *                  are a clamped best-effort result, not a reliable interval.
     *
     *   isMonotone() — false if the adjusted percentiles were inverted (α₁ > α₂).
     *                  The bound indices are silently swapped; this flag surfaces
     *                  the event for diagnostics and downstream decision logic.
     *
     * getDenomLo() / getDenomHi() expose the raw denominator values so callers
     * can assess their proximity to zero quantitatively.
     *
     * This diagnostic is populated by calculateBCaBounds(). For the degenerate
     * all-equal path, isStable() and isMonotone() are both true by convention
     * (the BCa transform is never applied in that case).
     */
    BcaTransformStability getBcaTransformStability() const
    {
      ensureCalculated();
      return m_bcaTransformStability.value(); // safe: ensureCalculated() guarantees population
    }

    double getConfidenceLevel() const
    {
      return m_confidence_level;
    }

    unsigned int getNumResamples() const
    {
      return m_num_resamples;
    }

    /**
     * @brief Configures the tail ratio used to place the finite display bound
     * on the irrelevant side of a one-sided BCa interval.
     *
     * The irrelevant-side quantile is computed as alpha / ratio.  A larger
     * value pushes that bound deeper into the tail (more extreme).  This
     * setting has no effect on two-sided intervals, and no effect on the
     * meaningful bound of a one-sided interval.
     *
     * @param ratio  Must be >= 2.0.  Default is 1000.0.
     * @throws std::invalid_argument if ratio < 2.0.
     */
    void setOneSidedTailRatio(double ratio)
    {
      if (ratio < 2.0)
        throw std::invalid_argument(
          "BCaBootStrap: one-sided tail ratio must be >= 2.0.");
      m_one_sided_tail_ratio = ratio;
    }

    double getOneSidedTailRatio() const { return m_one_sided_tail_ratio; }

    /**
     * @brief Returns the original sample size n.
     *
     * For bar-level bootstrapping (SampleType = Decimal) this is the number of
     * return bars. For trade-level bootstrapping (SampleType = Trade<Decimal>)
     * this is the number of trades.
     */
    std::size_t getSampleSize() const
    {
      return m_returns.size();
    }

    /**
     * @brief Returns the vector of bootstrap statistics {θ*_b} in generation order.
     */
    const std::vector<Decimal>& getBootstrapStatistics() const
    {
      ensureCalculated();
      return m_bootstrapStats;
    }

    /**
     * @brief Returns a pragmatic finite display bound for one-sided BCa intervals.
     *
     * CONVENTION — NOT textbook BCa:
     * A textbook one-sided BCa interval is half-open: one endpoint is the
     * BCa-adjusted quantile for the relevant tail, and the other side is
     * conceptually ±∞ (or the sample extremum).  This class instead returns a
     * *finite* bound on the "irrelevant" side for display and reporting
     * purposes.
     *
     * For ONE_SIDED_LOWER: only getLowerBound() is statistically meaningful.
     * getUpperBound() is a finite placeholder for +∞, computed by pushing the
     * irrelevant tail to alpha / tail_ratio (default: alpha / 1000).
     * Callers should ignore getUpperBound() in this mode, and vice-versa for
     * ONE_SIDED_UPPER.
     *
     * This method is static so it can be called without an instance (e.g. in
     * unit tests).  Internal BCa computation passes m_one_sided_tail_ratio
     * explicitly so the configurable value is honoured at runtime.
     *
     * @param alpha       The tail probability for the meaningful side.
     * @param is_upper    true  → compute the extreme upper display bound
     *                    false → compute the extreme lower display bound
     * @param tail_ratio  Divisor applied to alpha (default 1000).  A larger
     *                    value pushes the display bound deeper into the tail.
     * @return A quantile probability for the extreme/irrelevant side.
     */
    static double computeExtremeQuantile(double alpha,
                                         bool   is_upper,
                                         double tail_ratio = 1000.0) noexcept
    {
      const double extreme_tail_prob = alpha / tail_ratio;
      return is_upper ? (1.0 - extreme_tail_prob) : extreme_tail_prob;
    }

  protected:
    // -------------------------------------------------------------------------
    // Data & config
    //
    // m_returns is now std::vector<SampleType>. When SampleType = Decimal this
    // is identical to the original. When SampleType = Trade<Decimal> it holds
    // the trade population from which bootstrap resamples are drawn.
    //
    // NOTE: stored by value (not reference) to prevent dangling-reference UB
    // under lazy evaluation. ensureCalculated() may defer calculateBCaBounds()
    // until the first accessor call, by which time a caller-owned vector could
    // have gone out of scope. Owning the copy eliminates that hazard entirely.
    // -------------------------------------------------------------------------
    const std::vector<SampleType> m_returns;
    unsigned int                   m_num_resamples;
    double                         m_confidence_level;
    StatFn                         m_statistic;
    Sampler                        m_sampler;

    // Provider storage: minimal (1 byte + padding) when Provider = void.
    // char is not an empty class, so [[no_unique_address]] cannot elide it.
    // The overhead is negligible; an empty struct could eliminate it entirely.
    [[no_unique_address]]
    std::conditional_t<std::is_void_v<Provider>, char, Provider> m_provider{};

    bool m_is_calculated;

    // Results
    Decimal m_theta_hat{};
    Decimal m_lower_bound{};
    Decimal m_upper_bound{};

    // BCa diagnostics
    double               m_z0;
    Decimal              m_accel;
    std::optional<AccelerationReliability>  m_accelReliability;        // populated by calculateBCaBounds()
    std::optional<BcaTransformStability>    m_bcaTransformStability;   // populated by calculateBCaBounds()
    std::vector<Decimal> m_bootstrapStats;   // bootstrap θ*'s (unsorted)
    IntervalType         m_interval_type;

    // Controls how far into the extreme tail the finite "display bound" is
    // placed on the irrelevant side of a one-sided BCa interval.
    // See computeExtremeQuantile() for full convention documentation.
    // Default: 1000 (alpha / 1000).  Exposed via setOneSidedTailRatio().
    double               m_one_sided_tail_ratio{1000.0};

    // Persistent parallel executor — constructed once per instance, reused across
    // every calculateBCaBounds() call.  Stored as shared_ptr so the implicitly-
    // generated copy constructor (shared_ptr copy) keeps the pool alive in both
    // the original and the copy without a null-pointer hazard.
    mutable std::shared_ptr<Executor> m_exec;

    // Test hooks
    void setStatistic(const Decimal& theta) { m_theta_hat = theta; }
    void setMean(const Decimal& theta)      { m_theta_hat = theta; }
    void setLowerBound(const Decimal& lb)   { m_lower_bound = lb; }
    void setUpperBound(const Decimal& ub)   { m_upper_bound = ub; }

    static double computeAlpha(double confidence_level, IntervalType type)
    {
      const double tail_prob = 1.0 - confidence_level;
      switch (type)
	{
	case IntervalType::TWO_SIDED:     return tail_prob * 0.5;
	case IntervalType::ONE_SIDED_LOWER: return tail_prob;
	case IntervalType::ONE_SIDED_UPPER: return tail_prob;
	default:                           return tail_prob * 0.5;
	}
    }

    void validateConstructorArgs() const
    {
      if (m_returns.empty())
        throw std::invalid_argument("BCaBootStrap: input returns vector cannot be empty.");
      if (m_num_resamples < 100u)
        throw std::invalid_argument("BCaBootStrap: number of resamples should be at least 100.");
      if (m_confidence_level <= 0.0 || m_confidence_level >= 1.0)
        throw std::invalid_argument("BCaBootStrap: confidence level must be between 0 and 1.");
    }

    void ensureCalculated() const
    {
      if (!m_is_calculated)
        const_cast<BCaBootStrap*>(this)->calculateBCaBounds();
    }

    /**
     * @brief Core BCa computation.
     *
     * Changes from the original implementation:
     *
     *   1. The resampler call produces std::vector<SampleType> rather than
     *      std::vector<Decimal>. When SampleType = Decimal this is identical.
     *      When SampleType = Trade<Decimal> the resampler returns a bootstrap
     *      sample of Trade objects, which the statistic then maps to Decimal.
     *
     *   2. The jackknife call is now resolved against the templated jackknife
     *      on IIDResampler (or StationaryBlockResampler), which deduces the
     *      return type as Decimal regardless of SampleType.
     *
     *   3. count_equal is tracked alongside count_less and the mid-rank tie
     *      correction is applied when computing z0, making BCa correct for
     *      discrete statistics (e.g. consecutive losers, win-rate).
     *
     *   4. The |a| < 1e-12 short-circuit in the BCa percentile formula has
     *      been removed. The full formula is always used (when z0 is finite),
     *      which naturally reduces to the correct BC result when a ≈ 0.
     *
     *   5. m_theta_hat is no longer overwritten in the degenerate all-equal
     *      path; it retains the value computed from the original sample.
     *
     *   6. The BCa transform denominators (1 − a·(z₀ + zα)) are computed
     *      explicitly before dividing, and the results are stored in
     *      m_bcaTransformStability. This records near-singularity (either
     *      denominator within BcaTransformStability::kSingularityEpsilon of
     *      zero) and non-monotone mapping (α₁ > α₂) without changing any
     *      existing clamping or index-swap behaviour.
     *
     * All z0, acceleration, and bound calculations operate on std::vector<Decimal>
     * and are unaffected by the SampleType generalization.
     */
    virtual void calculateBCaBounds()
    {
      if (m_is_calculated) return;

      const size_t n = m_returns.size();
      if (n < 2)
        throw std::invalid_argument("BCa bootstrap requires at least 2 data points.");

      // (1) θ̂ on original sample
      m_theta_hat = m_statistic(m_returns);

      // (2) Bootstrap replicates
      //
      // We track both count_less (θ*_b < θ̂) and count_equal (θ*_b == θ̂) so
      // that step (3) can apply the mid-rank tie correction for z0.  For
      // continuous statistics (geometric mean, profit factor) count_equal will
      // essentially always be zero and the correction has no effect.  For
      // discrete statistics (consecutive losers, win-rate, integer P&L) many
      // replicates may equal θ̂ exactly, and the strict-< definition
      // systematically underestimates z0; the mid-rank correction
      //   prop_less_adj = (count_less + 0.5 * count_equal) / B
      // is the standard remedy (Efron & Tibshirani 1993, §14.3 footnote).
      // (2) Bootstrap replicates — parallelized via Executor policy.
      //
      // Design mirrors PercentileTBootstrap::run_impl():
      //
      //   boot_stats is pre-sized rather than push_back'd, so each parallel task
      //   writes to its own disjoint index with no synchronization on the vector.
      //
      //   count_less / count_equal are std::atomic so concurrent increments are
      //   safe regardless of chunk granularity or executor choice.
      //
      //   Provider=void path: each parallel task uses a thread_local Rng instance,
      //   default-constructed once per worker thread. This avoids constructing Rng
      //   from std::seed_seq (as PercentileTBootstrap does), which is not universally
      //   supported — neither randutils::mt19937_rng nor user-defined generators like
      //   FixedRng have a std::seed_seq constructor. thread_local gives each worker
      //   thread its own independent RNG stream with no sharing or data races.
      //
      //   For SingleThreadExecutor: chunkSizeHint = m_num_resamples so the entire
      //   loop runs as one inline task on the calling thread. The single thread_local
      //   Rng is created once and advances through the full sequence, exactly
      //   equivalent to the original serial thread_local Rng path.
      //
      //   For randutils::mt19937_rng: default construction is auto-seeded with
      //   entropy, giving each worker thread a statistically independent stream.
      //
      //   Provider!=void path: m_provider.make_engine(b) is called inside each
      //   task; Provider thread-safety is the provider's responsibility (const
      //   method, matching the PercentileTBootstrap convention).
      //
      //   Sampler is copied per-task.  IIDResampler is stateless so the copy is
      //   trivial.  StationaryBlockResampler carries mutable m_geo, but each
      //   task copy owns its own distribution object driven by its own task_rng,
      //   so there is no shared mutable state after the copy.
      //
      //   m_statistic (std::function) is called concurrently; operator() is
      //   const, so this is safe as long as the wrapped callable is re-entrant —
      //   a requirement any pure bootstrap statistic satisfies by definition.
      //
      //   chunkSizeHint: parallel_for_chunked's auto-calculated chunk size is
      //   clamped to a minimum of 512 to guard against low-cost workloads. For
      //   bootstrap iterations the per-iteration cost is substantial (n RNG draws
      //   + statistic computation), so the 512 floor frequently over-chunks the
      //   work relative to the available hardware threads. For example, with
      //   B=25,000 and 24 hw threads the auto-chunk of 512 yields only 49 chunks
      //   (~2 rounds), giving ~68% parallel efficiency. Overriding with a hint
      //   targeting ~6 chunks per hw thread (the same ratio used by the
      //   auto-calculation before clamping) recovers near-linear scaling.
      //
      //   The hint adapts automatically to the executing machine:
      //     24-thread machine: hint = ceil(25000 / 144) = 174 → 144 chunks, ~97% eff.
      //     32-thread machine: hint = ceil(25000 / 192) = 131 → 191 chunks, ~99% eff.
      //
      //   A hint of 0 would re-engage the auto-calculation (including its 512
      //   clamp), so we floor at 1 to ensure the hint path is always taken.
      std::vector<Decimal>      boot_stats(m_num_resamples);
      std::atomic<unsigned int> count_less{0};
      std::atomic<unsigned int> count_equal{0};

      // m_exec is a persistent member — avoids constructing and joining a fresh
      // ThreadPoolExecutor (hardware_concurrency() threads) on every BCa call.
      // Compute chunk size hint for parallel_for_chunked.
      //
      // The hint is policy-aware: the correct value differs fundamentally
      // between single-threaded and parallel executors.
      //
      // SingleThreadExecutor:
      //   All tasks run inline on the calling thread regardless of chunk count.
      //   Submitting many small chunks therefore adds pure overhead: each chunk
      //   allocates a std::promise, invokes the lambda, and returns a future —
      //   all serially.  One chunk of size m_num_resamples eliminates that cost
      //   entirely while preserving identical numeric output.
      //
      // Parallel executors (ThreadPoolExecutor, StdAsyncExecutor, etc.):
      //   parallel_for_chunked's auto-calculated chunk size is clamped to a
      //   minimum of 512 to guard against low-cost workloads. Bootstrap
      //   iterations are expensive (n RNG draws + statistic computation), so
      //   the 512 floor over-chunks the work on high core-count machines.
      //   Example: B=25,000 on a 24-thread machine → 49 chunks (~2 rounds,
      //   ~68% efficiency). Overriding with a hint targeting ~6 chunks per
      //   hardware thread recovers near-linear scaling:
      //     24-thread: hint = ceil(25000/144) = 174 → 144 chunks, ~97% eff.
      //     32-thread: hint = ceil(25000/192) = 131 → 191 chunks, ~99% eff.
      //   Falls back to 1 on single-core or if hardware_concurrency() = 0.
      uint32_t chunkSizeHint;
      if constexpr (std::is_same_v<Executor, concurrency::SingleThreadExecutor>)
	{
	  // One chunk: the entire loop runs as a single inline task.
	  chunkSizeHint = static_cast<uint32_t>(m_num_resamples);
	}
      else
	{
	  // Parallel executor: target ~6 chunks per hardware thread.
	  constexpr unsigned int chunksPerThread = 6u;
	  const unsigned int hwThreads =
	    std::max(1u, static_cast<unsigned int>(std::thread::hardware_concurrency()));
	  chunkSizeHint = std::max(
	    1u,
	    static_cast<uint32_t>(
	      (static_cast<uint32_t>(m_num_resamples) + (hwThreads * chunksPerThread) - 1u)
	      / (hwThreads * chunksPerThread)));
	}

      if constexpr (std::is_void_v<Provider>)
	{
	  concurrency::parallel_for_chunked(
	    static_cast<uint32_t>(m_num_resamples), *m_exec,
	    [&](uint32_t chunk_begin, uint32_t chunk_end)
	    {
	      // One Rng instance per worker thread, default-constructed on first use.
	      // For randutils::mt19937_rng: auto-seeded with entropy — each thread
	      // gets a statistically independent stream at no cost to the caller.
	      // For SingleThreadExecutor: this is the calling thread's own instance,
	      // created once and advanced across all B iterations — identical
	      // behaviour to the original serial thread_local Rng path.
	      thread_local Rng task_rng;

	      // Accumulate into chunk-local counters to avoid cache-line bouncing
	      // on the shared atomics. A single fetch_add per chunk (below) is
	      // sufficient because all writes to boot_stats[b] target disjoint
	      // indices and need no synchronization of their own.
	      unsigned int local_less  = 0;
	      unsigned int local_equal = 0;

	      Sampler sampler_local = m_sampler;
	      for (uint32_t b = chunk_begin; b < chunk_end; ++b)
		{
		  const std::vector<SampleType> resample =
		    sampler_local(m_returns, n, task_rng);
		  const Decimal stat_b = m_statistic(resample);

		  boot_stats[b] = stat_b;
		  if      (stat_b <  m_theta_hat) ++local_less;
		  else if (stat_b == m_theta_hat) ++local_equal;
		}

	      count_less .fetch_add(local_less,  std::memory_order_relaxed);
	      count_equal.fetch_add(local_equal, std::memory_order_relaxed);
	    },
	    chunkSizeHint);
	}
      else
	{
	  // Provider path: deterministic per-replicate engines — naturally parallel.
	  concurrency::parallel_for_chunked(
	    static_cast<uint32_t>(m_num_resamples), *m_exec,
	    [&](uint32_t chunk_begin, uint32_t chunk_end)
	    {
	      // Same local-accumulator pattern as the Provider=void path above:
	      // flush to the shared atomics once per chunk, not once per replicate.
	      unsigned int local_less  = 0;
	      unsigned int local_equal = 0;

	      Sampler sampler_local = m_sampler;
	      for (uint32_t b = chunk_begin; b < chunk_end; ++b)
		{
		  Rng rng_b = m_provider.make_engine(static_cast<unsigned int>(b));

		  const std::vector<SampleType> resample =
		    sampler_local(m_returns, n, rng_b);
		  const Decimal stat_b = m_statistic(resample);

		  boot_stats[b] = stat_b;
		  if      (stat_b <  m_theta_hat) ++local_less;
		  else if (stat_b == m_theta_hat) ++local_equal;
		}

	      count_less .fetch_add(local_less,  std::memory_order_relaxed);
	      count_equal.fetch_add(local_equal, std::memory_order_relaxed);
	    },
	    chunkSizeHint);
	}

      // Early collapse: degenerate distribution (all replicates equal)
      bool all_equal = true;
      for (size_t i = 1; i < boot_stats.size(); ++i)
	{
	  if (!(boot_stats[i] == boot_stats[0])) { all_equal = false; break; }
	}
      if (all_equal)
	{
	  m_lower_bound    = boot_stats[0];
	  m_upper_bound    = boot_stats[0];
	  // m_theta_hat intentionally NOT overwritten: it was set correctly in
	  // step (1) as m_statistic(m_returns) on the original sample. Replacing
	  // it with boot_stats[0] (a replicate statistic) violates the invariant
	  // that getMean() returns the observed statistic, not a bootstrap value.
	  // In a truly degenerate case the two are numerically equal, but the
	  // semantic distinction matters for diagnostics and subclass overrides.
	  m_z0             = 0.0;
	  m_accel          = DecimalConstants<Decimal>::DecimalZero;
	  // Degenerate bootstrap: â = 0 by construction. Acceleration has no
	  // effect on the interval. No dominance or sensitivity pathology
	  // possible; cancellation ratio 1.0 by convention (no cubic signal
	  // to cancel); accel is not material so reliability is vacuously true.
	  m_accelReliability = AccelerationReliability(true,  // reliable
	                                               0.0,   // maxInfluenceFraction
	                                               0,     // maxInfluenceIndex
	                                               0,     // nDominant
	                                               1.0,   // cancellationRatio
	                                               0.0,   // accel
	                                               0.0,   // accelWithoutTop
	                                               0.0,   // accelRelativeChange
	                                               false, // accelMaterial
	                                               true); // sensitivityOk
	  // BCa transform is never applied in the degenerate case.
	  // isStable and isMonotone are both true by convention; denominator
	  // values are reported as 1.0 (the a=0 limit of 1 − a·(z₀ + zα)).
	  m_bcaTransformStability = BcaTransformStability(true, true, 1.0, 1.0);
	  m_bootstrapStats = boot_stats;
	  m_is_calculated  = true;
	  return;
	}

      m_bootstrapStats = boot_stats;

      // (3) Bias-correction z0
      // Apply mid-rank tie correction: credit each tied replicate as half a
      // "less-than".  For continuous statistics count_equal ≈ 0 and this
      // reduces to the classic formula.  For discrete statistics (e.g.
      // consecutive losers) this prevents systematic downward bias in z0.
      const double prop_less_raw =
	(static_cast<double>(count_less.load()) + 0.5 * static_cast<double>(count_equal.load()))
	/ static_cast<double>(m_num_resamples);
      const double prop_less =
	std::max(1e-10, std::min(1.0 - 1e-10, prop_less_raw));
      const double z0 = NormalDistribution::inverseNormalCdf(prop_less);
      m_z0            = z0;

      // (4) Acceleration a via jackknife.
      //
      // m_sampler.jackknife(m_returns, m_statistic) works for both paths:
      //
      //   Bar-level:   T = Decimal, StatFn maps vector<Decimal> -> Decimal
      //                jackknife returns std::vector<Decimal>  (n pseudo-values)
      //
      //   Trade-level: T = Trade<Decimal>, StatFn maps vector<Trade<Decimal>> -> Decimal
      //                jackknife returns std::vector<Decimal>  (n pseudo-values)
      //
      // In both cases jk_stats is std::vector<Decimal>, and all arithmetic below
      // is unchanged.
      const std::vector<Decimal> jk_stats =
	m_sampler.jackknife(m_returns, m_statistic);
      const size_t n_jk = jk_stats.size();

      Decimal jk_sum = DecimalConstants<Decimal>::DecimalZero;
      for (const auto& th : jk_stats) jk_sum += th;
      const Decimal jk_avg = jk_sum / Decimal(n_jk);

      double num_d = 0.0;  // Σ d³
      double den_d = 0.0;  // Σ d²

      // Per-observation raw jackknife deviations d_i = jk_avg − jk_stats[i].
      // JackknifeInfluence uses these to compute the dominance / cancellation
      // diagnostics AND the Tier-2 leave-one-out sensitivity test on â.
      std::vector<double> d_values(n_jk);

      for (std::size_t i = 0; i < n_jk; ++i)
	{
	  const double d  = num::to_double(jk_avg - jk_stats[i]);
	  const double d2 = d * d;
	  den_d      += d2;
	  num_d      += d2 * d;
	  d_values[i] = d;
	}

      Decimal a = DecimalConstants<Decimal>::DecimalZero;
      if (den_d > 1e-100)
	{
	  const double den15 = std::pow(den_d, 1.5);
	  if (den15 > 1e-100)
	    a = Decimal(num_d / (6.0 * den15));
	}
      m_accel = a;

      // Influence analysis + authoritative reliability decision.
      // JackknifeInfluence::compute() computes â internally from d_values
      // using the same formula above, applies the materiality short-circuit
      // (|â| < kAccelMaterialThreshold ⇒ reliable), and runs the leave-one-out
      // sensitivity test on â when â is material. The cubic-share dominance
      // and cancellation diagnostics are still reported (getMaxInfluenceFraction,
      // getCancellationRatio, etc.) but no longer gate reliability directly.
      m_accelReliability = JackknifeInfluence::compute(d_values);

      // (5) Adjusted percentiles → bounds
      //
      // BCa formula (Efron 1987, eq. 6.8):
      //   α₁ = Φ( z₀ + (z₀ + zα) / (1 − a·(z₀ + zα)) )
      //
      // When a ≈ 0 the denominator ≈ 1 and the formula naturally reduces to
      // the correct BC (bias-corrected) result Φ(2·z₀ + zα). We therefore do
      // NOT short-circuit for |a| < ε: doing so would skip the second z₀ term
      // and compute Φ(z₀ + zα) instead, which is wrong.
      //
      // The only fallback retained is for non-finite z₀ (±inf / NaN), which
      // indicates a completely degenerate bootstrap distribution. In that case
      // the BCa method has broken down regardless, and the unadjusted quantile
      // is used as a safe fallback.
      //
      // Denominators are computed explicitly before dividing so that values
      // near zero can be recorded in m_bcaTransformStability. The existing
      // clamp01 and min/max index guards are unchanged; the stability object
      // makes near-singularity and non-monotone events visible to callers
      // without altering the fallback behaviour.
      const double alpha = computeAlpha(m_confidence_level, m_interval_type);

      double z_alpha_lo, z_alpha_hi;
      switch (m_interval_type)
	{
	case IntervalType::TWO_SIDED:
	  z_alpha_lo = NormalDistribution::inverseNormalCdf(alpha);
	  z_alpha_hi = NormalDistribution::inverseNormalCdf(1.0 - alpha);
	  break;

	case IntervalType::ONE_SIDED_LOWER:
	  z_alpha_lo = NormalDistribution::inverseNormalCdf(alpha);
	  z_alpha_hi = NormalDistribution::inverseNormalCdf(
	    computeExtremeQuantile(alpha, true, m_one_sided_tail_ratio));
	  break;

	case IntervalType::ONE_SIDED_UPPER:
	  z_alpha_lo = NormalDistribution::inverseNormalCdf(
	    computeExtremeQuantile(alpha, false, m_one_sided_tail_ratio));
	  z_alpha_hi = NormalDistribution::inverseNormalCdf(1.0 - alpha);
	  break;

	default:
	  z_alpha_lo = NormalDistribution::inverseNormalCdf(alpha);
	  z_alpha_hi = NormalDistribution::inverseNormalCdf(1.0 - alpha);
	  break;
	}

      const double a_d       = num::to_double(a);
      const bool   z0_finite = std::isfinite(z0);

      // BCa adjusted percentiles (Efron 1987, eq. 6.8).
      // Fallback when z0 is non-finite: BCa has completely broken down, so
      // fall back to the plain percentile bootstrap, which is simply Φ(zα).
      // Using Φ(z0 + zα) in this branch would propagate ±∞ into standardNormalCdf,
      // returning 0 or 1 and slamming the bound to the array extreme — the
      // opposite of a safe fallback.
      // In practice this branch is dead code: the [1e-10, 1-1e-10] clamping
      // of prop_less in step (3) ensures inverseNormalCdf always returns a
      // finite z0 (|z0| <= ~6.36). It is fixed here for mathematical correctness.
      //
      // Near-singularity guard: explicitly compute the denominators before
      // dividing so that near-zero values can be detected and recorded in
      // m_bcaTransformStability. The clamping below still prevents out-of-range
      // indices in all cases; the stability object makes the event observable.
      // When z0 is non-finite the denominators are reported as 1.0 by convention
      // (the BCa formula is not applied in that branch).
      const double denom_lo = z0_finite ? (1.0 - a_d * (z0 + z_alpha_lo)) : 1.0;
      const double denom_hi = z0_finite ? (1.0 - a_d * (z0 + z_alpha_hi)) : 1.0;

      const bool denom_stable =
	!z0_finite
	|| (std::fabs(denom_lo) >= BcaTransformStability::kSingularityEpsilon
	    && std::fabs(denom_hi) >= BcaTransformStability::kSingularityEpsilon);

      const double alpha1 =
	!z0_finite
	? NormalDistribution::standardNormalCdf(z_alpha_lo)
	: NormalDistribution::standardNormalCdf(
	    z0 + (z0 + z_alpha_lo) / denom_lo);

      const double alpha2 =
	!z0_finite
	? NormalDistribution::standardNormalCdf(z_alpha_hi)
	: NormalDistribution::standardNormalCdf(
	    z0 + (z0 + z_alpha_hi) / denom_hi);

      // Record transform stability before clamping / swapping so the flags
      // reflect the raw BCa output, not the post-correction values.
      const bool mapping_monotone = (alpha1 <= alpha2);
      m_bcaTransformStability =
        BcaTransformStability(denom_stable, mapping_monotone, denom_lo, denom_hi);

      const auto clamp01 = [](double v) noexcept {
        return (v <= 0.0) ? std::nextafter(0.0, 1.0)
	     : (v >= 1.0) ? std::nextafter(1.0, 0.0)
	     : v;
      };

      const double a1 = clamp01(alpha1);
      const double a2 = clamp01(alpha2);

      const int li = unbiasedIndex(std::min(a1, a2), m_num_resamples);
      const int ui = unbiasedIndex(std::max(a1, a2), m_num_resamples);

      std::vector<Decimal> work = boot_stats;
      std::nth_element(work.begin(), work.begin() + li, work.end());
      m_lower_bound = work[li];
      std::nth_element(work.begin(), work.begin() + ui, work.end());
      m_upper_bound = work[ui];

      m_is_calculated = true;
    }

  public:
    /**
     * @brief Converts a probability p to an array index for the bootstrap distribution.
     *
     * Implements Efron & Tibshirani (1993), Eq 14.15: index = ⌊p(B+1)⌋ - 1
     * Clamped to [0, B-1] to handle edge cases where p ≈ 0 or p ≈ 1.
     */
    static inline int unbiasedIndex(double p, unsigned int B) noexcept
    {
      int idx = static_cast<int>(
        std::floor(p * (static_cast<double>(B) + 1.0))) - 1;
      if (idx < 0) idx = 0;
      const int maxIdx = static_cast<int>(B) - 1;
      if (idx > maxIdx) idx = maxIdx;
      return idx;
    }
  };

  // ------------------------------ Annualizer -----------------------------------

  /**
   * @brief Calculates an annualization factor based on a given time frame.
   */
  inline double calculateAnnualizationFactor(TimeFrame::Duration timeFrame,
					     int intraday_minutes_per_bar = 0,
					     double trading_days_per_year = 252.0,
					     double trading_hours_per_day = 6.5)
  {
    return mkc_timeseries::computeAnnualizationFactor(timeFrame,
						      intraday_minutes_per_bar,
						      trading_days_per_year,
						      trading_hours_per_day);
  }

  /**
   * @class BCaAnnualizer
   * @brief Annualizes the mean and confidence interval bounds from a BCaBootStrap result.
   *
   * Accepts any BCaBootStrap instantiation regardless of Sampler, Rng, Provider,
   * or SampleType because it only reads getMean(), getLowerBound(), getUpperBound()
   * which always return Decimal.
   */
  template <class Decimal>
  class BCaAnnualizer
  {
  public:
    template <class Sampler, class Rng = randutils::mt19937_rng>
    BCaAnnualizer(const BCaBootStrap<Decimal, Sampler, Rng>& bca_results,
		  double annualization_factor)
    {
      init(bca_results, annualization_factor);
    }

    template <class Sampler, class Rng, class Provider,
	      std::enable_if_t<!std::is_void_v<Provider>, int> = 0>
    BCaAnnualizer(const BCaBootStrap<Decimal, Sampler, Rng, Provider>& bca_results,
		  double annualization_factor)
    {
      init(bca_results, annualization_factor);
    }

    /**
     * @brief Constructor that accepts any BCaBootStrap instantiation, including
     * those with a non-default SampleType (trade-level bootstrap).
     */
    template <class Sampler, class Rng, class Provider, class SampleType>
    BCaAnnualizer(
      const BCaBootStrap<Decimal, Sampler, Rng, Provider, SampleType>& bca_results,
      double annualization_factor)
    {
      init(bca_results, annualization_factor);
    }

    /**
     * @brief Constructor that accepts any BCaBootStrap instantiation with a
     * non-default Executor (6th template parameter).
     *
     * This overload handles the case where BCaBootStrap is instantiated with an
     * explicit Executor policy (e.g., ThreadPoolExecutor<N>). The three existing
     * overloads above only match instantiations where Executor = SingleThreadExecutor
     * (the default), so this 4th overload extends coverage without disturbing any
     * existing call site.
     */
    template <class Sampler, class Rng, class Provider, class SampleType, class Executor>
    BCaAnnualizer(
      const BCaBootStrap<Decimal, Sampler, Rng, Provider, SampleType, Executor>& bca_results,
      double annualization_factor)
    {
      init(bca_results, annualization_factor);
    }

    Decimal getAnnualizedMean()        const { return m_annualized_mean; }
    Decimal getAnnualizedLowerBound()  const { return m_annualized_lower_bound; }
    Decimal getAnnualizedUpperBound()  const { return m_annualized_upper_bound; }

  private:
    template <class BcaT>
    void init(const BcaT& bca_results, double annualization_factor)
    {
      if (!(annualization_factor > 0.0) || !std::isfinite(annualization_factor))
	throw std::invalid_argument("Annualization factor must be positive and finite.");

      const Decimal r_mean  = bca_results.getMean();
      const Decimal r_lower = bca_results.getLowerBound();
      const Decimal r_upper = bca_results.getUpperBound();

      using A = Annualizer<Decimal>;
      const auto trip = A::annualize_triplet(r_lower, r_mean, r_upper,
					     annualization_factor);
      m_annualized_mean        = trip.mean;
      m_annualized_lower_bound = trip.lower;
      m_annualized_upper_bound = trip.upper;
    }

    Decimal m_annualized_mean{};
    Decimal m_annualized_lower_bound{};
    Decimal m_annualized_upper_bound{};
  };

} // namespace mkc_timeseries

#endif // MKC_BCA_BOOTSTRAP_H