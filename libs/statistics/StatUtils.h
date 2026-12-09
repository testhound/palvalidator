/**
 * @file StatUtils.h
 * @brief Core statistical utilities for bootstrap confidence intervals and permutation tests.
 *
 * Provides StatisticSupport (lower-bound constraints), GeoMeanStat /
 * GeoMeanFromLogBarsStat (geometric-mean functors), StatUtils (arithmetic
 * mean, median, profit factor, skewness, kurtosis, quantile estimation),
 * and an extensible policy framework for robust log-profit-factor computation.
 *
 * Copyright (C) MKC Associates, LLC — All Rights Reserved.
 */

#pragma once
#include <vector>
#include <cmath>
#include <tuple>
#include <optional>
#include <random>
#include <functional>
#include <numeric> // Required for std::accumulate
#include <algorithm>
#include <cstddef>
#include <type_traits>
#include <array>
#include <cstdint>
#include <boost/container/small_vector.hpp>
#include <boost/math/special_functions/erf.hpp>
#include "DecimalConstants.h"
#include "number.h"
#include "decimal_math.h"
#include "TimeSeriesIndicators.h"
#include "TradeResampling.h"
#include "randutils.hpp"

namespace mkc_timeseries
{
  // Forward declare StatUtils so ComputeFast can reference it
  template <class Decimal> struct StatUtils;

  /**
   * @brief Value type encoding a lower-bound support constraint for a bootstrap statistic.
   *
   * Used by the automatic selector to penalise or reject intervals whose lower bound
   * violates the statistic's natural domain (e.g., profit factor must be > 0).
   */
  class StatisticSupport final
  {
  public:
    enum class LowerBoundMode : std::uint8_t
      {
	None,       // No lower-bound constraint
	NonStrict,  // Require lo >= bound (with epsilon tolerance)
	Strict      // Require lo >  bound (by epsilon)
      };

    // Factory: no constraint
    static constexpr StatisticSupport unbounded() noexcept
    {
      return StatisticSupport(LowerBoundMode::None, 0.0, 1e-12);
    }

    // Factory: lo >= bound (tolerant)
    static constexpr StatisticSupport nonStrictLowerBound(double bound,
							  double eps = 1e-12) noexcept
    {
      return StatisticSupport(LowerBoundMode::NonStrict, bound, eps);
    }

    // Factory: lo > bound (tolerant)
    static constexpr StatisticSupport strictLowerBound(double bound,
						       double eps = 1e-12) noexcept
    {
      return StatisticSupport(LowerBoundMode::Strict, bound, eps);
    }

    // Observers
    constexpr LowerBoundMode lowerBoundMode() const noexcept { return lower_bound_mode_; }
    constexpr bool hasLowerBound() const noexcept { return lower_bound_mode_ != LowerBoundMode::None; }
    constexpr double lowerBound() const noexcept { return lower_bound_; }
    constexpr double epsilon() const noexcept { return epsilon_; }

    // Convenience: does a candidate lower endpoint violate this support constraint?
    bool violatesLowerBound(double lo) const noexcept
    {
      if (lower_bound_mode_ == LowerBoundMode::None)
	return false;

      if (!std::isfinite(lo))
	return true;

      if (lower_bound_mode_ == LowerBoundMode::Strict)
	{
	  // Require lo > bound + eps
	  return !(lo > lower_bound_ + epsilon_);
	}

      // NonStrict: require lo >= bound - eps
      return !(lo >= lower_bound_ - epsilon_);
    }

  private:
    constexpr StatisticSupport(LowerBoundMode mode, double bound, double eps) noexcept
      : lower_bound_mode_(mode),
	lower_bound_(bound),
	epsilon_(eps)
    {}

    LowerBoundMode lower_bound_mode_;
    double lower_bound_;
    double epsilon_;
  };

  /**
     * @brief Shared winsorization logic for geometric mean calculations.
     *
     * @details
     * This helper encapsulates the adaptive winsorization strategy used by
     * both GeoMeanStat and GeoMeanFromLogBarsStat. It computes the number of
     * values to clip per tail (k) based on sample size and mode, then applies
     * symmetric winsorization in-place to a vector of log-space values.
     *
     * The winsorization strategy eliminates the discontinuity at n=30/31 that
     * existed in the original implementation by providing smooth adaptive
     * scaling across different sample sizes.
     *
     * MODES:
     * 0 = Legacy (hard cutoff at n=30, backward compatible)
     * 1 = Smooth fade (default, eliminates discontinuity)
     * 2 = Always on (constant alpha, no fade)
     *
     * SCALING (Mode 1 - Smooth Fade):
     * n ∈ [20, 30]:   Full protection (k ≥ 1)
     * n ∈ [31, 50]:   Still protected (k ≥ 1, covers 94% of typical data)
     * n ∈ [51, 100]:  Gradual fade (k scales down smoothly)
     * n > 100:        Minimal winsorization (uses raw alpha)
     *
     * @tparam Decimal Numeric type (e.g., mkc_timeseries::number)
     */
    template <typename Decimal>
    class AdaptiveWinsorizer
    {
    public:
      /**
       * @brief Construct an adaptive winsorizer.
       *
       * @param alpha         Base winsorization proportion (e.g., 0.02 for 2% per tail)
       * @param adaptive_mode Winsorization strategy:
       * 0 = Legacy (hard cutoff at n=30)
       * 1 = Smooth fade (default, eliminates discontinuity)
       * 2 = Always on (constant alpha)
       */
      explicit AdaptiveWinsorizer(double alpha = 0.02, int adaptive_mode = 1)
        : m_alpha(alpha)
        , m_adaptiveMode(adaptive_mode)
      {}

      /**
       * @brief Compute the number of values to clip per tail.
       *
       * @param n Sample size
       * @return Number of values to winsorize on each tail (k)
       *
       * @details
       * Returns k ∈ [0, (n-1)/2] based on sample size and mode.
       * The value k determines how many extreme values will be clipped
       * on each tail of the sorted distribution.
       */
      std::size_t computeK(std::size_t n) const
      {
        if (m_alpha <= 0.0 || n == 0)
          return 0;

        std::size_t k = 0;

        // ---------------------------------------------------------------------
        // MODE 0: LEGACY (Hard cutoff at n=30)
        // ---------------------------------------------------------------------
        if (m_adaptiveMode == 0) {
          if (n >= 20 && n <= 30) {
            k = static_cast<std::size_t>(std::floor(m_alpha * static_cast<double>(n)));
            if (k < 1)
              k = 1;  // Force at least one per tail
          }
          // else: k = 0 (no winsorization)
        }

        // ---------------------------------------------------------------------
        // MODE 1: SMOOTH FADE (Default - eliminates discontinuity)
        // ---------------------------------------------------------------------
        else if (m_adaptiveMode == 1) {
          if (n >= 20) {
            double base_k = m_alpha * static_cast<double>(n);

            if (n <= 30) {
              // Small samples: Full winsorization
              if (base_k < 1.0) {
                k = 1;  // Override: minimum 1 per tail
              } else {
                k = static_cast<std::size_t>(std::floor(base_k));
              }
            }
            else if (n <= 100) {
              // Medium samples: Smooth fade
              // Linear scaling: (100 - n) / (100 - 30)
              double scale_factor = (100.0 - static_cast<double>(n)) / 70.0;
              double scaled_k = base_k * scale_factor;

              // For n ∈ [31, 50]: still enforce k ≥ 1
              // This covers 94% of typical strategy data
              if (n <= 50 && scaled_k < 1.0) {
                k = 1;
              } else {
                k = static_cast<std::size_t>(std::floor(scaled_k));
              }
            }
            else {
              // Large samples (n > 100): Use raw alpha
              k = static_cast<std::size_t>(std::floor(base_k));
            }
          }
        }

        // ---------------------------------------------------------------------
        // MODE 2: ALWAYS ON (Constant alpha, no fade)
        // ---------------------------------------------------------------------
        else if (m_adaptiveMode == 2) {
          if (n >= 20) {
            k = static_cast<std::size_t>(std::floor(m_alpha * static_cast<double>(n)));
            if (k < 1)
              k = 1;
          }
        }

        // Cap k at (n-1)/2 to avoid clipping more than half the data
        const std::size_t kmax = (n > 0 ? (n - 1) / 2 : 0);
        if (k > kmax)
          k = kmax;

        return k;
      }

      /**
       * @brief Apply winsorization to a vector of log-space values.
       *
       * @param logs Vector of log-transformed values (modified in-place)
       *
       * @details
       * Sorts the values, identifies the k-th smallest and k-th largest,
       * then clips all values outside this range. The original order of
       * the vector is preserved (winsorization is applied to the unsorted
       * vector using sorted thresholds).
       *
       * If k = 0, this function does nothing (no winsorization).
       */
      void apply(std::vector<Decimal>& logs) const
      {
        const std::size_t n = logs.size();
        const std::size_t k = computeK(n);

        if (k == 0)
          return;  // No winsorization

        // For small to medium n, full sort is fine and clear
        auto sorted = logs;
        std::sort(sorted.begin(), sorted.end());

        const Decimal lo = sorted[k];
        const Decimal hi = sorted[n - 1 - k];

        // Winsorize in-place (preserves original order)
        for (auto& x : logs) {
          if (x < lo)
            x = lo;
          else if (x > hi)
            x = hi;
        }
      }

      /**
       * @brief Get the current alpha value.
       */
      double getAlpha() const { return m_alpha; }

      /**
       * @brief Get the current adaptive mode.
       */
      int getAdaptiveMode() const { return m_adaptiveMode; }

    private:
      double m_alpha;
      int    m_adaptiveMode;
    };

    // ========================================================================
    // STRUCT: GeoMeanStat (operates on raw returns)
    // ========================================================================
    /**
     * @brief Compute geometric mean from raw percent returns with adaptive winsorization.
     *
     * @details
     * This struct takes raw percent returns (e.g., 0.01 for 1%), converts them to
     * log-space, applies adaptive winsorization to reduce outlier influence, and
     * computes the geometric mean.
     *
     * WINSORIZATION:
     * - Applied in log-space for symmetry and stability
     * - Adaptive scaling eliminates n=30/31 discontinuity
     * - See AdaptiveWinsorizer for detailed behavior
     *
     * TYPICAL USAGE:
     * GeoMeanStat stat;  // Defaults to smooth fade mode
     * Decimal gm = stat(returns);
     */
    template <typename Decimal>
    struct GeoMeanStat
    {
      using DC = DecimalConstants<Decimal>;

      /// \brief Helper to format the statistic for display (as percentage)
      static double formatForDisplay(double value)
      {
        return value * 100.0;
      }

      static constexpr bool isRatioStatistic() noexcept
      {
        return false;
      }

      StatisticSupport support() const noexcept
      {
	if (m_clipRuin)
	  {
	    // Because we clip growth at ruin_eps: growth >= ruin_eps
	    // => exp(meanLog) - 1 >= ruin_eps - 1 (equality possible)
	    return StatisticSupport::nonStrictLowerBound(m_ruinEps - 1.0, 1e-12);
	  }
	
	// Strict mode: input must already satisfy 1+r > 0, but support is still (-1, +inf).
	return StatisticSupport::strictLowerBound(-1.0, 1e-12);
      }
      
      /**
       * @brief Full constructor with adaptive winsorization controls.
       *
       * @param clip_ruin       If true, clip 1+r to at least ruin_eps before log.
       * @param winsor_small_n  If true, enable adaptive winsorization.
       * @param winsor_alpha    Base winsorization proportion (e.g., 0.02 for 2% per tail).
       * For small n, actual percentage will be higher due to k ≥ 1 enforcement.
       * Effective percentages with adaptive mode 1:
       * n=20:  10% per tail (k=1, 2 out of 20)
       * n=26:  7.7% per tail (k=1, 2 out of 26)
       * n=30:  6.7% per tail (k=1, 2 out of 30)
       * n=50:  4.0% per tail (k=1, 2 out of 50)
       * n=100: ~2.0% per tail (k=2, 4 out of 100)
       * @param ruin_eps        Floor for (1+r). Must be > 0 (e.g., 1e-8).
       * @param adaptive_mode   Winsorization strategy:
       * 0 = Legacy (hard cutoff at n=30, backward compatible)
       * 1 = Smooth fade (default, eliminates discontinuity)
       * 2 = Always on (constant alpha, no fade)
       */
      explicit GeoMeanStat(bool   clip_ruin      = true,
                           bool   winsor_small_n = true,
                           double winsor_alpha   = 0.02,
                           double ruin_eps       = 1e-8,
                           int    adaptive_mode  = 1)
        : m_clipRuin(clip_ruin)
        , m_winsorSmallN(winsor_small_n)
        , m_ruinEps(ruin_eps)
        , m_winsorizer(winsor_alpha, adaptive_mode)
      {}

      /**
       * @brief Backward-compatible constructor (legacy signature).
       * Defaults to smooth adaptive mode (mode=1).
       */
      explicit GeoMeanStat(bool clip_ruin, double ruin_eps)
        : m_clipRuin(clip_ruin)
        , m_winsorSmallN(true)
        , m_ruinEps(ruin_eps)
        , m_winsorizer(0.02, 1)  // alpha=0.02, mode=1 (smooth fade)
      {}

      /**
       * @brief Compute geometric mean (per period) from percent returns.
       *
       * @param returns Vector of per-period percent returns where 1% is 0.01.
       * @return Decimal per-period geometric mean (same units as inputs).
       *
       * @details
       * Process:
       * 1. Convert returns to log-space: log(1 + r)
       * 2. Apply adaptive winsorization to log-values (if enabled)
       * 3. Compute mean of (winsorized) logs
       * 4. Back-transform: exp(mean_log) - 1
       *
       * @throws std::domain_error if clip_ruin=false and any 1+r ≤ 0
       */
      Decimal operator()(const std::vector<Decimal>& returns) const
      {
        const std::size_t n = returns.size();
        if (n == 0)
          return DC::DecimalZero;

        std::vector<Decimal> logs;
        logs.reserve(n);

        const Decimal eps  = Decimal(m_ruinEps);
        const Decimal zero = DC::DecimalZero;
        const Decimal one  = DC::DecimalOne;

        // Build log(1+r) with proper ruin handling
        for (const auto& r : returns) {
          Decimal growth = one + r;  // 1 + r

          if (!m_clipRuin) {
            // Strict mode: throw on invalid growth
            if (growth <= zero) {
              throw std::domain_error("GeoMeanStat: 1+r <= 0 and clip_ruin=false");
            }
            logs.push_back(std::log(growth));
          }
          else {
            // Clip mode: floor growth at ruin_eps
            if (growth <= eps)
              growth = eps;
            logs.push_back(std::log(growth));
          }
        }

        // Apply adaptive winsorization (if enabled)
        if (m_winsorSmallN) {
          m_winsorizer.apply(logs);
        }

        // Compute mean of (winsorized) logs
        Decimal sum = DC::DecimalZero;
        for (const auto& x : logs)
          sum += x;

        const Decimal meanLog = sum / Decimal(n);

        // Back-transform: exp(meanLog) - 1
        return std::exp(meanLog) - one;
      }

      Decimal operator()(const std::vector<Trade<Decimal>>& trades) const
      {
	if (trades.empty()) return DC::DecimalZero;

	std::vector<Decimal> flat;
	flat.reserve(trades.size() * 3); // Based on median duration

	for (const auto& trade : trades) {
	  const auto& daily = trade.getDailyReturns();
	  flat.insert(flat.end(), daily.begin(), daily.end());
	}

	return (*this)(flat); // Dispatches to the original operator()(const std::vector<Decimal>&)
      }

    private:
      bool               m_clipRuin;
      bool               m_winsorSmallN;
      double             m_ruinEps;
      AdaptiveWinsorizer<Decimal> m_winsorizer;
    };

    // ========================================================================
    // STRUCT: GeoMeanFromLogBarsStat (operates on pre-computed log-bars)
    // ========================================================================
    /**
     * @brief Compute geometric mean from pre-computed log(1+r) values with adaptive winsorization.
     *
     * @details
     * This struct is optimized for bootstrap use where log-transformations are
     * pre-computed once and resampled many times. It applies the same adaptive
     * winsorization as GeoMeanStat but operates directly on log-space values.
     *
     * PERFORMANCE:
     * In bootstrap with 1000 iterations, this avoids 1000 × n log() computations
     * by working with pre-computed log-bars.
     *
     * CONSISTENCY:
     * GeoMeanStat(returns) ≡ GeoMeanFromLogBarsStat(makeLogGrowthSeries(returns))
     * Both use identical AdaptiveWinsorizer logic.
     *
     * TYPICAL USAGE:
     * auto logBars = StatUtils::makeLogGrowthSeries(returns, ruin_eps);
     * GeoMeanFromLogBarsStat stat;
     * Decimal gm = stat(logBars);
     */
    template <typename Decimal>
    struct GeoMeanFromLogBarsStat
    {
      using DC = DecimalConstants<Decimal>;

      /// \brief Helper to format the statistic for display (as percentage)
      static double formatForDisplay(double value)
      {
        return value * 100.0;
      }

      static constexpr bool isRatioStatistic() noexcept
      {
        return false;
      }

      StatisticSupport support() const noexcept
      {
	// With new makeLogGrowthSeries: growth >= ruin_eps for every bar,
	// hence exp(meanLog) - 1 >= ruin_eps - 1.
	return StatisticSupport::nonStrictLowerBound(m_ruinEps - 1.0, 1e-12);
      }
      
      /**
       * @brief Constructor with adaptive winsorization controls.
       *
       * @param winsor_small_n If true, enable adaptive winsorization.
       * @param winsor_alpha   Base winsorization proportion (e.g., 0.02 for 2% per tail).
       * See GeoMeanStat documentation for effective percentages.
       * @param adaptive_mode  Winsorization strategy:
       * 0 = Legacy (hard cutoff at n=30)
       * 1 = Smooth fade (default, eliminates discontinuity)
       * 2 = Always on (constant alpha, no fade)
       */
      explicit GeoMeanFromLogBarsStat(bool   winsor_small_n = true,
                                      double winsor_alpha   = 0.02,
                                      int    adaptive_mode  = 1,
				      double ruin_eps       = 1e-8)
        : m_winsorSmallN(winsor_small_n),
	  m_winsorizer(winsor_alpha, adaptive_mode),
	  m_ruinEps(ruin_eps)
      {}

      /**
       * @brief Compute geometric mean from pre-computed log(1+r) bars.
       *
       * @param logBars Vector of log-transformed returns. Each element should be
       * log(max(1 + r_i, ruin_eps)) as produced by makeLogGrowthSeries.
       * @return Decimal per-period geometric mean (same units as original returns).
       *
       * @details
       * Process:
       * 1. Copy logBars (to preserve caller's data)
       * 2. Apply adaptive winsorization to log-values (if enabled)
       * 3. Compute mean of (winsorized) logs
       * 4. Back-transform: exp(mean_log) - 1
       *
       * NOTE: Input is already in log-space, so no log() calls are needed.
       * This is the key performance optimization for bootstrap use.
       */
      Decimal operator()(const std::vector<Decimal>& logBars) const
      {
        const std::size_t n = logBars.size();
        if (n == 0)
          return DC::DecimalZero;

        // Copy to preserve caller's data (winsorization modifies in-place)
        std::vector<Decimal> logs = logBars;

        // Apply adaptive winsorization (if enabled)
        if (m_winsorSmallN) {
          m_winsorizer.apply(logs);
        }

        // Compute mean of (winsorized) logs
        Decimal sum = DC::DecimalZero;
        for (const auto& x : logs)
          sum += x;

        const Decimal meanLog = sum / Decimal(n);

        // Back-transform: exp(meanLog) - 1
        const Decimal one = DC::DecimalOne;
        return std::exp(meanLog) - one;
      }

      /**
       * @brief Computes geometric mean from a vector of Trade objects containing log-bars.
       * This retains the performance benefit of avoiding repeated log() calls during bootstrapping.
       * * @note Assumes Trade::getDailyReturns() contains pre-computed log(max(1+r, ruin_eps)).
       */
      
      Decimal operator()(const std::vector<Trade<Decimal>>& trades) const
      {
	if (trades.empty()) return DC::DecimalZero;

	std::vector<Decimal> flat;
	flat.reserve(trades.size() * 3); // Based on median duration

	for (const auto& trade : trades) {
	  const auto& daily = trade.getDailyReturns();
	  flat.insert(flat.end(), daily.begin(), daily.end());
	}

	return (*this)(flat); // Dispatches to the original operator()(const std::vector<Decimal>&)
      }

    private:
      bool               m_winsorSmallN;
      AdaptiveWinsorizer<Decimal> m_winsorizer;
      double m_ruinEps;
    };
    
  /**
   * @brief A generic helper struct for fast mean and variance computation.
   * @tparam Decimal The data type for which statistics are computed.
   * @details This is the default implementation of the ComputeFast helper. It serves as a
   * fallback for any `Decimal` type that does not have a dedicated partial
   * specialization. It simply calls the standard `StatUtils::computeMeanAndVariance`
   * method, ensuring broad compatibility.
   */
  template <class Decimal>
  struct ComputeFast
  {
    static inline std::pair<Decimal, Decimal>
    run(const std::vector<Decimal>& data)
    {
      // Fallback: reuse your existing implementation
      return StatUtils<Decimal>::computeMeanAndVariance(data);
    }
  };

  /**
   * @brief A specialized, high-performance mean/variance calculator for `dec::decimal`.
   * @tparam Prec The precision of the `dec::decimal` type.
   * @tparam RoundPolicy The rounding policy of the `dec::decimal` type.
   * @details This partial specialization of `ComputeFast` is optimized for the
   * `dec::decimal` library. It implements a hybrid version of **Welford's algorithm** to
   * compute the mean and unbiased sample variance in a single pass.
   *
   * Welford's algorithm is highly valued for its **numerical stability**. Unlike the
   * naive two-pass approach, which can suffer from "catastrophic cancellation"
   * (a significant loss of precision) when variance is small compared to the mean,
   * Welford's updates its aggregates incrementally. This avoids the subtraction of two
   * large, nearly-equal numbers and preserves accuracy.
   *
   * To enhance performance, this implementation performs the iterative Welford updates
   * using native `long double` arithmetic, minimizing the overhead of repeated
   * conversions to and from the `dec::decimal` type.
   * @see Welford, B. P. (1962). "Note on a method for calculating corrected sums of squares and products". *Technometrics*, 4(3), 419-420.
   * @see Knuth, D. E. (1998). *The Art of Computer Programming, Vol. 2: Seminumerical Algorithms* (3rd ed.), 4.2.2.
   */
  template <int Prec, class RoundPolicy>
  struct ComputeFast<dec::decimal<Prec, RoundPolicy>>
  {
    using Decimal = dec::decimal<Prec, RoundPolicy>;

    /**
     * @brief Executes the single-pass Welford's algorithm.
     * @param data A constant reference to a vector of `Decimal` values.
     * @return A `std::pair<Decimal, Decimal>` containing the computed mean (as the first element)
     * and the unbiased sample variance (as the second element). Returns {0, 0}
     * if the input vector is empty.
     */
    static inline std::pair<Decimal, Decimal>
    run(const std::vector<Decimal>& data)
    {
      const std::size_t n = data.size();
      if (n == 0)
        {
	  return { DecimalConstants<Decimal>::DecimalZero,
		   DecimalConstants<Decimal>::DecimalZero };
        }

      // Hybrid Welford in long double; one conversion per element.
      const long double F    = static_cast<long double>(dec::DecimalFactor<Prec>::value);
      const long double invF = 1.0L / F;

      long double mean = 0.0L;
      long double m2   = 0.0L;
      std::size_t k    = 0;

      for (const auto& d : data)
        {
	  const long double x = static_cast<long double>(d.getUnbiased()) * invF;
	  ++k;
	  const long double delta  = x - mean;
	  mean += delta / static_cast<long double>(k);
	  const long double delta2 = x - mean;
	  m2 += delta * delta2;
        }

      const long double var = (k > 1) ? (m2 / static_cast<long double>(k - 1)) : 0.0L;

      // Convert aggregates back to Decimal once.
      return { Decimal(static_cast<double>(mean)),
	       Decimal(static_cast<double>(var)) };
    }
  };

  /**
   * @class StatUtils
   * @brief A template class providing static utility functions for statistical analysis of financial time series.
   * @tparam Decimal The high-precision decimal type to be used for calculations.
   */
  template<class Decimal>
  struct StatUtils
  {
  public:
    static constexpr double DefaultRuinEps       = 1e-8;
    static constexpr double DefaultDenomFloor    = 1e-6;
    static constexpr double DefaultPriorStrength = 0.5;
    static constexpr bool   DefaultCompress      = true;
    
    static inline std::vector<Decimal>
    percentBarsToLogBars(const std::vector<Decimal>& pct,
			 double ruin_eps = StatUtils::DefaultRuinEps)
    {
      std::vector<Decimal> out;
      out.reserve(pct.size());
      const auto one = DecimalConstants<Decimal>::DecimalOne;
      const Decimal d_ruin(ruin_eps);
      for (const auto& r : pct)
	{
	  Decimal growth = one + r;
	  if (growth <= d_ruin)
	    growth = d_ruin;
	  out.push_back(std::log(growth));
	}
      return out;
    }

    /**
     * @brief Convert a series of percent returns into log-growth values.
     *
     * @details
     * This function takes a vector of per-period returns (expressed as decimals,
     * where +5% is 0.05) and converts each return into a log-growth value:
     *
     * log_i = log( max(1 + r_i, ruin_eps) )
     *
     * The value ruin_eps is used to clamp the growth factor in cases where
     * 1 + r_i is zero or negative. This prevents undefined logarithms and
     * represents a severe-loss, "ruin" event in a numerically stable way.
     *
     * This function does not apply stop-loss logic or any priors. It strictly
     * converts returns into valid log-growth values suitable for bootstrap
     * resampling or use by statistics that operate directly in log space,
     * such as LogProfitFactorFromLogBarsStat.
     *
     * @param returns
     * Vector of percentage returns, where +1% = 0.01.
     *
     * @param ruin_eps
     * A small positive constant used when 1 + r_i <= 0. Must be > 0.
     * This value determines how "ruin" is represented in log space.
     *
     * @return
     * A vector of log-growth values of the same length as the input.
     * Each output element is log(max(1 + r_i, ruin_eps)).
     *
     * @note
     * The caller is responsible for using the same ruin_eps here and in the
     * statistic that consumes the resulting log-bars, ensuring consistent behavior.
     */
    static inline std::vector<Decimal>
    makeLogGrowthSeries(const std::vector<Decimal>& returns,
			double ruin_eps = StatUtils::DefaultRuinEps)
    {
      using DC = mkc_timeseries::DecimalConstants<Decimal>;
      const Decimal one  = DC::DecimalOne;
      const Decimal d_ruin(ruin_eps);
      
      std::vector<Decimal> logs;
      logs.reserve(returns.size());
      
      for (const auto& r : returns)
	{
	  Decimal growth = one + r;
	  
	  // Recommended change:
	  // Clip *all* growth values at ruin_eps, not only non-positive growth.
	  // This ensures growth >= ruin_eps, which stabilizes log-growth
	  // and gives you a clean downstream lower bound: exp(meanLog) - 1 >= ruin_eps - 1.
	  if (growth <= d_ruin)
	    growth = d_ruin;
	  
	  logs.push_back(std::log(growth));
	}

      return logs;
    }
    
    /**
       * @brief Computes the mean and variance using a fast, specialized path.
       * @details This method serves as a dispatcher to the most efficient available
       * implementation for computing mean and variance. It delegates the calculation
       * to the `ComputeFast` helper struct, which leverages a partial template
       * specialization for `dec::decimal` types to use a high-performance,
       * numerically stable Welford's algorithm. For other types, it falls back
       * to a generic implementation.
       * @param data A constant reference to a vector of `Decimal` values.
       * @return A std::pair<Decimal, Decimal> containing the mean (first) and the
       * unbiased sample variance (second).
       * @see ComputeFast
       */
    static inline std::pair<Decimal, Decimal>
    computeMeanAndVarianceFast(const std::vector<Decimal>& data)
    {
      // Dispatches to the right helper (generic vs dec::decimal specialization)
      return ComputeFast<Decimal>::run(data);
    }

    /**
       * @brief Calculates the basic Sharpe Ratio from a vector of returns.
       * @details This version of the function calculates the Sharpe Ratio assuming a
       * risk-free rate of zero and no annualization. It uses the efficient
       * `computeMeanAndVarianceFast` method. The formula is simply: `mean / stddev`.
       * @param data A vector of `Decimal` returns.
       * @param eps A small epsilon value added to the variance to ensure the denominator
       * (standard deviation) is non-zero and to improve numerical stability.
       * Defaults to 1e-8.
       * @return The calculated Sharpe Ratio as a `Decimal`. Returns zero if the
       * standard deviation is effectively zero.
       * @see computeMeanAndVarianceFast
       */
    static inline Decimal sharpeFromReturns(const std::vector<Decimal>& data, double eps = 1e-8)
    {
      auto [meanDec, varDec] = StatUtils<Decimal>::computeMeanAndVarianceFast(data);

      const double var = num::to_double(varDec);
      const double sd  = std::sqrt(std::max(var + eps, eps));
      if (sd == 0.0)
	return DecimalConstants<Decimal>::DecimalZero;

      return Decimal(num::to_double(meanDec) / sd);
    }

    /**
       * @brief Calculates the annualized Sharpe Ratio, accounting for a risk-free rate.
       * @details This function computes the Sharpe Ratio for a series of excess returns
       * (returns minus the risk-free rate) and then annualizes the result. The
       * formula used is: `(mean(returns) - riskFreePerPeriod) / stddev(returns) * sqrt(periodsPerYear)`.
       * It leverages the `computeMeanAndVarianceFast` path for efficiency.
       * @param data A vector of `Decimal` returns for a specific period (e.g., daily, weekly).
       * @param eps A small epsilon value added to the variance for numerical stability.
       * @param periodsPerYear The number of return periods in a year used for annualization
       * (e.g., ~252 for daily returns, 52 for weekly, 12 for monthly).
       * @param riskFreePerPeriod The risk-free rate of return for a single period, which will
       * be subtracted from the mean return.
       * @return The annualized Sharpe Ratio as a `Decimal`.
       * @see computeMeanAndVarianceFast
       */
    static inline Decimal sharpeFromReturns(const std::vector<Decimal>& data,
					    double eps,
					    double periodsPerYear,
					    double riskFreePerPeriod)
    {
      // Use the fast path (hybrid Welford) for mean/var
      auto [meanDec, varDec] = StatUtils<Decimal>::computeMeanAndVarianceFast(data);

      const double mean = num::to_double(meanDec) - riskFreePerPeriod;
      const double var  = num::to_double(varDec);

      // ε-ridge to tame tiny denominators; also guards negative round-off
      const double sd = std::sqrt(std::max(var + eps, eps));

      if (sd == 0.0)
	return DecimalConstants<Decimal>::DecimalZero;

      const double ann = (periodsPerYear > 1.0) ? std::sqrt(periodsPerYear) : 1.0;
      const double sr  = (mean / sd) * ann;
      return Decimal(sr);
    }
 
    /**
     * @brief Computes the Profit Factor from a series of returns.
     * @details The Profit Factor is the ratio of gross profits to gross losses.
     * Formula: PF = sum(positive returns) / sum(abs(negative returns)).
     * @param xs A vector of returns.
     * @param compressResult If true, applies natural log compression to the final profit factor.
     * @return The calculated Profit Factor as a Decimal.
     */
    static Decimal computeProfitFactor(const std::vector<Decimal>& xs, bool compressResult = false)
    {
      Decimal win(DecimalConstants<Decimal>::DecimalZero);
      Decimal loss(DecimalConstants<Decimal>::DecimalZero);

      for (auto r : xs)
	{
	  if (r > DecimalConstants<Decimal>::DecimalZero)
	    win += r;
	  else
	    loss += r;
	}
	
      return computeFactor(win, loss, compressResult);
    }

    using xdouble = long double;

    // Policy 1: current behavior (matches your existing computeLogPF_FromSums)
    struct HardMaxWinAnchorDenomPolicy
    {
      static Decimal computeDenom(Decimal sum_log_wins,
				  Decimal sum_loss_mag,
				  Decimal floor_d,
				  double  prior_strength,
				  int     /*loss_count*/,
				  int     /*N*/)
      {
	const xdouble wins_ld  = num::to_long_double(sum_log_wins);
	const xdouble prior_ld = static_cast<xdouble>(prior_strength);

	const Decimal prior_loss_mag =
	  std::max(floor_d, Decimal(prior_ld * wins_ld));

	return std::max(sum_loss_mag, prior_loss_mag);
      }
    };

    // Policy 2: smooth denom (recommended baseline): denom = L + alpha*W
    struct SmoothAdditiveWinDenomPolicy
    {
      static Decimal computeDenom(Decimal sum_log_wins,
				  Decimal sum_loss_mag,
				  Decimal floor_d,
				  double  prior_strength,
				  int     /*loss_count*/,
				  int     /*N*/)
      {
	const Decimal alpha(static_cast<xdouble>(prior_strength));
	Decimal denom = sum_loss_mag + alpha * sum_log_wins;
	return std::max(denom, floor_d);
      }
    };

    // Policy 3: smooth + count-fading with k0 computed from N (best small-sample)
    struct SmoothAdditiveWinCountFadingDenomPolicy
    {
      // computeK0FromNAndLossCount: computes virtual prior-loss count for the fade formula.
      //
      // k0 represents imaginary prior losses in the Bayesian pseudo-count formula:
      //   fade = k0 / (k0 + loss_count)
      //
      // N and loss_count are counts of the elements the statistic sees. For the
      // log-bars statistics, including the trade-level bootstrap (which flattens
      // trades into bars), they are bars, not trades. The [20, 30] calibration
      // window below was written with N as a sample size in general; with bars,
      // N is several times the trade count, so k0 is set by bar counts.
      //
      // The whole prior term is prior_strength * fade * W, so
      // PF_reg = PF / (1 + prior_strength * fade * PF). At the bootstrap stage's
      // prior_strength of 0.01 that is about 1% near PF = 1 (2.4% at PF = 2.5),
      // so the fade has little effect there.
      //
      // expected_losses is estimated as round(0.20 * N), matching the original
      // computeK0FromN scaling.  The factor 0.20 is not a loss-rate estimate; it
      // is calibrated so that k0 lands in the mid-range of [3, 10] for the typical
      // N window of [20, 30] (e.g., N=25 → expected_losses=5).
      //
      // k0 = min(expected_losses, max(loss_count, 1)), clamped to [3, 10].
      // Taking the minimum ensures k0 never exceeds what either N or the observed
      // loss count would suggest independently, preventing over-regularisation in
      // the rare large-N / sparse-loss case (N~50-60, loss_count~4-8).
      static int computeK0FromNAndLossCount(int N, int loss_count)
      {
	// Use the smaller of N-based expected losses and actual loss_count
	// to avoid over-estimating k0 when win rate is unusually high.
	const int expected_losses = static_cast<int>(std::llround(0.20 * N));
	const int reference       = std::min(expected_losses,
					     std::max(loss_count, 1));
	
	int k0 = reference;
	if (k0 < 3)  k0 = 3;
	if (k0 > 10) k0 = 10;
	return k0;
      }

      static Decimal computeDenom(Decimal sum_log_wins,
				  Decimal sum_loss_mag,
				  Decimal floor_d,
				  double  prior_strength,
				  int     loss_count,
				  int     N)
      {
	if (loss_count < 0) loss_count = 0;
	if (N < 0) N = 0;

	const int k0_int = computeK0FromNAndLossCount(N, loss_count);

	const xdouble k0   = static_cast<xdouble>(k0_int);
	const xdouble lc   = static_cast<xdouble>(loss_count);
	const xdouble fade = k0 / (k0 + lc); // in (0,1]

	const double effective_prior_strength = prior_strength * static_cast<double>(fade);

	// Reuse smooth additive denom with effective prior
	return SmoothAdditiveWinDenomPolicy::computeDenom(sum_log_wins,
							  sum_loss_mag,
							  floor_d,
							  effective_prior_strength,
							  /*loss_count*/ -1,
							  /*N*/ -1);
      }
    };

    struct NumeratorFloorPolicy
    {
      static Decimal computeNumer(Decimal sum_log_wins, Decimal floor_d)
      {
	return std::max(sum_log_wins, floor_d);
      }
    };

    struct NumeratorStrictPolicy
    {
      static Decimal computeNumer(Decimal sum_log_wins, Decimal /*floor_d*/)
      {
	return sum_log_wins;
      }
    };


    // ---- Result / finalization policies ----
    // These policies define how to map (numer, denom) to the final statistic.

    struct ResultRawPFPolicy
    {
      // Returns PF (ratio) in Decimal space.
      static Decimal finalizeFromRatio(const Decimal& numer, const Decimal& denom)
      {
	using DC = DecimalConstants<Decimal>;
	return (denom > DC::DecimalZero) ? (numer / denom) : DC::DecimalZero;
      }
    };

    struct ResultLog1pPFPolicy
    {
      // Returns log(1 + PF). This is your legacy "compressResult" behavior:
      // return std::log(DecimalOne + pf); :contentReference[oaicite:2]{index=2}
      static Decimal finalizeFromRatio(const Decimal& numer, const Decimal& denom)
      {
	using DC = DecimalConstants<Decimal>;
	const Decimal pf = (denom > DC::DecimalZero) ? (numer / denom) : DC::DecimalZero;
	return std::log(DC::DecimalOne + pf);
      }
    };

    struct ResultLogPFPolicy
    {
      // Returns log(PF) = log(numer) - log(denom).
    //
    // Precondition: both numer and denom must be strictly positive.
    // This is guaranteed by NumeratorFloorPolicy (numer >= floor_d > 0)
    // and any compliant DenomPolicy (denom >= floor_d > 0).
    // Throws std::logic_error if violated, since a non-positive value
    // indicates a policy contract violation, not bad input data.
      static Decimal finalizeFromRatio(const Decimal& numer, const Decimal& denom)
      {
	// Use long double logs to avoid relying on std::log(Decimal) overloads.
	const long double n = num::to_long_double(numer);
	const long double d = num::to_long_double(denom);

	if (n <= 0.0L || d <= 0.0L)
	  throw std::logic_error(
				 "ResultLogPFPolicy: numer and denom must be strictly positive; "
				 "check that NumerPolicy and DenomPolicy honour the floor contract");
	return Decimal(std::log(n) - std::log(d));
      }
    };

    using LegacyNumerPolicy = NumeratorFloorPolicy;
    using LegacyDenomPolicy = HardMaxWinAnchorDenomPolicy;
    
    // For new small-sample calls (loss_count + N) we recommend smooth + count-fade.
    using SmallSampleNumerPolicy = NumeratorFloorPolicy;
    using SmallSampleDenomPolicy = SmoothAdditiveWinCountFadingDenomPolicy;

    // =========================================================================
    // LogPFConfig — consolidates the three shared numeric parameters so they
    // travel as a single object and eliminate repeated constructor boilerplate.
    // =========================================================================
    struct LogPFConfig
    {
      double ruin_eps       = StatUtils::DefaultRuinEps;
      double denom_floor    = StatUtils::DefaultDenomFloor;
      double prior_strength = StatUtils::DefaultPriorStrength;

      LogPFConfig() = default;
      LogPFConfig(double ruin_eps_, double denom_floor_, double prior_strength_) noexcept
        : ruin_eps(ruin_eps_), denom_floor(denom_floor_), prior_strength(prior_strength_)
      {}
    };

    // =========================================================================
    // MedianPriorDenomPolicy — used by the Robust (log(1+PF)) family.
    //
    // Requires the full per-loss magnitude container (not just the scalar sum)
    // to compute a median-based Bayesian prior.  Exposes computePrior() which
    // is called by computeProfitFactor_FromSums_MedianImpl.
    // =========================================================================
    struct MedianPriorDenomPolicy
    {
      template<typename LossMagContainer>
      static Decimal computePrior(const LossMagContainer& loss_mags,
                                   double ruin_eps,
                                   double denom_floor,
                                   double prior_strength,
                                   double default_loss_magnitude)
      {
        if (!loss_mags.empty())
        {
          LossMagContainer copy(loss_mags.begin(), loss_mags.end());
          const std::size_t mid = copy.size() / 2;
          std::nth_element(copy.begin(),
                           copy.begin() + static_cast<std::ptrdiff_t>(mid),
                           copy.end());
          return copy[mid] * Decimal(prior_strength);
        }
        else
        {
          const Decimal assumed =
            (default_loss_magnitude > 0.0)
              ? Decimal(default_loss_magnitude)
              : Decimal(std::max(-std::log(ruin_eps), denom_floor));
          return assumed * Decimal(prior_strength);
        }
      }
    };

    // =========================================================================
    // AccumSums — unified accumulation result.
    //
    //   sum_log_wins   Σ log(1+r) for r > 0
    //   sum_loss_mag   Σ |log(1+r)| for r < 0          (scalar, always ≥ 0)
    //   sum_log_losses signed Σ log(1+r) for r < 0     (always ≤ 0)
    //   loss_mags      per-bar |log(1+r)| buffer        (for MedianPriorDenomPolicy)
    //   loss_count     number of losing bars             (for count-fading denom)
    //   N              total bar count
    // =========================================================================
    struct AccumSums
    {
      Decimal sum_log_wins   = Decimal(0);
      Decimal sum_loss_mag   = Decimal(0);
      Decimal sum_log_losses = Decimal(0);
      boost::container::small_vector<Decimal, 64> loss_mags;
      int loss_count = 0;
      int N          = 0;
    };

    // =========================================================================
    // RawReturnsAccumPolicy — accumulates from raw percent returns.
    //
    // Uses the ruin_double trick (raw double comparison + raw double log) so
    // that sub-precision ruin events (e.g. ruin_eps=1e-8 in decimal<8>) still
    // produce a finite loss magnitude.
    // =========================================================================
    struct RawReturnsAccumPolicy
    {
      static AccumSums accumulate(const std::vector<Decimal>& input,
                                   double ruin_eps)
      {
        using DC = DecimalConstants<Decimal>;
        AccumSums s;
        s.N = static_cast<int>(input.size());

        const Decimal one    = DC::DecimalOne;
        const Decimal zero   = DC::DecimalZero;
        const double  ruin_d = (ruin_eps > 0.0) ? ruin_eps : StatUtils::DefaultRuinEps;

        for (const auto& r : input)
        {
          if (r > zero)
          {
            s.sum_log_wins += std::log(one + r);
          }
          else if (r < zero)
          {
            const double growth_dbl = num::to_double(one + r);

            Decimal lr_mag;
            if (growth_dbl <= 0.0)
              lr_mag = Decimal(-std::log(ruin_d));   // ruin bypass
            else
              lr_mag = -std::log(one + r);

            s.sum_loss_mag   += lr_mag;
            s.sum_log_losses -= lr_mag;
            s.loss_mags.push_back(lr_mag);
            s.loss_count++;
          }
          // r == 0: neutral bar, skip
        }
        return s;
      }
    };

    // =========================================================================
    // LogBarsAccumPolicy — accumulates from pre-computed log-growth values.
    //
    // ruin_eps is unused here: ruin handling was applied upstream in
    // makeLogGrowthSeries() or an equivalent transformation.
    // =========================================================================
    struct LogBarsAccumPolicy
    {
      static AccumSums accumulate(const std::vector<Decimal>& input,
                                   double /*ruin_eps*/)
      {
        using DC = DecimalConstants<Decimal>;
        AccumSums s;
        s.N = static_cast<int>(input.size());

        const Decimal zero = DC::DecimalZero;

        for (const auto& lr : input)
        {
          if (lr > zero)
          {
            s.sum_log_wins += lr;
          }
          else if (lr < zero)
          {
            const Decimal lr_mag = -lr;
            s.sum_loss_mag   += lr_mag;
            s.sum_log_losses -= lr_mag;
            s.loss_mags.push_back(lr_mag);
            s.loss_count++;
          }
        }
        return s;
      }
    };

    /**
     * @brief Compute a robust, regularized profit factor in log space.
     *
     * @details
     * This function computes a profit-factor-like statistic from a vector of
     * per-period returns using log(1 + r) internally. The design is intended
     * to be more stable and conservative than a classic profit factor, especially
     * for short series, near-ruin losses, and tiny loss denominators.
     *
     * The computation proceeds in three main stages:
     *
     * 1. Transform returns into log-growth values:
     * • For each return r, compute growth = 1 + r.
     * • If growth <= 0, clamp to ruin_eps (a small positive constant).
     * • Take lr = log(growth).
     * • If r > 0, add lr to the numerator (sum of log wins).
     * • If r < 0, add lr to the log-loss sum and store its magnitude
     * into a loss-magnitudes buffer.
     *
     * 2. Build a robust prior for the denominator:
     * • If there is at least one loss, compute the median loss magnitude
     * from the loss-magnitudes buffer and scale it by prior_strength.
     * • If there are no losses, use default_loss_magnitude if it is
     * positive; otherwise, derive a fallback magnitude from ruin_eps
     * and denom_floor. This acts as a pseudo-loss so the denominator
     * does not vanish when the sample has only wins.
     *
     * 3. Form the final ratio:
     * • Numerator is the sum of log wins.
     * • Denominator is the absolute sum of log losses plus the prior.
     * • The denominator is floored at denom_floor to avoid division
     * by extremely small values.
     * • If compressResult is true, the final value is log(1 + PF);
     * otherwise the raw PF ratio (numerator / denominator) is returned.
     *
     * This function is the core implementation used by LogProfitFactorStat.
     * When combined with makeLogGrowthSeries and LogProfitFactorFromLogBarsStat,
     * you can move the log(1 + r) work out of tight resampling loops and reuse
     * precomputed log-growth series.
     *
     * @param xs
     * Vector of per-period returns, expressed as decimal fractions
     * (for example +1% = 0.01).
     *
     * @param compressResult
     * If true, return log(1 + PF). If false, return the raw PF ratio.
     * The compressed version is usually preferred for inference.
     *
     * @param ruin_eps
     * Small positive floor for (1 + r) when it would otherwise be zero
     * or negative. This ensures log(1 + r) is always defined and heavily
     * penalizes ruin-like events.
     *
     * @param denom_floor
     * Minimum allowed denominator value in log space. This prevents extreme
     * PF blow-ups when loss magnitudes are very small.
     *
     * @param prior_strength
     * Multiplier for the prior loss magnitude. A value of 1.0 behaves like
     * adding one extra loss of "typical" size to the denominator.
     *
     * @param default_loss_magnitude
     * Optional fallback loss magnitude used when there are no losses in
     * the sample. If this is greater than zero, it is interpreted as a
     * fixed log-loss magnitude (for example derived from a strategy stop
     * loss). If it is zero or negative, a ruin-based fallback is derived
     * from ruin_eps and denom_floor.
     *
     * @return
     * Robust profit-factor statistic in either compressed (log(1 + PF))
     * or raw PF form, depending on compressResult. Returns zero if xs
     * is empty.
     */
    static Decimal computeLogProfitFactorRobust(
						const std::vector<Decimal>& xs,
						bool   compressResult = DefaultCompress,
						double ruin_eps       = DefaultRuinEps,
						double denom_floor    = DefaultDenomFloor,
						double prior_strength = DefaultPriorStrength,
						double default_loss_magnitude = 0.0)
    {
      using DC = DecimalConstants<Decimal>;

      if (xs.empty())
        return DC::DecimalZero;

      const Decimal one    = DC::DecimalOne;
      const Decimal zero   = DC::DecimalZero;
      const Decimal d_ruin = Decimal(ruin_eps);

      // OPTIMIZATION: Use small_vector with 64 slots of stack storage
      boost::container::small_vector<Decimal, 64> loss_magnitudes;

      Decimal sum_log_wins   = DC::DecimalZero;
      Decimal sum_log_losses = DC::DecimalZero;

      // --- Step 1: Build log(1+r) stream and accumulate ---
      for (const auto& r : xs)
	{
	  Decimal growth = one + r;
	  if (growth <= zero)
            growth = d_ruin;
	  const Decimal lr = std::log(growth);

	  if (r > zero) {
            sum_log_wins += lr;
	  } else if (r < zero) {
            sum_log_losses += lr;
            loss_magnitudes.push_back(-lr);
	  }
	}

      // --- Step 2: Delegate to core algorithm ---
      return computeRobustPF_FromSums(
				      sum_log_wins,
				      sum_log_losses,
				      loss_magnitudes,
				      compressResult,
				      ruin_eps,
				      denom_floor,
				      prior_strength,
				      default_loss_magnitude);
    }
    
    /**
     * @brief Computes log(PF) with a win-anchored denominator prior - used for bootstrap inference.
     * @details
     * W = sum of log(1+r) over r > 0 and L = sum of |log(1+r)| over r < 0. The numerator is
     * max(W, denom_floor); the denominator comes from DenomPolicy and always includes a
     * prior proportional to W (HardMaxWinAnchorDenomPolicy: max(L, prior_strength * W);
     * SmoothAdditiveWinCountFadingDenomPolicy: L + prior_strength * fade * W, fade <= 1).
     *
     * The bound is one-sided, not symmetric:
     *  - Above: PF <= 1 / prior_strength (e.g. 100 for 0.01), reached when there are no
     *    losses, so a sample without losses gives a finite log(PF) = -log(prior_strength).
     *  - Below: only the numerator floor applies. A sample without wins gives
     *    PF = denom_floor / L (e.g. 1e-6 / 0.03 = 3.3e-5, log(PF) = -10.3), so the lower
     *    side is bounded only by denom_floor and the size of the losses.
     * Because the prior adds to the denominator, PF > 1 needs W - L > (prior term), slightly
     * more than the unregularized W > L.
     *
     * @param xs Vector of returns in return space (e.g., 0.01 = 1% gain)
     * @param ruin_eps Floor for (1+r) to prevent log(0). Default: 1e-8
     * @param denom_floor Floor of the numerator and the denominator (log-return units).
     * @param prior_strength Weight of the win-anchored denominator prior; sets the upper
     *        bound PF <= 1 / prior_strength. It does not bound PF from below.
     * @return log(PF) as described above. Returns 0 if xs is empty, or if W and L are both 0.
     *
     * @tparam NumerPolicy  Numerator construction policy (default: LegacyNumerPolicy).
     *                      Existing call sites with no explicit template args are unchanged.
     * @tparam DenomPolicy  Denominator construction policy (default: LegacyDenomPolicy).
     *                      Monte Carlo permutation callers use the default; bootstrap
     *                      callers needing different policies should use
     *                      LogProfitFactorFromLogBarsStat_LogPF_Custom instead.
     */
    template<class NumerPolicy = LegacyNumerPolicy,
             class DenomPolicy = LegacyDenomPolicy>
    static Decimal computeLogProfitFactorRobust_LogPF(const std::vector<Decimal>& xs,
						      double ruin_eps       = DefaultRuinEps,
						      double denom_floor    = DefaultDenomFloor,
						      double prior_strength = DefaultPriorStrength)
    {
      using DC = DecimalConstants<Decimal>;

      if (xs.empty())
        return DC::DecimalZero;

      // RawReturnsAccumPolicy owns the ruin-precision guard (raw double comparison
      // + raw double log bypass), so the accumulation loop is no longer duplicated here.
      const AccumSums sums = RawReturnsAccumPolicy::accumulate(xs, ruin_eps);

      // Delegate to the policy-parameterised core.
      return computeProfitFactor_FromSums_Impl<NumerPolicy, DenomPolicy, ResultLogPFPolicy>(
        sums.sum_log_wins,
        sums.sum_loss_mag,
        ruin_eps,
        denom_floor,
        prior_strength,
        std::optional<int>(sums.loss_count),
        std::optional<int>(sums.N));
    }

    // Deprecated 5-parameter version
    static Decimal computeLogProfitFactorRobust_LogPF(const std::vector<Decimal>& xs,
						      double ruin_eps,
						      double denom_floor,
						      double prior_strength,
						      double /* stop_loss_return_space */)
    {
        return computeLogProfitFactorRobust_LogPF(xs, ruin_eps, denom_floor, prior_strength);
    }

    // Deprecated 6-parameter version (Called by MonteCarloTestPolicy.h)
    static Decimal computeLogProfitFactorRobust_LogPF(const std::vector<Decimal>& xs,
						      double ruin_eps,
						      double denom_floor,
						      double prior_strength,
						      double /* stop_loss_return_space */,
						      double /* profit_target_return_space */)
    {
        return computeLogProfitFactorRobust_LogPF(xs, ruin_eps, denom_floor, prior_strength);
    }

    // Deprecated 8-parameter version
    static Decimal computeLogProfitFactorRobust_LogPF(const std::vector<Decimal>& xs,
						      double ruin_eps,
						      double denom_floor,
						      double prior_strength,
						      double /* stop_loss_return_space */,
						      double /* profit_target_return_space */,
						      double /* tiny_win_fraction */,
						      double /* tiny_win_min_return */)
    {
        return computeLogProfitFactorRobust_LogPF(xs, ruin_eps, denom_floor, prior_strength);
    }

    // =========================================================================
    // SymmetricPFStat<AccumPolicy, NumerPolicy, DenomPolicy>
    //
    // Template backing the LogPF family.  Returns log(PF) directly (unbounded
    // support), bounded above by -log(prior_strength) through the win-anchored
    // denominator prior and below only by the numerator floor (see
    // computeLogProfitFactorRobust_LogPF; the name "Symmetric" is historical).
    //
    // The counts passed to count-fading denominator policies (loss_count, N) are
    // counts of the elements the statistic sees: bars for the log-bars stats,
    // including the Trade overload, which flattens the trades into their bars.
    //
    //   AccumPolicy  controls input format:
    //     RawReturnsAccumPolicy → operator() accepts raw percent returns
    //     LogBarsAccumPolicy    → operator() accepts pre-computed log-bars
    //
    //   NumerPolicy  controls numerator construction (default: LegacyNumerPolicy)
    //   DenomPolicy  controls denominator construction (default: LegacyDenomPolicy)
    //
    // The plain type aliases (LogProfitFactorStat_LogPF etc.) use the defaults
    // and require no changes at existing call sites.
    //
    // To specify custom policies, use the _Custom template aliases which
    // require both NumerPolicy and DenomPolicy to be supplied explicitly:
    //
    //   LogProfitFactorFromLogBarsStat_LogPF_Custom<
    //       SmallSampleNumerPolicy,
    //       SmallSampleDenomPolicy> stat;
    // =========================================================================
    template<class AccumPolicy,
             class NumerPolicy = LegacyNumerPolicy,
             class DenomPolicy = LegacyDenomPolicy>
    struct SymmetricPFStat
    {
      // --- Statistic interface ---
      static double formatForDisplay(const Decimal& log_pf)
      {
        return static_cast<double>(std::exp(num::to_long_double(log_pf)));
      }
      static double formatForDisplay(double log_pf) { return std::exp(log_pf); }

      static constexpr bool isRatioStatistic() noexcept { return false; }

      StatisticSupport support() const noexcept
      {
        return StatisticSupport::unbounded();
      }

      // --- Constructors ---

      /// Clean 3-parameter constructor.
      explicit SymmetricPFStat(double ruin_eps       = StatUtils::DefaultRuinEps,
                                double denom_floor    = StatUtils::DefaultDenomFloor,
                                double prior_strength = StatUtils::DefaultPriorStrength)
        : m_config(ruin_eps, denom_floor, prior_strength)
      {}

      /// Construct directly from a LogPFConfig.
      explicit SymmetricPFStat(LogPFConfig cfg) noexcept : m_config(cfg) {}

      // Backward-compatible constructors (extra params silently ignored)
      explicit SymmetricPFStat(double ruin_eps, double denom_floor, double prior_strength,
                                double /*stop_loss_pct*/)
        : m_config(ruin_eps, denom_floor, prior_strength) {}

      explicit SymmetricPFStat(double ruin_eps, double denom_floor, double prior_strength,
                                double /*stop_loss_pct*/, double /*profit_target_pct*/)
        : m_config(ruin_eps, denom_floor, prior_strength) {}

      explicit SymmetricPFStat(double ruin_eps, double denom_floor, double prior_strength,
                                double /*stop_loss_pct*/, double /*profit_target_pct*/,
                                double /*tiny_win_fraction*/, double /*tiny_win_min_return*/)
        : m_config(ruin_eps, denom_floor, prior_strength) {}

      // --- operator() ---

      Decimal operator()(const std::vector<Decimal>& input) const
      {
        using DC = DecimalConstants<Decimal>;
        if (input.empty()) return DC::DecimalZero;

        const AccumSums sums = AccumPolicy::accumulate(input, m_config.ruin_eps);

        // Call Impl directly so NumerPolicy and DenomPolicy are honoured.
        // Pass the actual loss_count and N from AccumSums so count-fading
        // denominator policies receive real counts rather than nullopt.
        return StatUtils<Decimal>::template computeProfitFactor_FromSums_Impl<
            NumerPolicy, DenomPolicy, ResultLogPFPolicy>(
          sums.sum_log_wins,
          sums.sum_loss_mag,
          m_config.ruin_eps,
          m_config.denom_floor,
          m_config.prior_strength,
          std::optional<int>(sums.loss_count),
          std::optional<int>(sums.N));
      }

      /// Flatten Trade daily-returns then evaluate.
      ///
      /// The result is a profit factor over bars, not over trades: every losing
      /// bar inside a winning trade adds to the denominator, and N and loss_count
      /// count bars. Resampling trades keeps each trade's bars together, but the
      /// statistic is the bar-level one. To get a per-trade PF, pass trades whose
      /// daily returns hold one value, the trade's total log return.
      Decimal operator()(const std::vector<Trade<Decimal>>& trades) const
      {
        if (trades.empty()) return DecimalConstants<Decimal>::DecimalZero;
        std::vector<Decimal> flat;
        flat.reserve(trades.size() * 3);
        for (const auto& trade : trades)
        {
          const auto& daily = trade.getDailyReturns();
          flat.insert(flat.end(), daily.begin(), daily.end());
        }
        return (*this)(flat);
      }

    private:
      LogPFConfig m_config;
    };

    // =========================================================================
    // RobustPFStat<AccumPolicy>
    //
    // Template backing the Robust log(1+PF) family.  Uses a median-based
    // Bayesian prior for the denominator, producing a conservative estimate.
    //
    //   RawReturnsAccumPolicy → operator() accepts raw percent returns
    //   LogBarsAccumPolicy    → operator() accepts pre-computed log-bars
    // =========================================================================
    template<class AccumPolicy>
    struct RobustPFStat
    {
      // --- Statistic interface ---
      static double formatForDisplay(double value) { return std::exp(value) - 1.0; }
      static constexpr bool isRatioStatistic() noexcept { return true; }

      StatisticSupport support() const noexcept
      {
        return StatisticSupport::nonStrictLowerBound(0.0, 1e-12);
      }

      // --- Constructor ---
      explicit RobustPFStat(bool   compressResult = StatUtils::DefaultCompress,
                             double ruin_eps       = StatUtils::DefaultRuinEps,
                             double denom_floor    = StatUtils::DefaultDenomFloor,
                             double prior_strength = StatUtils::DefaultPriorStrength,
                             double stop_loss_pct  = 0.0)
        : m_compressResult(compressResult)
        , m_config(ruin_eps, denom_floor, prior_strength)
        , m_defaultLossMag(stop_loss_pct > 0.0
                             ? std::abs(std::log(1.0 - stop_loss_pct))
                             : 0.0)
      {}

      // --- operator() ---
      Decimal operator()(const std::vector<Decimal>& input) const
      {
        using DC = DecimalConstants<Decimal>;
        if (input.empty()) return DC::DecimalZero;

        const AccumSums sums = AccumPolicy::accumulate(input, m_config.ruin_eps);

        return StatUtils<Decimal>::computeRobustPF_FromSums(
          sums.sum_log_wins,
          sums.sum_log_losses,
          sums.loss_mags,
          m_compressResult,
          m_config.ruin_eps,
          m_config.denom_floor,
          m_config.prior_strength,
          m_defaultLossMag);
      }

    private:
      bool        m_compressResult;
      LogPFConfig m_config;
      double      m_defaultLossMag;
    };

    // =========================================================================
    // Type aliases — all four original names remain valid as drop-in
    // replacements.  Zero call-site changes required.
    //
    // Preferred:  LogProfitFactorStat_LogPF / LogProfitFactorFromLogBarsStat_LogPF
    //   Returns log(PF); bounded above by -log(prior_strength), below only by
    //   the numerator floor (not symmetric).
    //
    // Legacy:     LogProfitFactorStat / LogProfitFactorFromLogBarsStat
    //   Returns log(1+PF); nonneg support; median-based Bayesian prior.
    // =========================================================================
    using LogProfitFactorStat_LogPF            = SymmetricPFStat<RawReturnsAccumPolicy>;
    using LogProfitFactorFromLogBarsStat_LogPF = SymmetricPFStat<LogBarsAccumPolicy>;
    using LogProfitFactorStat                  = RobustPFStat<RawReturnsAccumPolicy>;
    using LogProfitFactorFromLogBarsStat       = RobustPFStat<LogBarsAccumPolicy>;

    // =========================================================================
    // Custom-policy template aliases for the LogPF family.
    //
    // These aliases require the caller to supply BOTH NumerPolicy and DenomPolicy
    // explicitly — there are no defaults.  This is intentional: it forces the
    // call site to be self-documenting about which policies are in effect.
    //
    // Usage (bootstrap stage, for example):
    //
    //   LogProfitFactorFromLogBarsStat_LogPF_Custom<
    //       SmallSampleNumerPolicy,
    //       SmallSampleDenomPolicy> stat(ruin_eps, denom_floor, prior_strength);
    //
    //   LogProfitFactorStat_LogPF_Custom<
    //       SmallSampleNumerPolicy,
    //       SmallSampleDenomPolicy> stat;
    //
    // The plain aliases above remain unchanged for all existing code.
    // =========================================================================
    template<class NumerPolicy, class DenomPolicy>
    using LogProfitFactorStat_LogPF_Custom =
        SymmetricPFStat<RawReturnsAccumPolicy, NumerPolicy, DenomPolicy>;

    template<class NumerPolicy, class DenomPolicy>
    using LogProfitFactorFromLogBarsStat_LogPF_Custom =
        SymmetricPFStat<LogBarsAccumPolicy, NumerPolicy, DenomPolicy>;

    /**
     * @brief Computes the Log Profit Factor from a series of returns.
     * @details This variant takes the logarithm of each return (plus one) before summing,
     * which gives less weight to extreme outliers. Returns where (1+r) is not
     * positive are ignored.
     * Formula: LPF = sum(log(1+r>0)) / abs(sum(log(1+r<0))).
     * @param xs A vector of returns.
     * @param compressResult If true, applies an additional natural log compression to the final result.
     * @return The calculated Log Profit Factor as a Decimal.
     */
    static Decimal computeLogProfitFactor(const std::vector<Decimal>& xs, bool compressResult = false)
    {
      Decimal lw(DecimalConstants<Decimal>::DecimalZero);
      Decimal ll(DecimalConstants<Decimal>::DecimalZero);

      for (auto r : xs)
	{
	  double m = 1 + num::to_double(r);
	  if (m <= 0)
	    continue;

	  Decimal lr(std::log(m));
	  if (r > DecimalConstants<Decimal>::DecimalZero)
	    lw += lr;
	  else
	    ll += lr;
	}

      return computeFactor(lw, ll, compressResult);
    }

    /**
     * @brief Computes the Profit Factor and the required Win Rate (Profitability).
     * @details This function efficiently calculates both the Profit Factor and the minimum
     * win rate required for a strategy to be profitable, based on the relationship
     * between Profit Factor (PF) and Payoff Ratio (Rwl).
     * Formula: P = 100 * PF / (PF + Rwl).
     * @param xs A vector of returns.
     * @return A std::tuple<Decimal, Decimal> containing:
     * - get<0>: The Profit Factor.
     * - get<1>: The required Win Rate (Profitability) as a percentage.
     */
    static std::tuple<Decimal, Decimal> computeProfitability(const std::vector<Decimal>& xs)
    {
      if (xs.empty())
        {
	  return std::make_tuple(DecimalConstants<Decimal>::DecimalZero, DecimalConstants<Decimal>::DecimalZero);
        }

      Decimal grossWins(DecimalConstants<Decimal>::DecimalZero);
      Decimal grossLosses(DecimalConstants<Decimal>::DecimalZero);
      std::size_t numWinningTrades = 0;
      std::size_t numLosingTrades = 0;

      // Efficiently calculate all required components in one loop
      for (const auto& r : xs)
        {
	  if (r > DecimalConstants<Decimal>::DecimalZero)
            {
	      grossWins += r;
	      numWinningTrades++;
            }
	  else if (r < DecimalConstants<Decimal>::DecimalZero)
            {
	      grossLosses += r;
	      numLosingTrades++;
            }
        }

      // 1. Calculate Profit Factor (PF) by reusing the existing helper
      Decimal pf = computeFactor(grossWins, grossLosses, false);

      // 2. Calculate Payoff Ratio (Rwl = AWT / ALT)
      Decimal rwl(DecimalConstants<Decimal>::DecimalZero);
      if (numWinningTrades > 0 && numLosingTrades > 0)
        {
	  Decimal awt = grossWins / Decimal(numWinningTrades);
	  Decimal alt = num::abs(grossLosses) / Decimal(numLosingTrades);

	  // Avoid division by zero if average loss is zero
	  if (alt > DecimalConstants<Decimal>::DecimalZero)
            {
	      rwl = awt / alt;
            }
        }

      // 3. Calculate Profitability (P) using the provided formula: P = 100 * PF / (PF + Rwl)
      Decimal p(DecimalConstants<Decimal>::DecimalZero);
      Decimal denominator = pf + rwl;
      if (denominator > DecimalConstants<Decimal>::DecimalZero)
        {
	  p = (DecimalConstants<Decimal>::DecimalOneHundred * pf) / denominator;
        }

      return std::make_tuple(pf, p);
    }

    /**
     * @brief Computes the Log Profit Factor and Log Profitability.
     * @details This is the log-space equivalent of `computeProfitability`. It calculates
     * the ratio of summed log-returns (Log Profit Factor) and a measure of
     * efficiency (Log Profitability) based on the Log Payoff Ratio.
     * @param xs A vector of returns.
     * @return A std::tuple<Decimal, Decimal> containing:
     * - get<0>: The Log Profit Factor.
     * - get<1>: The Log Profitability as a percentage.
     */
    static std::tuple<Decimal, Decimal> computeLogProfitability(const std::vector<Decimal>& xs)
    {
      if (xs.empty()) {
	return std::make_tuple(DecimalConstants<Decimal>::DecimalZero, DecimalConstants<Decimal>::DecimalZero);
      }

      Decimal log_wins(DecimalConstants<Decimal>::DecimalZero);
      Decimal log_losses(DecimalConstants<Decimal>::DecimalZero);
      size_t num_wins = 0;
      size_t num_losses = 0;

      for (const auto& r : xs) {
	double m = 1 + num::to_double(r);
	if (m <= 0) continue;

	Decimal lr(std::log(m));
	if (r > DecimalConstants<Decimal>::DecimalZero) {
	  log_wins += lr;
	  num_wins++;
	} else if (r < DecimalConstants<Decimal>::DecimalZero) {
	  log_losses += lr;
	  num_losses++;
	}
      }

      // 1. Calculate Log Profit Factor (LPF)
      Decimal lpf = computeFactor(log_wins, log_losses, false);

      // 2. Calculate Log Payoff Ratio (LRWL)
      Decimal lrwl(DecimalConstants<Decimal>::DecimalZero);
      if (num_wins > 0 && num_losses > 0) {
	Decimal avg_log_win = log_wins / Decimal(num_wins);
	Decimal avg_log_loss = num::abs(log_losses) / Decimal(num_losses);
	if (avg_log_loss > DecimalConstants<Decimal>::DecimalZero) {
	  lrwl = avg_log_win / avg_log_loss;
	}
      }

      // 3. Calculate Log Profitability (P_log)
      Decimal p_log(DecimalConstants<Decimal>::DecimalZero);
      Decimal denominator = lpf + lrwl;
      if (denominator > DecimalConstants<Decimal>::DecimalZero) {
	p_log = (DecimalConstants<Decimal>::DecimalOneHundred * lpf) / denominator;
      }

      return std::make_tuple(lpf, p_log);
    }

    /**
     * @brief Compute the autocorrelation function (ACF) ρ[k] for k=0..maxLag, in Decimal.
     *
     * @tparam Decimal  dec::decimal<...> (or compatible numeric) type.
     * @param monthly   Vector of monthly returns (decimal fractions, e.g. 0.012 == +1.2%).
     * @param maxLag    Maximum lag to compute (capped at n-1).
     * @return          std::vector<Decimal> with length (min(maxLag,n-1)+1), ρ[0] == 1.
     *
     * Definition:
     * ρ(k) = sum_{t=k}^{n-1} (x_t - μ)(x_{t-k} - μ) / sum_{t=0}^{n-1} (x_t - μ)^2
     */
    static std::vector<Decimal>
    computeACF(const std::vector<Decimal>& monthly, std::size_t maxLag)
    {
      const std::size_t n = monthly.size();
      if (n < 2) {
        throw std::invalid_argument("computeACF: need at least 2 months to compute ACF.");
      }

      const std::size_t L = (maxLag >= (n - 1)) ? (n - 1) : maxLag;

      // Mean in Decimal
      Decimal mu = Decimal(0);
      for (const auto& v : monthly)
	mu += v;
      
      mu /= Decimal(static_cast<double>(n)); // safe: Decimal / Decimal

      // Centered values and denominator (sum of squares)
      std::vector<Decimal> xd(n);
      Decimal denom = Decimal(0);
      for (std::size_t t = 0; t < n; ++t)
	{
	  xd[t] = monthly[t] - mu;
	  denom += xd[t] * xd[t];
	}

      std::vector<Decimal> acf(L + 1, Decimal(0));
      if (denom == Decimal(0)) {
        // Constant series: define ρ[0]=1 and others = 0
        acf[0] = Decimal(1);
        return acf;
      }

      acf[0] = Decimal(1);

      for (std::size_t k = 1; k <= L; ++k)
	{
	  Decimal num = Decimal(0);
	  for (std::size_t t = k; t < n; ++t)
	    num += xd[t] * xd[t - k];

	  acf[k] = num / denom;   // stays in Decimal
	}

      return acf;
    }

    /**
     * @brief Small-sample block length heuristic: floor(n^(1/3)) clamped to
     *        [minL, maxL].
     *
     * Used when n < 100, where ACF estimates are too noisy for the dependence-
     * mass estimator to be reliable.  The cube-root rule is the standard
     * small-sample heuristic from Politis & White (2004).
     *
     * ## Why cbrt, not pow(..., 1.0/3.0)?
     *
     * std::cbrt(n) is more readable and avoids floating-point edge cases from
     * representing 1/3 as a double.  For the integer inputs used here the two
     * expressions produce identical results in practice, but cbrt makes the
     * intent unambiguous.
     *
     * ## Why floor, not round?
     *
     * The heuristic is a conservative lower bound on the optimal block length
     * in small samples.  Flooring keeps the estimate conservative; rounding
     * would inflate it by up to 0.5 relative to the cube root.
     *
     * @param n     Sample size.  Must be >= 1.
     * @param minL  Minimum block length.
     * @param maxL  Maximum block length.
     * @return      max(minL, min(maxL, floor(n^(1/3))))
     */
    static unsigned
    computeSmallSampleBlockLength(std::size_t n, unsigned minL, unsigned maxL)
    {
      // std::cbrt returns the real cube root; std::floor truncates toward zero.
      // Cast order matters: floor first (stays double), then cast to size_t.
      const std::size_t cubeRootFloor =
          static_cast<std::size_t>(std::floor(std::cbrt(static_cast<double>(n))));
 
      return static_cast<unsigned>(
          std::max<std::size_t>(
              minL,
              std::min<std::size_t>(maxL, cubeRootFloor)));
    }

    // If you are not a statistician, this note explains the algorithm in the two
    // computeXxxTaperedMass functions in plain terms before the formal details.
    //
    // -------------------------------------------------------------------------
    // THE CORE PROBLEM: correlated observations are worth less than they look
    // -------------------------------------------------------------------------
    //
    // Imagine you want to know the average daily return of a stock over the last
    // 3000 days.  If each day's return were completely independent of every other
    // day's, you would have 3000 truly independent data points and the average
    // would be very precise.
    //
    // But financial returns are not independent.  Volatile days tend to cluster
    // together: if today is a volatile day, tomorrow is more likely to be
    // volatile too (this is called volatility clustering, or GARCH).  That means
    // some of your 3000 observations are nearly redundant — they are saying
    // roughly the same thing as their neighbours.  The "effective" number of
    // independent data points might be only 500, not 3000.
    //
    // The bootstrap is affected by this.  If you naively resample 3000
    // observations one-at-a-time (treating them as if they are independent), you
    // will accidentally break up those volatility clusters, mixing calm days into
    // a stormy period.  The bootstrap distribution will look artificially smooth
    // — your confidence intervals will be too narrow.
    //
    // The block bootstrap fixes this by resampling contiguous BLOCKS of
    // observations.  If the block length is L=8, each resample picks up an
    // 8-day chunk, keeping the cluster structure intact within each chunk.
    //
    // THE QUESTION THEN BECOMES: how big should L be?
    //
    // -------------------------------------------------------------------------
    // THE INTUITION: L should equal the "effective dependence horizon"
    // -------------------------------------------------------------------------
    //
    // Think of it this way.  If two observations that are k days apart are
    // essentially unrelated (autocorrelation ρ(k) ≈ 0), there is no point
    // keeping them in the same block.  But if observations k days apart are
    // still noticeably correlated, you want your blocks to be long enough to
    // capture that.
    //
    // The "dependence horizon" is a summary of how far the autocorrelation
    // reaches.  A series with strong autocorrelation out to lag 10 needs
    // blocks of ~10; a series with weak autocorrelation that dies by lag 2
    // only needs blocks of ~2.
    //
    // The standard formula for this horizon is:
    //
    //   τ  =  1  +  2 · Σ_{k=1}^{∞}  ρ(k)
    //
    // where ρ(k) is the autocorrelation at lag k.  The intuition:
    //
    //   - If the series is IID (all ρ(k)=0), then τ=1 and L=1 is optimal.
    //   - If the series has strong positive autocorrelation, the sum is large,
    //     τ is large, and a bigger block length is needed.
    //   - If the series is mean-reverting (negative autocorrelation), the sum
    //     is negative, τ is clamped to 1, and no blocking beyond minL is needed
    //     because mean reversion actually makes nearby observations MORE
    //     informative, not less.
    //
    // The factor 2 is not a tuning parameter — it comes from the mathematical
    // fact that the sum runs over all lags k = -∞..+∞, and by symmetry
    // (ρ(-k) = ρ(k)), the k>0 half contributes once more than the k=0 term.
    //
    // -------------------------------------------------------------------------
    // THE PRACTICE: we can't sum to infinity, so we taper
    // -------------------------------------------------------------------------
    //
    // We only have K lags from the sample ACF, not infinitely many.  The naive
    // approach would be to just truncate:
    //
    //   mass  =  Σ_{k=1}^{K}  ρ(k)
    //
    // But this causes a problem.  ACF estimates at high lags are noisy (because
    // fewer pairs of observations contribute to them), and abruptly cutting off
    // the sum at lag K creates artificial ringing — the mass estimate jumps
    // around depending on whether one noisy high-lag ACF value happens to be
    // above or below zero.
    //
    // The fix is to give lower weight to higher lags (which are noisier) and
    // higher weight to lower lags (which are estimated from more pairs and are
    // more reliable).  This is called TAPERING.
    //
    // The specific taper used here — the Bartlett taper — linearly reduces
    // weight from 1 at lag 1 to 0 at lag K:
    //
    //   w_k  =  1  -  k / (K + 1)
    //
    // So the final formula is:
    //
    //   mass  =  Σ_{k=1}^{K}  w_k · ρ(k)  =  Σ_{k=1}^{K}  (1 - k/(K+1)) · ρ(k)
    //
    // This is not a bespoke invention — it is the formula used by the famous
    // Newey-West HAC (heteroscedasticity and autocorrelation consistent)
    // estimator, which is one of the most widely used tools in econometrics.

    /**
     * @brief Signed tapered Bartlett dependence mass for the raw-return channel.
     *
     * Computes:
     *
     *   rawMass = sum_{k=1}^{K}  w_k * rho[k]
     *
     * where:
     *
     *   rho[k]  = acf[k]  (SIGNED — not absolute value)
     *   w_k     = 1 - k / (K + 1)   (Bartlett linear taper)
     *   K       = acf.size() - 1
     *
     * ## Why signed rho?
     *
     * The dependence mass feeds into the long-run variance (LRV) inflation
     * formula tau = 1 + 2*mass, which is the standard LRV factor for a
     * stationary process.  For a mean-reverting series (rho[1] < 0), the
     * signed sum is negative, correctly reducing tau toward 1.  Using |rho|
     * instead would assign the same tau to a mean-reverting series (phi < 0)
     * and a momentum series (phi > 0) of equal magnitude, even though the two
     * have opposite implications for bootstrap variance.
     *
     * ## Why Bartlett taper?
     *
     * The Bartlett linear taper w_k = 1 - k/(K+1) down-weights higher lags
     * smoothly to zero at k=K.  This prevents isolated high-lag ACF values
     * from dominating the mass estimate, which was the root cause of the
     * discontinuous block length jumps observed with binary threshold tests.
     *
     * ## Why K from acf.size() - 1, not from the caller?
     *
     * The weight denominator K+1 must equal the number of lags actually
     * present in acf.  If computeACF truncates the ACF earlier than the
     * requested maxLag (which it does when n-1 < maxLag), using the original
     * maxLag as K would produce weights that don't reach zero at the last lag,
     * breaking the taper property.
     *
     * @param acf  ACF vector with acf[0] = 1.  Must have at least 1 element.
     * @return     Signed tapered Bartlett sum over lags 1..K.
     *             Can be negative for mean-reverting series.
     */
    static double
    computeSignedTaperedMass(const std::vector<Decimal>& acf)
    {
      const std::size_t K = acf.size() - 1;
      double mass = 0.0;
      for (std::size_t k = 1; k <= K; ++k)
      {
        const double rho    = acf[k].getAsDouble();          // signed
        const double weight = 1.0 - (static_cast<double>(k) /
                              static_cast<double>(K + 1));
        mass += weight * rho;
      }
      return mass;
    }
 
    /**
     * @brief Unsigned tapered Bartlett dependence mass for the volatility
     *        clustering channel.
     *
     * Computes:
     *
     *   absMass = sum_{k=1}^{K}  w_k * |rho[k]|
     *
     * where:
     *
     *   |rho[k]| = std::fabs(acf[k])   (absolute value)
     *   w_k      = 1 - k / (K + 1)     (Bartlett linear taper)
     *   K        = acf.size() - 1
     *
     * ## Why |rho| here, but signed rho for the raw channel?
     *
     * This function is called with the ACF of |r_t| (absolute log-returns),
     * which captures GARCH-type volatility clustering.  Volatility clustering
     * always manifests as positive ACF of |r_t|: large moves tend to cluster
     * together regardless of sign.  There is no theoretical case where negative
     * ACF of |r_t| would warrant a smaller block length, so signed and absolute
     * interpretations coincide here.
     *
     * The absolute value in the formula is therefore redundant for a well-
     * formed abs-return ACF (which is always non-negative in expectation), but
     * it guards against small numerical negative values in finite-sample ACF
     * estimates that would otherwise pull the mass slightly negative.
     *
     * See computeSignedTaperedMass for details on why the Bartlett taper and
     * K-from-size design choices are correct.
     *
     * @param acf  ACF vector with acf[0] = 1.  Must have at least 1 element.
     * @return     Non-negative tapered Bartlett sum over lags 1..K.
     *             Always >= 0.
     */
    static double
    computeAbsTaperedMass(const std::vector<Decimal>& acf)
    {
      const std::size_t K = acf.size() - 1;
      double mass = 0.0;
      for (std::size_t k = 1; k <= K; ++k)
      {
        const double rhoAbs = std::fabs(acf[k].getAsDouble());
        const double weight = 1.0 - (static_cast<double>(k) /
                              static_cast<double>(K + 1));
        mass += weight * rhoAbs;
      }
      return mass;
    }

    /**
     * @brief Suggest a stationary-bootstrap block length from a decimal return
     *        series.
     *
     * This is the single entry point for block length selection.  The caller
     * provides a series of decimal returns; all internal transformations
     * (log-return conversion, ACF computation, absolute-return ACF, dependence-
     * mass estimation) are implementation details hidden from the caller.
     *
     * ---------------------------------------------------------------------------
     * INPUT FORMAT
     * ---------------------------------------------------------------------------
     *
     * @p decimalReturns must contain returns expressed as decimal fractions:
     *
     *   0.015  means +1.5%
     *  -0.023  means -2.3%
     *
     * Do NOT pass percent values (1.5, -2.3) or pre-computed log-returns.
     * The function applies log(1 + r) internally; passing already-transformed
     * values will silently produce incorrect results.
     *
     * If your data is in percent-ROC format, divide by 100 before calling:
     *
     *   decimalReturn = rocPercent / 100
     *
     * ---------------------------------------------------------------------------
     * WHY ONE FUNCTION, ONE ALGORITHM
     * ---------------------------------------------------------------------------
     *
     * Two previous designs were retired:
     *
     * Design 1 — single ACF + Bonferroni threshold + consecutive-lag rule.
     *   Fragile: block length jumped from 2 to 12 when a single ACF value
     *   moved 0.002 across a significance boundary.  The family-wise error rate
     *   was ~22% across 20 lags even after corrections, because binary
     *   significance testing is inherently discontinuous.
     *
     * Design 2 — two pre-computed ACFs + dependence-mass estimator (overloaded).
     *   Better algorithm but leaked implementation detail to callers: they had to
     *   compute log-returns, compute abs log-returns, compute both ACFs, and then
     *   call the function.  Any caller omitting the log transformation would get
     *   a wrong but plausible-looking result.
     *
     * This design internalises every transformation.  The caller's only
     * responsibility is to supply decimal returns in the correct format.
     *
     * ---------------------------------------------------------------------------
     * WHY BLOCK LENGTH MATTERS: THE CORE PROBLEM
     * ---------------------------------------------------------------------------
     *
     * When observations in a time series are correlated with each other, the
     * effective sample size is smaller than the actual sample size n.  Volatile
     * days in equity returns tend to cluster together (a large move today
     * predicts a large move tomorrow), so some of the n observations are
     * nearly redundant — they are telling you roughly the same thing as their
     * neighbours.
     *
     * A naive IID bootstrap (resample one observation at a time) breaks up
     * these clusters, mixing calm days into stormy periods.  The bootstrap
     * distribution looks artificially smooth — confidence intervals are too
     * narrow.  The block bootstrap fixes this by resampling contiguous blocks
     * of L observations, keeping the local dependence structure intact within
     * each block.
     *
     * The question is: how large should L be?
     *
     * ---------------------------------------------------------------------------
     * HOW BLOCK LENGTH IS CHOSEN: THE DEPENDENCE HORIZON
     * ---------------------------------------------------------------------------
     *
     * The block length L should approximately match the "dependence horizon" —
     * how many lags out the autocorrelation stays meaningfully non-zero.  The
     * standard formula for this horizon is the long-run variance (LRV) inflation
     * factor:
     *
     *   τ  =  1  +  2 · Σ_{k=1}^{∞}  ρ(k)
     *
     * where ρ(k) is the autocorrelation at lag k.  Intuition:
     *
     *   - IID series (all ρ(k)=0):      τ=1  →  L=1 is optimal.
     *   - Momentum (positive ρ):         τ>1  →  a larger block is needed.
     *   - Mean-reverting (negative ρ):   τ<1  →  no extra blocking needed;
     *                                           the IID bootstrap is already
     *                                           conservative.  Clamped to τ=1.
     *
     * The factor 2 is not a tuning parameter.  It comes from the symmetry of
     * autocovariances: ρ(-k) = ρ(k), so summing over all integer lags
     * k = -∞..+∞ equals 1 + 2·(sum over k = 1..∞).
     *
     * In practice we only have K sample ACF lags, not infinitely many.
     * Abruptly truncating the sum at lag K causes instability: one noisy
     * high-lag ACF value can dominate the estimate.  The fix is to apply a
     * taper — a set of decreasing weights that give more importance to lower
     * lags (estimated from many observation pairs, thus reliable) and less to
     * higher lags (estimated from fewer pairs, thus noisy).
     *
     * The Bartlett linear taper used here is:
     *
     *   w_k = 1 − k / (K + 1)
     *
     * giving the dependence mass:
     *
     *   mass = Σ_{k=1}^{K}  w_k · ρ(k)
     *
     * This is mathematically the Newey-West HAC estimator — one of the most
     * widely validated estimators in econometrics.  Rounding τ = 1 + 2·mass
     * to the nearest integer then gives the block length L.
     *
     * ---------------------------------------------------------------------------
     * TWO CHANNELS: DIRECTION AND MAGNITUDE
     * ---------------------------------------------------------------------------
     *
     * Financial returns exhibit two distinct dependence structures that require
     * separate treatment:
     *
     * Channel 1 — Raw log-return ACF (signed mass, computeSignedTaperedMass):
     *   Measures whether tomorrow's DIRECTION is predictable from today's.
     *   For most daily equity returns this is near zero; for mean-reverting
     *   series it is negative.  Uses SIGNED ρ(k) so that mean reversion
     *   correctly reduces the required block length rather than inflating it.
     *
     * Channel 2 — Absolute log-return ACF (abs mass, computeAbsTaperedMass):
     *   Measures whether tomorrow's MAGNITUDE is predictable from today's.
     *   This is almost always strongly positive for daily returns — a big
     *   move today (in either direction) predicts a big move tomorrow.  This
     *   is volatility clustering (GARCH), and it is the dominant reason why
     *   the block bootstrap needs L > 1 for financial data.  Uses |ρ(k)|
     *   because volatility clustering is inherently a positive-dependence
     *   phenomenon.
     *
     * A numerical example (FXI ETF, n=3449 daily observations):
     *
     *   raw ACF:  ρ(1) ≈ -0.137  (slight mean reversion in direction)
     *   abs ACF:  ρ(1) ≈  0.346, ρ(2) ≈ 0.364, ..., ρ(20) ≈ 0.281
     *             (strong, persistent volatility clustering)
     *
     *   rawMass ≈ -0.40   →  tauRaw = max(1, 0.20) = 1.00  →  L_raw = 2
     *   absMass ≈  3.39   →  tauAbs = 7.78                 →  L_abs = 8
     *
     *   L = max(2, 8) = 8
     *
     * In plain terms: direction is mildly mean-reverting (no extra blocking
     * needed) but volatility clusters for ~8 trading days on average, so
     * blocks of 8 are used to preserve that local volatility environment
     * in the bootstrap resamples.
     *
     * ---------------------------------------------------------------------------
     * ALGORITHM
     * ---------------------------------------------------------------------------
     *
     * Step 1.  Compute log-returns:  r_log[t] = log(1 + r[t]).
     *
     * Step 2.  Compute abs log-returns: r_abs[t] = |r_log[t]|.
     *
     * Step 3.  Compute both ACFs up to K = min(maxLag, n-1) lags:
     *
     *            acfRaw = ACF(r_log)
     *            acfAbs = ACF(r_abs)
     *
     * Step 4.  Compute tapered Bartlett dependence masses via helpers:
     *
     *            rawMass = computeSignedTaperedMass(acfRaw)   (SIGNED)
     *            absMass = computeAbsTaperedMass(acfAbs)       (unsigned)
     *
     *            See those functions for the taper formula and rationale.
     *
     * Step 5.  Compute effective dependence horizons:
     *
     *            tauRaw = max(1,  1 + 2 * rawMass)
     *            tauAbs =         1 + 2 * absMass    (always >= 1)
     *
     *          tauRaw is clamped to >= 1 because mean-reverting series produce
     *          negative rawMass.  For such series the IID bootstrap already
     *          over-estimates variance; a block of minL is appropriate.
     *
     * Step 6.  Convert each tau to an integer block length and combine:
     *
     *            L_raw = clamp(round(tauRaw), minL, maxL)
     *            L_abs = clamp(round(tauAbs), minL, maxL)
     *            L     = max(L_raw, L_abs)
     *
     *          max(L_raw, L_abs) ensures the bootstrap preserves whichever
     *          dependence channel is stronger.  For daily equity series the
     *          absolute channel (GARCH volatility clustering) typically dominates.
     *
     * ---------------------------------------------------------------------------
     * SMALL-SAMPLE FALLBACK (n < 100)
     * ---------------------------------------------------------------------------
     *
     * Below n = 100 the ACF estimates are too noisy for the dependence-mass
     * estimator.  The function delegates to computeSmallSampleBlockLength which
     * returns floor(cbrt(n)) clamped to [minL, maxL].
     *
     * ---------------------------------------------------------------------------
     * WHY minL = 2 AND NOT 1
     * ---------------------------------------------------------------------------
     *
     * Failing to detect autocorrelation is not the same as proving independence.
     * Two practical reasons to keep L >= 2 even for apparently white-noise data:
     *
     * 1. Test power: at n = 3000 the detection threshold is ~0.055.
     *    Autocorrelations below that level are real but undetectable.  Daily
     *    returns routinely carry 0.01-0.04 from microstructure effects.
     *
     * 2. Volatility clustering: near-zero raw ACF is consistent with significant
     *    ACF of |r_t|.  L = 2 preserves adjacent observation pairs and partially
     *    captures this structure; L = 1 (IID) destroys it entirely.
     *
     * ---------------------------------------------------------------------------
     * DEBUG OUTPUT
     * ---------------------------------------------------------------------------
     *
     * Pass a non-null ostream pointer to @p debugOs to print the ACF values,
     * dependence masses, tau values, and suggested block lengths.  The default
     * is nullptr (no output).  The caller can pass std::cout, a log file stream,
     * or a std::ostringstream for testing.  Output is produced only for the
     * ACF path (n >= 100); the small-sample fallback does not print because
     * there is nothing ACF-related to show.
     *
     * ---------------------------------------------------------------------------
     *
     * @param decimalReturns  Return series as decimal fractions (0.015 = +1.5%).
     *                        Must contain at least 2 observations.
     *                        Do NOT pass percent values or log-returns.
     * @param maxLag          Maximum ACF lag.  Capped at n-1 internally.
     *                        Default 20 is appropriate for daily financial data.
     * @param minL            Minimum block length.  Default 2.
     * @param maxL            Maximum block length.  Default 12.
     * @param debugOs         Optional output stream for diagnostic printing.
     *                        Pass nullptr (default) for no output.
     *                        Pass &std::cout for console output.
     * @return                Suggested block length in [minL, maxL].
     * @throws std::invalid_argument if decimalReturns has fewer than 2 elements.
     */
    static unsigned
    suggestStationaryBlockLength(const std::vector<Decimal>& decimalReturns,
                                 std::size_t   maxLag  = 20,
                                 unsigned      minL    = 2,
                                 unsigned      maxL    = 12,
                                 std::ostream* debugOs = nullptr)
    {
      const std::size_t n = decimalReturns.size();
 
      if (n < 2)
        throw std::invalid_argument(
            "suggestStationaryBlockLength: need at least 2 observations.");
 
      // -----------------------------------------------------------------------
      // Small-sample fallback: ACF too noisy below n=100
      // -----------------------------------------------------------------------
      if (n < 100)
        return computeSmallSampleBlockLength(n, minL, maxL);
 
      // -----------------------------------------------------------------------
      // Step 1 & 2: log-returns and absolute log-returns
      //
      // percentBarsToLogBars computes log(1 + r) for each decimal return r.
      // This is an internal implementation choice; callers are not required to
      // know that log-returns are used for the ACF.
      // -----------------------------------------------------------------------
      const std::vector<Decimal> logReturns =
          percentBarsToLogBars(decimalReturns);
 
      std::vector<Decimal> absReturns;
      absReturns.reserve(n);
      for (const auto& v : logReturns)
        absReturns.push_back(
            v < DecimalConstants<Decimal>::DecimalZero ? -v : v);
 
      // -----------------------------------------------------------------------
      // Step 3: compute both ACFs
      // -----------------------------------------------------------------------
      const std::size_t K      = std::min<std::size_t>(maxLag, n - 1);
      const auto        acfRaw = computeACF(logReturns, K);
      const auto        acfAbs = computeACF(absReturns,  K);
 
      // -----------------------------------------------------------------------
      // Step 4: tapered Bartlett dependence masses
      // -----------------------------------------------------------------------
      const double rawMass = computeSignedTaperedMass(acfRaw);
      const double absMass = computeAbsTaperedMass(acfAbs);
 
      // -----------------------------------------------------------------------
      // Step 5 & 6: tau -> block lengths -> combine
      // -----------------------------------------------------------------------
      const double tauRaw = std::max(1.0, 1.0 + 2.0 * rawMass);
      const double tauAbs =               1.0 + 2.0 * absMass;
 
      const unsigned L_raw = std::max(
          minL, std::min(maxL, static_cast<unsigned>(std::llround(tauRaw))));
 
      const unsigned L_abs = std::max(
          minL, std::min(maxL, static_cast<unsigned>(std::llround(tauAbs))));
 
      const unsigned L = std::max(L_raw, L_abs);
 
      // -----------------------------------------------------------------------
      // Debug output (only when caller requests it)
      // -----------------------------------------------------------------------
      if (debugOs)
      {
        *debugOs << "[suggestStationaryBlockLength] n=" << n
                 << ", maxLag=" << K << "\n";
 
        *debugOs << "  Raw log-return ACF:\n";
        for (std::size_t i = 0; i < acfRaw.size(); ++i)
          *debugOs << "    rho_raw[" << i << "] = " << acfRaw[i] << "\n";
 
        *debugOs << "  Absolute log-return ACF:\n";
        for (std::size_t i = 0; i < acfAbs.size(); ++i)
          *debugOs << "    rho_abs[" << i << "] = " << acfAbs[i] << "\n";
 
        *debugOs << "  Raw dependence mass (signed) = " << rawMass << "\n";
        *debugOs << "  Abs dependence mass (|rho|)  = " << absMass << "\n";
        *debugOs << "  tau_raw = max(1, 1 + 2*" << rawMass << ") = "
                 << tauRaw << "  ->  L_raw = " << L_raw << "\n";
        *debugOs << "  tau_abs = 1 + 2*" << absMass << " = "
                 << tauAbs << "  ->  L_abs = " << L_abs << "\n";
        *debugOs << "  Final L = max(" << L_raw << ", " << L_abs
                 << ") = " << L << "\n";
      }
 
      return L;
    }

    static std::tuple<Decimal, Decimal> getBootStrappedProfitability(const std::vector<Decimal>& barReturns,
								     std::function<std::tuple<Decimal, Decimal>(const std::vector<Decimal>&)> statisticFunc,
								     size_t numBootstraps = 100)
    {
      thread_local static randutils::mt19937_rng rng;
      return getBootstrappedTupleStatistic(barReturns, statisticFunc, numBootstraps, rng);
    }

    static std::tuple<Decimal, Decimal> getBootStrappedProfitability(const std::vector<Decimal>& barReturns,
								     std::function<std::tuple<Decimal, Decimal>(const std::vector<Decimal>&)> statisticFunc,
								     size_t numBootstraps,
								     uint64_t seed)
    {
      randutils::mt19937_rng rng(seed);
      return getBootstrappedTupleStatistic(barReturns, statisticFunc, numBootstraps, rng);
    }

    static std::tuple<Decimal, Decimal> getBootStrappedLogProfitability(const std::vector<Decimal>& barReturns,
									size_t numBootstraps = 100)
    {
      thread_local static randutils::mt19937_rng rng;
      return getBootstrappedTupleStatistic(barReturns, &StatUtils<Decimal>::computeLogProfitability, numBootstraps, rng);
    }

    static std::tuple<Decimal, Decimal> getBootStrappedLogProfitability(const std::vector<Decimal>& barReturns,
									size_t numBootstraps,
									uint64_t seed)
    {
      randutils::mt19937_rng rng(seed);
      return getBootstrappedTupleStatistic(barReturns, &StatUtils<Decimal>::computeLogProfitability, numBootstraps, rng);
    }

    // 🌐 Overload 1: Random bootstrap using thread-local rng
    static std::vector<Decimal> bootstrapWithReplacement(const std::vector<Decimal>& input, size_t sampleSize = 0)
    {
      thread_local static randutils::mt19937_rng rng;
      return bootstrapWithRNG(input, sampleSize, rng);
    }

    // 🔐 Overload 2: Deterministic bootstrap using seed
    static std::vector<Decimal> bootstrapWithReplacement(const std::vector<Decimal>& input, size_t sampleSize, uint64_t seed)
    {
      std::array<uint32_t, 2> seed_data = {static_cast<uint32_t>(seed), static_cast<uint32_t>(seed >> 32)};
      randutils::seed_seq_fe128 seed_seq(seed_data.begin(), seed_data.end());
      randutils::mt19937_rng rng(seed_seq);
      return bootstrapWithRNG(input, sampleSize, rng);
    }

    static Decimal getBootStrappedStatistic(const std::vector<Decimal>& barReturns,
					    std::function<Decimal(const std::vector<Decimal>&)> statisticFunc,
					    size_t numBootstraps = 100)
    {
      if (barReturns.size() < 5)
	return DecimalConstants<Decimal>::DecimalZero;

      std::vector<Decimal> statistics;
      statistics.reserve(numBootstraps);
	
      for (size_t i = 0; i < numBootstraps; ++i)
	{
	  auto sample = StatUtils<Decimal>::bootstrapWithReplacement(barReturns);
	  statistics.push_back(statisticFunc(sample));
	}

      return mkc_timeseries::MedianOfVec(statistics);
    }

    /**
     * @brief Computes the arithmetic mean of a vector of Decimal values.
     * @param data The vector of data points.
     * @return The mean of the data.
     */
    static Decimal computeMean(const std::vector<Decimal>& data)
    {
      if (data.empty()) {
	return DecimalConstants<Decimal>::DecimalZero;
      }
      Decimal sum = std::accumulate(data.begin(), data.end(), DecimalConstants<Decimal>::DecimalZero);
      return sum / Decimal(data.size());
    }

    /**
     * @brief Computes the sample standard deviation using Welford's algorithm.
     * @tparam T Numeric type supporting arithmetic operations and std::sqrt
     * @param data Vector of numeric values
     * @return Standard deviation, or T(0) if n < 2 or variance ≈ 0
     * @note Uses Bessel's correction (n-1 denominator) for unbiased estimation
     * @note Time complexity: O(n), Space complexity: O(1)
     * @warning Returns T(0) for insufficient data; consider using optional<T> version
     */
    template <typename T>
    static T computeStdDev(const std::vector<T>& data)
    {
      static_assert(std::is_arithmetic_v<T>, "T must be a numeric type");
  
      const size_t n = data.size();
      if (n < 2)
	return T(0);

      // Welford's online algorithm for numerical stability
      T mean = T(0);
      T M2 = T(0);
  
      for (size_t i = 0; i < n; ++i) {
	const T& x = data[i];
    
	// Validate input
	if (!std::isfinite(x))
	  throw std::invalid_argument("Input contains non-finite values");
    
	const T delta = x - mean;
	mean += delta / static_cast<T>(i + 1);
	const T delta2 = x - mean;
	M2 += delta * delta2;
      }
  
      const T variance = M2 / static_cast<T>(n - 1);
  
      if (variance <= T(0))
	return T(0);
    
      return std::sqrt(variance);
    }

    /**
     * @brief Computes the standard error of the mean (SEM).
     * @note SEM = StdDev / sqrt(n)
     */
    template <typename T>
    static T computeStandardError(const std::vector<T>& data)
    {
      const size_t n = data.size();
      if (n < 2)
	return T(0);
    
      const T stddev = computeStdDev(data);
      return stddev / std::sqrt(static_cast<T>(n));
    }
      
    /**
     * @brief Computes the (unbiased) sample variance given a precomputed mean.
     * Returns 0 when data.size() < 2.
     */
    static Decimal computeVariance(const std::vector<Decimal>& data, const Decimal& mean)
    {
      const size_t n = data.size();
      if (n < 2)
        return DecimalConstants<Decimal>::DecimalZero;

      Decimal sq_sum = std::accumulate(data.begin(), data.end(), DecimalConstants<Decimal>::DecimalZero,
				       [&mean](const Decimal& acc, const Decimal& val) {
					 const Decimal diff = (val - mean);
					 return acc + diff * diff;
				       });

      // Unbiased sample variance (N-1)
      return sq_sum / Decimal(n - 1);
    }

    /**
     * @brief Single-pass, numerically stable mean and (unbiased) variance via Welford.
     * Returns {0,0} for empty; variance=0 for n<2.
     */
    static std::pair<Decimal, Decimal> computeMeanAndVariance(const std::vector<Decimal>& data)
    {
      const size_t n = data.size();
      if (n == 0)
        return {DecimalConstants<Decimal>::DecimalZero, DecimalConstants<Decimal>::DecimalZero};

      // Accumulate in long double for stability; convert back to Decimal at the end.
      long double mean = 0.0L;
      long double m2   = 0.0L;
      size_t k = 0;

      for (const auto& d : data)
 {
   const long double x = static_cast<long double>(num::to_double(d));
   ++k;
   const long double delta  = x - mean;
   mean += delta / static_cast<long double>(k);
   const long double delta2 = x - mean;
   m2 += delta * delta2;
 }

      if (k < 2)
        return {Decimal(mean), DecimalConstants<Decimal>::DecimalZero};

      const long double var = m2 / static_cast<long double>(k - 1);  // unbiased
      return {Decimal(mean), Decimal(var)};
    }

    /**
     * @brief Computes Moors' Kurtosis (K_Moors) and returns the excess.
     *
     * @details Moors' Kurtosis is a robust, quantile-based measure of a distribution's peakedness
     * and tail heaviness, providing an alternative to the traditional (Fisher's) moment-based kurtosis
     * that is less sensitive to extreme outliers.
     *
     * The formula uses the spread between octiles (O1, O3, O5, O7) normalized by the
     * interquartile range (IQR = Q3 - Q1):
     * $$K_{Moors} = (O7 - O5) + (O3 - O1) / (Q3 - Q1)$$
     *
     * This function returns the **excess Moors' Kurtosis**, which is defined as:
     * $$K_{Excess} = K_{Moors} - 1.233$$
     * where $1.233$ is the theoretical value of Moors' Kurtosis for the **Normal distribution**.
     *
     * A positive excess kurtosis ($K_{Moors} > 1.233$) indicates **leptokurtosis**
     * (heavier tails and a more pronounced peak than a Normal distribution), which is common
     * in financial return series.
     *
     * @param v A constant reference to a vector of Decimal values.
     * @return The excess Moors' Kurtosis ($K_{Moors} - 1.233$) as a Decimal.
     * Returns DecimalZero if the sample size is < 7 or the denominator ($Q3-Q1$) is zero.
     *
     * @see Moors, J.J.A. (1988). "A quantile alternative for kurtosis". *The Statistician*, 37(1), 25-32.
     * (Defines the $K_{Moors}$ statistic and its normal-case value.)
     */
    static Decimal getMoorsKurtosis(const std::vector<Decimal>& v)
    {
      using Consts = DecimalConstants<Decimal>;
      
      // Need at least 7 points for stable octile estimation (N=8 guarantees integer indices for O1/O7).
      if (v.size() < 7) 
          return Consts::DecimalZero;
      
      // K_Moors for Normal is approx 1.233
      const Decimal NormalKurtosis = Decimal(1.233);
      
      // Quantile function takes a copy and sorts internally. Pass the copy v.
      
      // Quartiles (for the denominator)
      const Decimal q1 = StatUtils<Decimal>::quantile(v, 0.25);
      const Decimal q3 = StatUtils<Decimal>::quantile(v, 0.75);
      
      // Octiles (for the numerator)
      const Decimal o1 = StatUtils<Decimal>::quantile(v, 0.125);
      const Decimal o3 = StatUtils<Decimal>::quantile(v, 0.375);
      const Decimal o5 = StatUtils<Decimal>::quantile(v, 0.625);
      const Decimal o7 = StatUtils<Decimal>::quantile(v, 0.875);
      
      const Decimal denominator = q3 - q1;
      if (denominator == Consts::DecimalZero)
          return Consts::DecimalZero;
          
      const Decimal numerator   = (o7 - o5) + (o3 - o1);
      const Decimal moors_kurt = numerator / denominator;
      
      // Return EXCESS Moors' Kurtosis: K_Moors - K_Normal (1.233)
      return moors_kurt - NormalKurtosis;
    }

    /**
     * @brief Computes the Bowley (Quartile) Skewness (B).
     *
     * @details Bowley Skewness (also known as the Quartile Coefficient of Skewness) is a robust
     * measure of asymmetry based purely on the quartiles of the data. Since it does not rely
     * on the mean or higher moments, it is highly **resistant to outliers** and is preferred
     * for heavy-tailed or highly skewed financial data.
     *
     * The formula is:
     * $$B = (Q_1 + Q_3 - 2 \cdot Q_2) / (Q_3 - Q_1)$$
     * where $Q_1$, $Q_2$ (median), and $Q_3$ are the 25th, 50th, and 75th percentiles.
     *
     * The coefficient ranges from $-1$ to $+1$.
     * * **$B > 0$**: Positively skewed (right-skewed); longer/heavier upper tail.
     * * **$B < 0$**: Negatively skewed (left-skewed); longer/heavier lower tail (e.g., larger downside moves).
     * * **$B \approx 0$**: Symmetric distribution.
     *
     * @param v A constant reference to a vector of Decimal values.
     * @return The Bowley Skewness (B) as a Decimal. Returns DecimalZero if the sample size
     * is < 4 or the interquartile range ($Q3-Q1$) is numerically tiny.
     *
     * @see Bowley, A. L. (1920). *Elements of Statistics*. P. S. King & Son.
     * (One of the early proponents of this measure for descriptive statistics.)
     */
    static Decimal getBowleySkewness(const std::vector<Decimal>& v)
    {
      using Consts = DecimalConstants<Decimal>;

      const std::size_t n = v.size();
      if (n < 4)
        return Consts::DecimalZero;

      const Decimal q1 = StatUtils<Decimal>::quantile(v, 0.25);
      const Decimal q2 = StatUtils<Decimal>::quantile(v, 0.50);
      const Decimal q3 = StatUtils<Decimal>::quantile(v, 0.75);

      const Decimal denominator = q3 - q1;
      if (denominator == Consts::DecimalZero)
        return Consts::DecimalZero;

      // Optional: small “tiny” guard on the denominator
      const double dDen = std::fabs(num::to_double(denominator));
      const double tiny = 1e-12;
      if (dDen < tiny)
        return Consts::DecimalZero;

      const Decimal numerator = q1 + q3 - q2 * Decimal(2.0);
      return numerator / denominator;
    }

    /**
     * @brief Measures asymmetry in tail spread between lower and upper sides.
     *
     * @details
     * Uses 10–50–90% quantiles by default:
     *
     * lowerSpan = Q50 - Q10
     * upperSpan = Q90 - Q50
     *
     * Returns:
     * tailRatio = max(lowerSpan, upperSpan) / min(lowerSpan, upperSpan)
     *
     * If either span is non-positive or too small: returns 1.0.
     *
     * Interpretation:
     * ~1.0  → roughly symmetric tails around the median
     * >>1.0 → one side is much more stretched (heavier or more volatile tail)
     */
    static double getTailSpanRatio(const std::vector<Decimal>& v,
				   double pLow  = 0.10,
				   double pHigh = 0.90)
    {
      const std::size_t n = v.size();
      if (n < 8)
        return 1.0;  // too small to say much

      const Decimal qLow  = StatUtils<Decimal>::quantile(v, pLow);
      const Decimal qMed  = StatUtils<Decimal>::quantile(v, 0.50);
      const Decimal qHigh = StatUtils<Decimal>::quantile(v, pHigh);

      const double dLow  = num::to_double(qLow);
      const double dMed  = num::to_double(qMed);
      const double dHigh = num::to_double(qHigh);

      const double lowerSpan = dMed - dLow;
      const double upperSpan = dHigh - dMed;

      // If either span is non-positive or extremely small, treat as symmetric.
      const double tiny = 1e-12 * std::max(1.0, std::fabs(dMed));
      if (lowerSpan <= tiny || upperSpan <= tiny)
        return 1.0;

      const double lo = std::min(lowerSpan, upperSpan);
      const double hi = std::max(lowerSpan, upperSpan);
      return hi / lo;
    }

    struct QuantileShape
    {
      double bowleySkew        {0.0};
      double tailRatio         {1.0};
      bool   hasStrongAsymmetry{false};
      bool   hasHeavyTails     {false};
    };

    /**
     * @brief Robust, quantile-based shape summary (Bowley skew + tail span ratio).
     *
     * @details This function combines two highly robust, non-moment-based statistics—
     * **Bowley Skewness** and the **Tail Span Ratio**—to provide a comprehensive summary
     * of a distribution's shape, specifically its asymmetry and tail heaviness.
     *
     * 1.  **Bowley Skew (bowleySkew):** Measures overall asymmetry in the body of the distribution.
     * 2.  **Tail Span Ratio (tailRatio):** Quantifies tail asymmetry by comparing the
     * spread of the lower tail ($Q_{50}-Q_{10}$) to the upper tail ($Q_{90}-Q_{50}$).
     * A high ratio (>> 1) indicates that one tail is much more extended/volatile than the other.
     *
     * The resulting struct classifies the distribution's shape based on two critical flags:
     * * `hasStrongAsymmetry`: True if $| \text{bowleySkew} | >= \text{bowleyThreshold}$.
     * * `hasHeavyTails`: True if $\text{tailRatio} >= \text{tailRatioThreshold}$.
     *
     * This summary is particularly valuable in finance for assessing the non-Normal characteristics
     * of returns (e.g., negative skew and high tail risk) without being corrupted by rare, massive outliers.
     *
     * @param v A constant reference to a vector of Decimal values.
     * @param bowleyThreshold Absolute threshold for Bowley Skewness to be considered "strong asymmetry" (default: 0.30).
     * @param tailRatioThreshold Threshold for the Tail Span Ratio to be considered "heavy tails" (default: 2.50).
     * @return A `QuantileShape` struct containing the computed statistics and boolean flags.
     */
    static inline QuantileShape
    computeQuantileShape(const std::vector<Decimal>& v,
			 double bowleyThreshold    = 0.30,
			 double tailRatioThreshold = 2.50)
    {
      QuantileShape out;

      const std::size_t n = v.size();
      if (n < 8)
        return out;

      // Bowley skew via standalone helper
      const Decimal bowleyDec = StatUtils<Decimal>::getBowleySkewness(v);
      const double  bowley    = num::to_double(bowleyDec);
      out.bowleySkew          = bowley;

      // Tail span ratio via standalone helper
      const double tailRatio  = StatUtils<Decimal>::getTailSpanRatio(v, 0.10, 0.90);
      out.tailRatio           = tailRatio;

      out.hasStrongAsymmetry  = (std::fabs(bowley)   >= bowleyThreshold);
      out.hasHeavyTails       = (tailRatio           >= tailRatioThreshold);

      return out;
    }

    /**
     * @brief Computes robust, quantile-based skewness and excess kurtosis.
     *
     * @details This function calculates two non-moment-based measures of distribution shape:
     * **Bowley Skewness** and **Moors' Excess Kurtosis**.
     *
     * Unlike traditional Fisher's moment-based statistics, these quantile-based measures are
     * highly **robust to extreme outliers** in the data, making them particularly suitable
     * for analyzing real-world financial returns where catastrophic events can heavily
     * distort moment-based results.
     *
     * 1.  **Skewness (First element):** Calculated using `getBowleySkewness`. This measures the
     * asymmetry of the distribution based on quartiles. A negative value indicates a
     * heavier left (negative) tail, common in financial losses.
     * 2.  **Excess Kurtosis (Second element):** Calculated using `getMoorsKurtosis`. This measures
     * the heaviness of the tails relative to the Normal distribution (where $K_{Excess} \approx 0$).
     * A positive value indicates fatter tails (leptokurtosis).
     *
     * **Robustness Note:** The result is always based on the more stable quantile methods
     * (Bowley/Moors), not the standard Fisher's moments, which are also available in
     * `computeSkewAndExcessKurtosisFisher`.
     *
     * @param v A constant reference to a vector of Decimal values.
     * @return A `std::pair<double, double>` containing:
     * - **First:** Bowley Skewness (B).
     * - **Second:** Moors' Excess Kurtosis ($K_{Excess}$).
     * Returns $\{0.0, 0.0\}$ if the sample size is less than 7 (the minimum required
     * for a stable Moors' Kurtosis calculation).
     * @see getBowleySkewness
     * @see getMoorsKurtosis
     */
    static inline std::pair<double,double>
    computeSkewAndExcessKurtosis(const std::vector<Decimal>& v)
    {
      const std::size_t n = v.size();
      
      // Minimum sample size is n=7 for the octile-based Moors' Kurtosis.
      if (n < 7) {
        // Moment-based calculations for N < 7 are highly unstable; return zero.
	    return {0.0, 0.0};
      }
      
      // 1. Compute Bowley Skewness (B) - Robust Skewness
      const Decimal skewDec = StatUtils<Decimal>::getBowleySkewness(v);
      const double skew = num::to_double(skewDec);
      
      // 2. Compute Moors' Excess Kurtosis (K_Moors - K_Normal) - Robust Excess Kurtosis
      const Decimal exkurtDec = StatUtils<Decimal>::getMoorsKurtosis(v);
      const double exkurt = num::to_double(exkurtDec);

      return { skew, exkurt };
    }

    // Fisher bias-corrected *sample* skewness and *excess* kurtosis.
    // Returns {skew, exkurt}. For n<4 or zero variance, returns {0,0}.
    static inline std::pair<double,double>
    computeSkewAndExcessKurtosisFisher(const std::vector<Decimal>& v)
    {
      const std::size_t n = v.size();
      if (n < 4)
	return {0.0, 0.0};

      // Use the fast, numerically-stable dispatcher you already have.
      auto [meanDec, varDec] = StatUtils<Decimal>::computeMeanAndVarianceFast(v);
      const double mu  = num::to_double(meanDec);
      double var       = num::to_double(varDec);

      if (var <= 0.0)
	return {0.0, 0.0};

      const double s   = std::sqrt(var);
      
      long double m3 = 0.0L, m4 = 0.0L;
      for (const auto& xi : v) {
	const long double z  = static_cast<long double>(num::to_double(xi) - mu);
	const long double z2 = z * z;
	m3 += z * z2;
	m4 += z2 * z2;
      }

      const long double nl = static_cast<long double>(n);
      // Fisher (bias-corrected) sample skewness g1
      const long double g1 = (nl / ((nl - 1.0L) * (nl - 2.0L))) * (m3 / std::pow(static_cast<long double>(s), 3));
      // Fisher (bias-corrected) *excess* kurtosis g2
      const long double g2 =
	( (nl * (nl + 1.0L)) / ((nl - 1.0L) * (nl - 2.0L) * (nl - 3.0L)) ) * (m4 / std::pow(static_cast<long double>(s), 4))
	- ( 3.0L * std::pow(nl - 1.0L, 2) ) / ( (nl - 2.0L) * (nl - 3.0L) );
      
      return { static_cast<double>(g1), static_cast<double>(g2) };
    }

    /**
     * @brief Generic moment-based skewness for a vector of numeric-like values.
     *
     * Template T may be `double` or a Decimal-like type that supports basic
     * arithmetic and comparison. Returns the sample skewness as type T.
     */
    template <typename T>
    static inline T computeSkewness(const std::vector<T>& data, T mean, T se)
    {
      const std::size_t n = data.size();
      if (n < 3) return T(0);
      if (!(se > T(0))) return T(0);

      T m3 = T(0);
      for (const auto& v : data)
      {
        const T d = v - mean;
        m3 += d * d * d;
      }

      m3 /= T(static_cast<double>(n));

      const T denom = se * se * se;
      if (!(denom > T(0))) return T(0);

      return m3 / denom;
    }

    /**
     * @brief Generic median for a vector of numeric-like values.
     *
     * Makes a local copy (so caller data is not mutated), sorts, and returns
     * the median as type T.
     */
    template <typename T>
    static inline T computeMedian(std::vector<T> data)
    {
      if (data.empty()) return T(0);
      std::sort(data.begin(), data.end());
      const std::size_t n = data.size();
      if (n % 2 == 0)
      {
        const std::size_t mid1 = n / 2 - 1;
        const std::size_t mid2 = n / 2;
        return (data[mid1] + data[mid2]) / T(2.0);
      }
      else
      {
        return data[n / 2];
      }
    }

    /**
     * @brief Median for a vector of numeric-like values that is already sorted.
     */
    template <typename T>
    static inline T computeMedianSorted(const std::vector<T>& sorted_data)
    {
      if (sorted_data.empty()) return T(0);
      const std::size_t n = sorted_data.size();
      if (n % 2 == 0)
      {
        const std::size_t mid1 = n / 2 - 1;
        const std::size_t mid2 = n / 2;
        return (sorted_data[mid1] + sorted_data[mid2]) / T(2.0);
      }
      else
      {
        return sorted_data[n / 2];
      }
    }

    // Pragmatic heavy-tail detector: |skew| > SKEW_T or exkurt > EXKURT_T.
    static inline bool
    hasHeavyTails(const std::vector<Decimal>& v,
		  double SKEW_T = 0.8,
		  double EXKURT_T = 2.0)
    {
      const auto [sk, ek] = computeSkewAndExcessKurtosis(v);
      return (std::fabs(sk) > SKEW_T) || (ek > EXKURT_T);
    }

    /**
     * @brief Computes the sample standard deviation of a vector of Decimal values.
     * @param data The vector of data points.
     * @param mean The pre-computed mean of the data.
     * @return The sample standard deviation.
     */
    static Decimal computeStdDev(const std::vector<Decimal>& data, const Decimal& mean)
    {
      const Decimal var = computeVariance(data, mean);
      const double  v   = num::to_double(var);
      return (v > 0.0) ? Decimal(std::sqrt(v)) : DecimalConstants<Decimal>::DecimalZero; 
    }

    /**
     * @brief Computes a quantile from a vector of values using linear interpolation.
     *
     * This method treats the dataset as a sample from a continuous distribution. It
     * calculates a fractional index based on the quantile `q`. If the index is an
     * integer, the value at that index is returned. If the index is fractional,
     * the function linearly interpolates between the values at the two surrounding
     * integer indices. This function operates on a copy of the input vector.
     *
     * @tparam Decimal The floating-point or custom decimal type of the data.
     * @param v A std::vector<Decimal> containing the data. The vector is passed
     * by value (copied) so the original vector is not modified.
     * @param q The desired quantile, which must be between 0.0 and 1.0 (inclusive).
     * Values outside this range will be clamped.
     * @return The computed quantile value as type Decimal. Returns Decimal(0) if
     * the input vector is empty.
     */

    static Decimal
    quantile(std::vector<Decimal> v, double q)
    {
      // --- Pre-conditions and Setup ---

      // If the vector is empty, there is no quantile to compute. Return a default value.
      if (v.empty())
	{
	  return Decimal(0);
	}

      // Clamp the quantile q to the valid range [0.0, 1.0] to prevent out-of-bounds access.
      q = std::min(std::max(q, 0.0), 1.0);

      // --- Index Calculation ---

      // Calculate the continuous, zero-based index for the quantile.
      // The formula q * (N-1) is a common definition for sample quantiles.
      // For a vector of size N, indices range from 0 to N-1.
      const double idx = q * (static_cast<double>(v.size()) - 1.0);

      // Find the integer indices that surround the continuous index `idx`.
      // `lo` is the index of the data point at or just below `idx`.
      // `hi` is the index of the data point at or just above `idx`.
      const auto lo = static_cast<std::size_t>(std::floor(idx));
      const auto hi = static_cast<std::size_t>(std::ceil(idx));

      // --- Value Extraction ---

      // Find the value at the lower-bound index `lo`.
      // std::nth_element is an efficient O(N) algorithm that rearranges the vector
      // such that the element at the n-th position is the one that *would be*
      // in that position in a fully sorted vector. All elements before it are
      // less than or equal to it. We don't need a full sort.
      std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(lo), v.end());
      const Decimal vlo = v[lo];

      // If `lo` and `hi` are the same, `idx` was an exact integer.
      // The quantile is simply the value at that index, so no interpolation is needed.
      if (hi == lo)
	{
	  return vlo;
	}

      // If interpolation is needed, find the value at the upper-bound index `hi`.
      // We call nth_element again. While this might seem inefficient, it's often
      // faster than a full sort, especially if `lo` and `hi` are close. The elements
      // are already partially sorted from the first call.
      std::nth_element(v.begin(), v.begin() + static_cast<std::ptrdiff_t>(hi), v.end());
      const Decimal vhi = v[hi];

      // --- Linear Interpolation ---

      // Calculate the interpolation weight `w`. This is the fractional part of `idx`,
      // representing how far `idx` is from `lo` on the way to `hi`.
      const Decimal w = Decimal(idx - std::floor(idx));

      // The final result is the lower value plus a fraction of the difference
      // between the high and low values.
      return vlo + (vhi - vlo) * w;
    }

    /**
     * @brief Hyndman–Fan type-7 quantile on pre-sorted data.
     *
     * @details
     * Implements the Hyndman–Fan type-7 quantile definition, which is the default
     * in many statistical packages including R, NumPy, and Excel. This is the most
     * commonly used quantile definition for continuous distributions.
     *
     * For a sorted sample x₍₁₎ ≤ ... ≤ x₍ₙ₎ and probability p ∈ [0,1]:
     * h = (n-1)×p + 1    (1-based position)
     * i = ⌊h⌋            (lower index)
     * γ = h - i          (interpolation fraction)
     *
     * The quantile is computed as:
     * Q₇(p) = (1-γ)×x₍ᵢ₎ + γ×x₍ᵢ₊₁₎
     *
     * Edge cases:
     * - p ≤ 0: returns minimum (first element)
     * - p ≥ 1: returns maximum (last element)
     * - Empty vector: throws std::invalid_argument
     *
     * Reference:
     * Hyndman, R.J. and Fan, Y. (1996). Sample quantiles in statistical packages.
     * American Statistician, 50(4), 361-365.
     *
     * @tparam T Numeric type (e.g., double, Decimal). Must support arithmetic operations.
     *
     * @param sorted Pre-sorted vector in ascending order. Must not be empty.
     * @param p Quantile probability in [0,1]. Values outside this range are clamped.
     *
     * @return The type-7 quantile at probability p.
     *
     * @throws std::invalid_argument if sorted is empty.
     *
     * @complexity O(1) time, O(1) space (requires data to already be sorted).
     *
     * @note This function assumes the input is already sorted. For unsorted data,
     * use quantileType7Unsorted() instead.
     */
    static Decimal quantileType7Sorted(const std::vector<Decimal>& sorted, double p)
    {
      // Validate input
      if (sorted.empty()) {
        throw std::invalid_argument("quantileType7Sorted: input vector must not be empty");
      }

      // Single-element vector: the only value is the quantile at every p.
      if (sorted.size() == 1) return sorted.front();

      // Handle edge cases at boundaries
      if (p <= 0.0) return sorted.front();
      if (p >= 1.0) return sorted.back();

      // Compute the continuous 1-based position using Hyndman-Fan type-7 formula
      const double n = static_cast<double>(sorted.size());
      const double h = (n - 1.0) * p + 1.0;  // h ∈ (1, n) for p ∈ (0, 1)

      // Convert to 0-based indices
      const std::size_t i = static_cast<std::size_t>(std::floor(h));  // i ∈ {1, ..., n-1}
      const double frac = h - static_cast<double>(i);                 // frac ∈ [0, 1)

      // For p ∈ (0, 1), we have i ∈ {1, ..., n-1}, so both i-1 and i are valid 0-based indices
      const Decimal x0 = sorted[i - 1];  // x₍ᵢ₎   (0-based: i-1)
      const Decimal x1 = sorted[i];      // x₍ᵢ₊₁₎ (0-based: i)

      // Linear interpolation: (1-γ)×x₀ + γ×x₁ = x₀ + γ×(x₁ - x₀)
      return x0 + (x1 - x0) * Decimal(frac);
    }

    /**
     * @brief Hyndman–Fan type-7 quantile on unsorted data.
     *
     * @details
     * Computes the Hyndman–Fan type-7 quantile (same definition as quantileType7Sorted)
     * but accepts unsorted input data. Uses std::nth_element for efficient O(n) partial
     * sorting to find the required elements.
     *
     * This function is suitable when:
     * - The input data is not sorted
     * - You need a single quantile (or a few quantiles)
     * - You don't want to modify the original vector
     *
     * For multiple quantiles on the same dataset, consider sorting once and using
     * quantileType7Sorted() repeatedly for better performance.
     *
     * @tparam T Numeric type (e.g., double, Decimal). Must support arithmetic operations.
     *
     * @param data Unsorted vector. The input is passed by const reference and copied
     * internally, so the original vector is not modified.
     * @param p Quantile probability in [0,1]. Values outside this range are clamped.
     *
     * @return The type-7 quantile at probability p.
     *
     * @throws std::invalid_argument if data is empty.
     *
     * @complexity O(n) average time, O(n) space (creates a copy of the input).
     *
     * @note For pre-sorted data, use quantileType7Sorted() for better performance.
     */
    static Decimal quantileType7Unsorted(const std::vector<Decimal>& data, double p)
    {
      // Validate input
      if (data.empty()) {
        throw std::invalid_argument("quantileType7Unsorted: input vector must not be empty");
      }

      // Single-element vector: the only value is the quantile at every p.
      if (data.size() == 1) return data.front();

      // Handle edge cases at boundaries
      if (p <= 0.0) return *std::min_element(data.begin(), data.end());
      if (p >= 1.0) return *std::max_element(data.begin(), data.end());

      // Compute the continuous 1-based position using Hyndman-Fan type-7 formula
      const double n = static_cast<double>(data.size());
      const double h = (n - 1.0) * p + 1.0;  // h ∈ (1, n) for p ∈ (0, 1)

      // Convert to 0-based indices
      std::size_t i1 = static_cast<std::size_t>(std::floor(h));  // i1 ∈ {1, ..., n-1}
      if (i1 < 1)              i1 = 1;          // Clamp to valid range
      if (i1 >= data.size())   i1 = data.size() - 1;

      const double frac = h - static_cast<double>(i1);

      // Use two nth_element passes to find the two values we need for interpolation
      // First pass: find x₍ᵢ₎ at position i1-1 (0-based)
      std::vector<Decimal> work0(data.begin(), data.end());
      std::nth_element(work0.begin(),
                       work0.begin() + static_cast<std::ptrdiff_t>(i1 - 1),
                       work0.end());
      const Decimal x0 = work0[i1 - 1];

      // Second pass: find x₍ᵢ₊₁₎ at position i1 (0-based)
      std::vector<Decimal> work1(data.begin(), data.end());
      std::nth_element(work1.begin(),
                       work1.begin() + static_cast<std::ptrdiff_t>(i1),
                       work1.end());
      const Decimal x1 = work1[i1];

      // Linear interpolation: x₀ + γ×(x₁ - x₀)
      return x0 + (x1 - x0) * Decimal(frac);
    }
    

  private:
    // =========================================================================
    // computeFactor — private helper: ratio of gains to |losses|.
    // =========================================================================
    static Decimal computeFactor(const Decimal& gains, const Decimal& losses,
                                  bool compressResult)
    {
      Decimal pf;
      if (losses == DecimalConstants<Decimal>::DecimalZero)
	pf = DecimalConstants<Decimal>::DecimalOneHundred;
      else
	pf = gains / num::abs(losses);

      if (compressResult)
	return Decimal(std::log(num::to_double(DecimalConstants<Decimal>::DecimalOne + pf)));
      else
	return pf;
    }

    // =========================================================================
    // Internal bootstrap helpers
    // =========================================================================
    template<typename RNG>
    static std::vector<Decimal> bootstrapWithRNG(const std::vector<Decimal>& input,
                                                   size_t sampleSize, RNG& rng)
    {
      if (input.empty())
	throw std::invalid_argument("bootstrapWithRNG: input vector must not be empty");
      if (sampleSize == 0)
	sampleSize = input.size();

      std::vector<Decimal> result;
      result.reserve(sampleSize);
      for (size_t i = 0; i < sampleSize; ++i)
	result.push_back(input[rng.uniform(size_t(0), input.size() - 1)]);
      return result;
    }

    template<typename RNG>
    static std::tuple<Decimal, Decimal> getBootstrappedTupleStatistic(
	const std::vector<Decimal>& barReturns,
	std::function<std::tuple<Decimal, Decimal>(const std::vector<Decimal>&)> statisticFunc,
	size_t numBootstraps,
	RNG& rng)
    {
      if (barReturns.size() < 5)
	return std::make_tuple(DecimalConstants<Decimal>::DecimalZero,
			       DecimalConstants<Decimal>::DecimalZero);

      std::vector<Decimal> stat1_values, stat2_values;
      stat1_values.reserve(numBootstraps);
      stat2_values.reserve(numBootstraps);

      for (size_t i = 0; i < numBootstraps; ++i)
	{
	  auto sample = bootstrapWithRNG(barReturns, 0, rng);
	  auto [stat1, stat2] = statisticFunc(sample);
	  stat1_values.push_back(stat1);
	  stat2_values.push_back(stat2);
	}
      return std::make_tuple(mkc_timeseries::MedianOfVec(stat1_values),
			     mkc_timeseries::MedianOfVec(stat2_values));
    }

    // =========================================================================
    // computeLogPF_FromSums — core of the SymmetricLogPF algorithm.
    //
    // 5-param overload: legacy path (LegacyNumerPolicy + LegacyDenomPolicy).
    //   Passes std::nullopt for loss_count / N; denom policy treats -1 as "no
    //   count info" and does not apply count-fading.
    //
    // 7-param overload: count-fading path (SmallSampleDenomPolicy).
    //   Passes actual loss_count and N for the adaptive prior.
    //
    // NOTE: ruin_eps is NOT used inside the Impl — ruin handling is upstream.
    // =========================================================================
    static Decimal computeLogPF_FromSums(Decimal sum_log_wins,
					 Decimal sum_loss_mag,
					 double  ruin_eps,
					 double  denom_floor,
					 double  prior_strength)
    {
      return computeProfitFactor_FromSums_Impl<LegacyNumerPolicy,
					       LegacyDenomPolicy,
					       ResultLogPFPolicy>(
        sum_log_wins, sum_loss_mag,
        ruin_eps, denom_floor, prior_strength,
        std::nullopt, std::nullopt);
    }

    static Decimal computeLogPF_FromSums(Decimal sum_log_wins,
					 Decimal sum_loss_mag,
					 int     loss_count,
					 int     N,
					 double  ruin_eps,
					 double  denom_floor,
					 double  prior_strength)
    {
      return computeProfitFactor_FromSums_Impl<SmallSampleNumerPolicy,
					       SmallSampleDenomPolicy,
					       ResultLogPFPolicy>(
        sum_log_wins, sum_loss_mag,
        ruin_eps, denom_floor, prior_strength,
        std::optional<int>(loss_count),
        std::optional<int>(N));
    }

    // =========================================================================
    // computeProfitFactor_FromSums_MedianImpl
    //
    // Core of the Robust algorithm.  Calls MedianPriorDenomPolicy::computePrior
    // for the denominator prior, then applies NumerPolicyT and ResultPolicyT.
    //
    // ruin_eps IS used here — it determines the no-loss fallback magnitude in
    // MedianPriorDenomPolicy::computePrior.
    // =========================================================================
    template<class NumerPolicyT, class ResultPolicyT, class LossMagContainer>
    static Decimal computeProfitFactor_FromSums_MedianImpl(
					     Decimal sum_log_wins,
					     Decimal sum_log_losses,
					     const LossMagContainer& loss_mags,
					     double  ruin_eps,
					     double  denom_floor,
					     double  prior_strength,
					     double  default_loss_magnitude)
    {
      const Decimal d_floor = Decimal(denom_floor);

      const Decimal prior = MedianPriorDenomPolicy::computePrior(
        loss_mags, ruin_eps, denom_floor, prior_strength, default_loss_magnitude);

      Decimal denom = num::abs(sum_log_losses) + prior;
      if (denom < d_floor) denom = d_floor;

      return ResultPolicyT::finalizeFromRatio(
        NumerPolicyT::computeNumer(sum_log_wins, d_floor), denom);
    }

    // =========================================================================
    // computeRobustPF_FromSums — dispatcher for the Robust family.
    //
    // Selects ResultLog1pPFPolicy or ResultRawPFPolicy based on compressResult,
    // then delegates to computeProfitFactor_FromSums_MedianImpl.
    //
    // Called by: computeLogProfitFactorRobust (public static method)
    //            RobustPFStat::operator()
    // =========================================================================
    template<typename LossMagContainer>
    static Decimal computeRobustPF_FromSums(
					    Decimal sum_log_wins,
					    Decimal sum_log_losses,
					    const LossMagContainer& loss_magnitudes,
					    bool    compressResult,
					    double  ruin_eps,
					    double  denom_floor,
					    double  prior_strength,
					    double  default_loss_magnitude)
    {
      if (compressResult)
        return computeProfitFactor_FromSums_MedianImpl<
                 NumeratorStrictPolicy, ResultLog1pPFPolicy>(
          sum_log_wins, sum_log_losses, loss_magnitudes,
          ruin_eps, denom_floor, prior_strength, default_loss_magnitude);
      else
        return computeProfitFactor_FromSums_MedianImpl<
                 NumeratorStrictPolicy, ResultRawPFPolicy>(
          sum_log_wins, sum_log_losses, loss_magnitudes,
          ruin_eps, denom_floor, prior_strength, default_loss_magnitude);
    }

    // =========================================================================
    // computeProfitFactor_FromSums_Impl — core of the SymmetricLogPF algorithm.
    //
    // All three aspects (numerator, denominator, result mapping) are policy
    // template parameters.
    //
    // loss_count / N are std::optional:
    //   std::nullopt → converted to -1; denom policies degrade gracefully
    //   integer      → actual count; enables SmoothAdditiveWinCountFading
    //
    // ruin_eps is intentionally (void)d — ruin handling is upstream.
    // =========================================================================
    template <class NumeratorPolicyT, class DenomPolicyT, class ResultPolicyT>
    static Decimal computeProfitFactor_FromSums_Impl(Decimal            sum_log_wins,
						     Decimal            sum_loss_mag,
						     double             ruin_eps,
						     double             denom_floor,
						     double             prior_strength,
						     std::optional<int> loss_count,
						     std::optional<int> N)
    {
      using DC      = DecimalConstants<Decimal>;
      using xdouble = long double;

      (void)ruin_eps;  // handled upstream in makeLogGrowthSeries / accumulation policies

      if (sum_log_wins == DC::DecimalZero && sum_loss_mag == DC::DecimalZero)
	return DC::DecimalZero;

      if (denom_floor <= 0.0)
	denom_floor = StatUtils::DefaultDenomFloor;

      const Decimal floor_d(static_cast<xdouble>(denom_floor));
      const int lc = loss_count.value_or(-1);
      const int nn = N.value_or(-1);

      const Decimal denom =
	DenomPolicyT::computeDenom(sum_log_wins, sum_loss_mag, floor_d,
				   prior_strength, lc, nn);
      const Decimal numer =
	NumeratorPolicyT::computeNumer(sum_log_wins, floor_d);

      return ResultPolicyT::finalizeFromRatio(numer, denom);
    }
  };
}
