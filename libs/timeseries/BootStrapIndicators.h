// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
//
// New Bootstrapped Stop/Target functions

#ifndef __BOOTSTRAPPED_INDICATORS_H
#define __BOOTSTRAPPED_INDICATORS_H

#include <functional>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <algorithm>
#include <utility>
#include <vector>

#include "TimeSeriesIndicators.h"
#include "BiasCorrectedBootstrap.h"
#include "RngUtils.h"
#include "StatUtils.h"

namespace mkc_timeseries
{
  /**
   * @brief Which interval method produced a pair of width bounds.
   *
   * BCa is the normal path. Percentile is used when the BCa result fails
   * BCaBootStrap::isReliable() (unreliable acceleration, |z0| or |a| beyond the
   * hard limits, or an unstable / non-monotone BCa transform).
   */
  enum class WidthBoundMethod
  {
    BCa,
    Percentile
  };

  inline const char* toString(WidthBoundMethod m)
  {
    return (m == WidthBoundMethod::BCa) ? "BCa" : "Percentile";
  }

  // Internal namespace for helper functions
  namespace detail
  {
    /**
     * @brief The four bounds from bootstrapping, plus provenance.
     *
     * All widths are in PERCENT units, matching RocSeries(): 1.08 means 1.08%.
     */
    template <class Decimal>
    struct BootstrappedWidthBounds
    {
      Decimal upside_lower_bound;
      Decimal upside_upper_bound;
      Decimal downside_lower_bound;
      Decimal downside_upper_bound;

      WidthBoundMethod upside_method   = WidthBoundMethod::BCa;
      WidthBoundMethod downside_method = WidthBoundMethod::BCa;

      std::size_t   block_length = 0;  // stationary bootstrap mean block length used
      std::uint64_t master_seed  = 0;  // CRN master seed actually used
    };

    // CRN stage tags for palsetup's two bootstrap streams. ASCII-packed so they
    // cannot collide with the small integer BootstrapStages constants.
    constexpr std::uint64_t kTagUpsideWidth   = 0x50414C5355505744ull; // "PALSUPWD"
    constexpr std::uint64_t kTagDownsideWidth = 0x50414C53444E5744ull; // "PALSDNWD"

    /**
     * @brief Deterministic 64-bit hash of a numeric series (bit patterns of the
     *        double values folded with splitmix64).
     *
     * Used as the default CRN master seed so that the same input data always
     * produces the same stop/target widths, while different markets or date
     * ranges automatically receive independent random streams.
     */
    template <class Decimal>
    std::uint64_t hashSeries(const std::vector<Decimal>& v)
    {
      std::uint64_t h = 0;
      for (const auto& x : v)
        {
          const double d = num::to_double(x);
          std::uint64_t bits;
          std::memcpy(&bits, &d, sizeof bits);
          h = rng_utils::splitmix64(h ^ bits);
        }
      return h;
    }

    /**
     * @brief Plain percentile bounds from a computed bootstrap distribution.
     *
     * Uses the same order-statistic convention as BCaBootStrap
     * (Efron & Tibshirani 1993, eq. 14.15) so that the fallback differs from
     * BCa only in the absence of the bias/acceleration adjustment.
     */
    template <class BCa, class Decimal>
    std::pair<Decimal, Decimal> percentileBounds(const BCa& bca, double confidenceLevel)
    {
      std::vector<Decimal> v = bca.getBootstrapStatistics(); // copy: nth_element mutates
      const unsigned int B   = bca.getNumResamples();
      const double alpha     = (1.0 - confidenceLevel) / 2.0;

      const int li = BCa::unbiasedIndex(alpha, B);
      const int ui = BCa::unbiasedIndex(1.0 - alpha, B);

      std::nth_element(v.begin(), v.begin() + li, v.end());
      const Decimal lo = v[li];
      std::nth_element(v.begin(), v.begin() + ui, v.end());
      const Decimal hi = v[ui];

      return {lo, hi};
    }

    /**
     * @brief Internal helper: bootstraps the upside and downside width statistics.
     *
     * This is the statistical engine behind ComputeBootStrappedLongStopAndTarget()
     * and ComputeBootStrappedShortStopAndTarget().
     *
     * ---------------------------------------------------------------------------
     * WHAT THIS FUNCTION DOES
     * ---------------------------------------------------------------------------
     *
     * 1. Validates data: requires at least kMinBootstrapSize (30) observations.
     *
     * 2. Defines the width statistics (on the percent-ROC series):
     *      Upside Width   = q90 - q50   (floored at zero)
     *      Downside Width = q50 - q10   (floored at zero)
     *    Quantiles use LinearInterpolationQuantile(). q10/q50/q90 are used rather
     *    than more extreme quantiles for finite-sample stability.
     *
     * 3. Chooses a stationary bootstrap mean block length L:
     *      - n >= 100: smooth tapered ACF dependence-mass estimator on raw and
     *        absolute log returns, L = max(L_raw, L_abs), clamped to
     *        [kMinBlockL, kMaxBlockL] (see StatUtils::suggestStationaryBlockLength)
     *      - n < 100:  L = clamp(floor(cbrt(n)), kMinBlockL, kMaxBlockL)
     *        (StatUtils::computeSmallSampleBlockLength, called inside
     *        suggestStationaryBlockLength)
     *      - In both cases L is then raised to at least minBlockLength. Callers pass
     *        the ROC period here: when period > 1 consecutive ROC values overlap,
     *        and blocks shorter than the overlap would break that structure.
     *
     * 4. Runs two BCa bootstraps (10,000 resamples, 90% two-sided), one per width,
     *    using StationaryBlockResampler and its circular non-overlapping
     *    delete-block jackknife for the acceleration estimate.
     *
     * 5. Checks each BCa result with BCaBootStrap::isReliable(). If it fails, the
     *    plain percentile interval from the same bootstrap distribution is used
     *    instead, and the method is recorded in the result.
     *
     * ---------------------------------------------------------------------------
     * REPRODUCIBILITY
     * ---------------------------------------------------------------------------
     *
     * Resampling uses the BCa Provider path with rng_utils::CRNEngineProvider, so
     * every replicate's engine is a pure function of (CRN key, replicate index).
     * Results are therefore bit-identical across runs AND independent of the
     * executor / thread scheduling.
     *
     * CRN key hierarchy:
     *   masterSeed -> { L } -> { kTagUpsideWidth | kTagDownsideWidth } -> replicate
     *
     * masterSeed defaults to hashSeries(rocVec): the same input data always gives
     * the same widths. Pass an explicit seed to override (e.g. to keep results
     * fixed across minor data revisions).
     *
     * ---------------------------------------------------------------------------
     * UNITS
     * ---------------------------------------------------------------------------
     *
     * All bounds are in PERCENT units, matching RocSeries(): 1.08 means 1.08%.
     *
     * ---------------------------------------------------------------------------
     * FAILURE
     * ---------------------------------------------------------------------------
     *
     * Returns std::nullopt if there are fewer than kMinBootstrapSize observations or
     * if bootstrap construction / evaluation throws. The reason is written to diag
     * when provided. No sentinel values are returned.
     *
     * @param rocVec          Percent rate-of-change values (from RocSeries()).
     * @param minBlockLength  Lower bound on the block length (pass the ROC period).
     * @param seed            Optional CRN master seed; defaults to hashSeries(rocVec).
     * @param diag            Optional stream for diagnostics; nullptr = silent.
     */
    template <class Decimal>
    std::optional<BootstrappedWidthBounds<Decimal>>
    ComputeBootstrappedWidths(const std::vector<Decimal>& rocVec,
                              std::size_t minBlockLength = 1,
                              const std::optional<std::uint64_t>& seed = std::nullopt,
                              std::ostream* diag = nullptr)
    {
      // -----------------------------------------------------------------------
      // Configuration
      // -----------------------------------------------------------------------
      constexpr std::size_t   kMinBootstrapSize = 30;
      constexpr unsigned int  kNumResamples     = 10000;
      constexpr double        kConfidenceLevel  = 0.90;
      constexpr std::size_t   kMaxACFLag        = 20;
      constexpr unsigned int  kMinBlockL        = 2;
      constexpr unsigned int  kMaxBlockL        = 12;

      const std::size_t n = rocVec.size();

      if (n < kMinBootstrapSize)
        {
          if (diag)
            *diag << "[BootStrapIndicators] Insufficient data: n=" << n
                  << " < " << kMinBootstrapSize << "\n";
          return std::nullopt;
        }

      // -----------------------------------------------------------------------
      // Width statistics
      // -----------------------------------------------------------------------
      using StatFn = std::function<Decimal(const std::vector<Decimal>&)>;

      // Upside width = q90 - q50 (LONG target / SHORT stop)
      StatFn calc_upside_width = [](const std::vector<Decimal>& v) -> Decimal
      {
        if (v.size() < 2)
          return DecimalConstants<Decimal>::DecimalZero;

        const Decimal median = LinearInterpolationQuantile(v, 0.50);
        const Decimal q90    = LinearInterpolationQuantile(v, 0.90);
        const Decimal width  = q90 - median;

        return (width < DecimalConstants<Decimal>::DecimalZero)
               ? DecimalConstants<Decimal>::DecimalZero
               : width;
      };

      // Downside width = q50 - q10 (LONG stop / SHORT target)
      StatFn calc_downside_width = [](const std::vector<Decimal>& v) -> Decimal
      {
        if (v.size() < 2)
          return DecimalConstants<Decimal>::DecimalZero;

        const Decimal median = LinearInterpolationQuantile(v, 0.50);
        const Decimal q10    = LinearInterpolationQuantile(v, 0.10);
        const Decimal width  = median - q10;

        return (width < DecimalConstants<Decimal>::DecimalZero)
               ? DecimalConstants<Decimal>::DecimalZero
               : width;
      };

      // -----------------------------------------------------------------------
      // Block length selection
      // -----------------------------------------------------------------------
      // StatUtils::suggestStationaryBlockLength is the single source of truth:
      // it uses the ACF dependence-mass estimator for n >= 100 and its own
      // floor(cbrt(n)) small-sample rule (clamped to [minL, maxL]) for n < 100.
      // It accepts debugOs == nullptr and prints ACF detail only when non-null.
      std::size_t L = kMinBlockL;

      if (diag)
        *diag << "[BootStrapIndicators] Block length calculation for n=" << n
              << (n >= 100 ? " (ACF dependence-mass estimator)"
                           : " (floor(cbrt(n)) small-sample rule)")
              << ":\n";

      try
        {
          // percent ROC -> decimal returns (suggestStationaryBlockLength expects
          // decimal fractions and applies log(1 + r) internally).
          std::vector<Decimal> decimalReturns;
          decimalReturns.reserve(n);

          const Decimal hundred = DecimalConstants<Decimal>::createDecimal("100.0");
          for (const auto& roc_pct : rocVec)
            decimalReturns.push_back(roc_pct / hundred);

          L = StatUtils<Decimal>::suggestStationaryBlockLength(decimalReturns,
                                                               kMaxACFLag,
                                                               kMinBlockL,
                                                               kMaxBlockL,
                                                               diag);
          if (diag)
            *diag << "  Suggested block length: L=" << L << "\n";
        }
      catch (const std::exception& e)
        {
          L = StatUtils<Decimal>::computeSmallSampleBlockLength(n, kMinBlockL, kMaxBlockL);
          if (diag)
            *diag << "  Block length estimation failed (" << e.what() << "); "
                  << "fallback to floor(cbrt(n)) rule: L=" << L << "\n";
        }

      if (L < minBlockLength)
        {
          if (diag)
            *diag << "  Raising L from " << L << " to " << minBlockLength
                  << " (overlapping ROC windows: L must be >= period)\n";
          L = minBlockLength;
        }

      if (diag)
        *diag << "  Final block length used: L=" << L << "\n";

      // -----------------------------------------------------------------------
      // Deterministic CRN providers
      // -----------------------------------------------------------------------
      using Rng      = randutils::mt19937_rng;
      using Provider = rng_utils::CRNEngineProvider<Rng>;

      const std::uint64_t masterSeed = seed.value_or(hashSeries(rocVec));
      const rng_utils::CRNKey baseKey(masterSeed, { static_cast<std::uint64_t>(L) });

      const Provider upProvider(baseKey.with_tag(kTagUpsideWidth));
      const Provider downProvider(baseKey.with_tag(kTagDownsideWidth));

      if (diag)
        *diag << "  CRN master seed: 0x" << std::hex << masterSeed << std::dec
              << (seed ? " (explicit)" : " (hash of input series)") << "\n";

      // -----------------------------------------------------------------------
      // Bootstrap
      // -----------------------------------------------------------------------
      StationaryBlockResampler<Decimal, Rng> blockSampler(L);

      using ThreadPool = concurrency::ThreadPoolExecutor<0>;
      auto sharedExecutor = std::make_shared<ThreadPool>();

      using ParallelBCa = BCaBootStrap<
          Decimal,
          StationaryBlockResampler<Decimal, Rng>,
          Rng,
          Provider,
          Decimal,
          ThreadPool>;

      try
        {
          ParallelBCa bca_up(rocVec,
                             kNumResamples,
                             kConfidenceLevel,
                             calc_upside_width,
                             blockSampler,
                             upProvider,
                             palvalidator::analysis::IntervalType::TWO_SIDED,
                             sharedExecutor);

          ParallelBCa bca_down(rocVec,
                               kNumResamples,
                               kConfidenceLevel,
                               calc_downside_width,
                               blockSampler,
                               downProvider,
                               palvalidator::analysis::IntervalType::TWO_SIDED,
                               sharedExecutor);

          // Select BCa or percentile bounds for one bootstrap, with diagnostics.
          const auto selectBounds =
            [&](const ParallelBCa& bca, const char* name)
              -> std::pair<std::pair<Decimal, Decimal>, WidthBoundMethod>
          {
            const bool reliable = bca.isReliable();

            if (diag)
              {
                const auto ar = bca.getAccelerationReliability();
                const auto ts = bca.getBcaTransformStability();
                *diag << "  " << name
                      << ": theta=" << num::to_double(bca.getStatistic())
                      << " z0=" << bca.getZ0()
                      << " a=" << num::to_double(bca.getAcceleration())
                      << " accelReliable=" << ar.isReliable()
                      << " transformStable=" << ts.isStable()
                      << " monotone=" << ts.isMonotone()
                      << " -> " << (reliable ? "BCa" : "Percentile (fallback)")
                      << "\n";
              }

            if (reliable)
              return { { bca.getLowerBound(), bca.getUpperBound() },
                       WidthBoundMethod::BCa };

            return { percentileBounds<ParallelBCa, Decimal>(bca, kConfidenceLevel),
                     WidthBoundMethod::Percentile };
          };

          const auto up   = selectBounds(bca_up,   "Upside width");
          const auto down = selectBounds(bca_down, "Downside width");

          BootstrappedWidthBounds<Decimal> result;
          result.upside_lower_bound   = up.first.first;
          result.upside_upper_bound   = up.first.second;
          result.downside_lower_bound = down.first.first;
          result.downside_upper_bound = down.first.second;
          result.upside_method        = up.second;
          result.downside_method      = down.second;
          result.block_length         = L;
          result.master_seed          = masterSeed;

          return result;
        }
      catch (const std::exception& e)
        {
          if (diag)
            *diag << "[BootStrapIndicators] Bootstrap failed: " << e.what() << "\n";
          return std::nullopt;
        }
    }

    /**
     * @brief Shared front end for the LONG / SHORT public functions:
     *        ROC series construction plus the bootstrap call.
     *
     * @throws std::domain_error  if the input or ROC series is too small.
     * @throws std::runtime_error if the bootstrap cannot produce bounds.
     */
    template <class Decimal>
    BootstrappedWidthBounds<Decimal>
    computeWidthsForSeries(const OHLCTimeSeries<Decimal>& series,
                           uint32_t period,
                           const std::optional<std::uint64_t>& seed,
                           std::ostream* diag,
                           const char* caller)
    {
      if (series.getNumEntries() < 3)
        throw std::domain_error(std::string(caller) + ": input series too small");

      if (period == 0)
        throw std::domain_error(std::string(caller) + ": period must be >= 1");

      if (period > 1 && diag)
        *diag << "[BootStrapIndicators] " << caller << ": period=" << period
              << " > 1, ROC windows overlap; block length will be at least "
              << period << "\n";

      auto rocSeries = RocSeries(series.CloseTimeSeries(), period);
      auto rocVec    = rocSeries.getTimeSeriesAsVector();
      if (rocVec.size() < 3)
        throw std::domain_error(std::string(caller) + ": ROC series too small");

      auto bounds = ComputeBootstrappedWidths<Decimal>(rocVec,
                                                       static_cast<std::size_t>(period),
                                                       seed,
                                                       diag);
      if (!bounds)
        throw std::runtime_error(std::string(caller)
                                 + ": bootstrap could not produce width bounds "
                                   "(insufficient data or bootstrap failure)");
      return *bounds;
    }
  } // namespace detail

  /**
   * @brief A bootstrapped profit-target and stop width, with the bootstrap settings actually used
   *        (for recording a run, e.g. palsetup's settings file).
   */
  template <typename Decimal>
  struct BootStrappedStopAndTarget
  {
    Decimal profitWidth;
    Decimal stopWidth;
    std::size_t   blockLength = 0;   // stationary bootstrap mean block length used
    std::uint64_t masterSeed  = 0;   // CRN master seed used
  };

  /// As ComputeBootStrappedLongStopAndTarget(), also returning the block length and seed used.
  template <typename Decimal>
  BootStrappedStopAndTarget<Decimal>
  ComputeBootStrappedLongStopAndTargetDetailed(const OHLCTimeSeries<Decimal>& series,
                                               uint32_t period,
                                               const std::optional<std::uint64_t>& seed = std::nullopt,
                                               std::ostream* diag = nullptr)
  {
    const auto bounds = detail::computeWidthsForSeries(series, period, seed, diag,
                                                       "ComputeBootStrappedLongStopAndTarget");

    const Decimal profitWidth = bounds.upside_lower_bound;
    const Decimal stopWidth   = bounds.downside_upper_bound;

    if (!(profitWidth > DecimalConstants<Decimal>::DecimalZero)
        || !(stopWidth > DecimalConstants<Decimal>::DecimalZero))
      throw std::runtime_error("ComputeBootStrappedLongStopAndTarget: "
                               "non-positive width (degenerate return distribution)");

    return {profitWidth, stopWidth, bounds.block_length, bounds.master_seed};
  }

  /// As ComputeBootStrappedShortStopAndTarget(), also returning the block length and seed used.
  template <typename Decimal>
  BootStrappedStopAndTarget<Decimal>
  ComputeBootStrappedShortStopAndTargetDetailed(const OHLCTimeSeries<Decimal>& series,
                                                uint32_t period,
                                                const std::optional<std::uint64_t>& seed = std::nullopt,
                                                std::ostream* diag = nullptr)
  {
    const auto bounds = detail::computeWidthsForSeries(series, period, seed, diag,
                                                       "ComputeBootStrappedShortStopAndTarget");

    const Decimal profitWidth = bounds.downside_lower_bound;
    const Decimal stopWidth   = bounds.upside_upper_bound;

    if (!(profitWidth > DecimalConstants<Decimal>::DecimalZero)
        || !(stopWidth > DecimalConstants<Decimal>::DecimalZero))
      throw std::runtime_error("ComputeBootStrappedShortStopAndTarget: "
                               "non-positive width (degenerate return distribution)");

    return {profitWidth, stopWidth, bounds.block_length, bounds.master_seed};
  }

  /**
   * @brief Computes LONG-side profit target and stop widths using a BCa
   *        stationary block bootstrap of ROC width statistics.
   *
   * Method:
   *   1. ROC(t) = ((Close(t) / Close(t - period)) - 1) * 100   (percent)
   *   2. Upside Width = q90 - q50, Downside Width = q50 - q10
   *   3. 90% two-sided BCa intervals for each width (stationary block bootstrap,
   *      block jackknife acceleration); percentile interval if BCa is unreliable.
   *
   * Conservative LONG assignment:
   *   - Profit target width = LOWER bound of the upside width
   *   - Stop width          = UPPER bound of the downside width
   *
   * UNITS: both values are in PERCENT, matching RocSeries(): 1.08 means 1.08%.
   * They can be passed directly to PAL as percentage target and stop.
   *
   * REPRODUCIBILITY: deterministic. By default the random streams are seeded from
   * a hash of the ROC series, so identical input data gives identical results
   * regardless of thread count. Pass `seed` to fix the streams explicitly.
   *
   * @param series  OHLC time series (typically the in-sample data).
   * @param period  ROC lookback. For period > 1 the ROC windows overlap and the
   *                bootstrap block length is raised to at least `period`.
   * @param seed    Optional CRN master seed.
   * @param diag    Optional diagnostics stream (block length, seed, z0, a,
   *                reliability, BCa vs percentile). nullptr = silent.
   *
   * @return {profit target width, stop width}, both in percent.
   *
   * @throws std::domain_error  if the input or ROC series is too small, or period == 0.
   * @throws std::runtime_error if the bootstrap cannot produce bounds
   *                            (e.g. fewer than 30 ROC observations).
   */
  template <typename Decimal>
  std::pair<Decimal, Decimal>
  ComputeBootStrappedLongStopAndTarget(const OHLCTimeSeries<Decimal>& series,
                                       uint32_t period,
                                       const std::optional<std::uint64_t>& seed = std::nullopt,
                                       std::ostream* diag = nullptr)
  {
    const auto r = ComputeBootStrappedLongStopAndTargetDetailed(series, period, seed, diag);
    return {r.profitWidth, r.stopWidth};
  }

  /**
   * @brief Computes SHORT-side profit target and stop widths using a BCa
   *        stationary block bootstrap of ROC width statistics.
   *
   * Same engine as ComputeBootStrappedLongStopAndTarget(); for SHORT trades
   * profit comes from downside movement and risk from upside movement.
   *
   * Conservative SHORT assignment:
   *   - Profit target width = LOWER bound of the downside width
   *   - Stop width          = UPPER bound of the upside width
   *
   * UNITS: both values are in PERCENT, matching RocSeries(): 1.20 means 1.20%.
   *
   * REPRODUCIBILITY, parameters, and exceptions: as for
   * ComputeBootStrappedLongStopAndTarget(). Note that the LONG and SHORT functions
   * run the same two bootstraps with the same seed, so calling both on the same
   * series gives mutually consistent bounds.
   *
   * @return {profit target width, stop width}, both in percent.
   */
  template <typename Decimal>
  std::pair<Decimal, Decimal>
  ComputeBootStrappedShortStopAndTarget(const OHLCTimeSeries<Decimal>& series,
                                        uint32_t period,
                                        const std::optional<std::uint64_t>& seed = std::nullopt,
                                        std::ostream* diag = nullptr)
  {
    const auto r = ComputeBootStrappedShortStopAndTargetDetailed(series, period, seed, diag);
    return {r.profitWidth, r.stopWidth};
  }

} // namespace mkc_timeseries

#endif // __BOOTSTRAPPED_INDICATORS_H
