// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file ValidationBootstrap.h
 *
 * @brief Runs BCa bootstrap inference on a paired daily metastrategy
 *        return series and produces a structured result containing the
 *        primary geometric-mean-difference interval, supplementary
 *        statistics, and the L-sensitivity scan.
 *
 * Per the design document Section 6, the bootstrap operates on the paired
 * series produced by the validation orchestrator. The primary statistic
 * is the geometric mean difference; supplementary statistics are profit
 * factor ratio (mark-to-market) and arithmetic mean difference. Block
 * length is auto-selected by StatUtils::suggestStationaryBlockLength on
 * the baseline series with maxL=30, with a sensitivity scan at L/2
 * and 2L.
 */

#ifndef __VALIDATION_BOOTSTRAP_H
#define __VALIDATION_BOOTSTRAP_H 1

#include <cstdint>
#include <functional>
#include <ostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "PairedDailyReturn.h"
#include "number.h"

namespace palholdinganalysis
{

/**
 * @class BCaInterval
 * @brief One BCa confidence interval result: point estimate, lower and
 *        upper bounds, plus stability diagnostics.
 *
 * The "isOneSidedUpper" flag distinguishes the directional one-sided
 * interval (where lower is set to negative infinity by BCa, but reported
 * here as the BCa-computed interior bound) from a two-sided interval.
 */
class BCaInterval
{
public:
  BCaInterval(const Decimal& pointEstimate,
              const Decimal& lowerBound,
              const Decimal& upperBound,
              double         z0,
              const Decimal& acceleration,
              bool           transformIsStable,
              bool           transformIsMonotone)
    : mPointEstimate(pointEstimate),
      mLowerBound(lowerBound),
      mUpperBound(upperBound),
      mZ0(z0),
      mAcceleration(acceleration),
      mTransformIsStable(transformIsStable),
      mTransformIsMonotone(transformIsMonotone)
  {}

  BCaInterval(const BCaInterval&)            = default;
  BCaInterval& operator=(const BCaInterval&) = default;
  BCaInterval(BCaInterval&&)                 = default;
  BCaInterval& operator=(BCaInterval&&)      = default;

  const Decimal& getPointEstimate()    const { return mPointEstimate; }
  const Decimal& getLowerBound()       const { return mLowerBound; }
  const Decimal& getUpperBound()       const { return mUpperBound; }
  double         getZ0()               const { return mZ0; }
  const Decimal& getAcceleration()     const { return mAcceleration; }
  bool           getTransformStable()  const { return mTransformIsStable; }
  bool           getTransformMonotone() const { return mTransformIsMonotone; }

private:
  Decimal mPointEstimate;
  Decimal mLowerBound;
  Decimal mUpperBound;
  double  mZ0;
  Decimal mAcceleration;
  bool    mTransformIsStable;
  bool    mTransformIsMonotone;
};

/**
 * @class ValidationBootstrapResult
 * @brief All bootstrap output for one direction.
 *
 * Holds:
 *   - The primary geomean-diff interval at L_auto
 *   - L-sensitivity scan: same statistic at L/2 and 2L
 *   - Profit factor ratio cross-check at L_auto
 *   - Arithmetic mean difference cross-check at L_auto
 *   - The block lengths actually used (L_auto, L_auto/2, 2*L_auto)
 *   - Annualized point estimate (compound-growth differential * 252)
 *
 * Friend access for ValidationBootstrap to populate; immutable from
 * the public surface.
 */
class ValidationBootstrapResult
{
public:
  ValidationBootstrapResult() = default;

  ValidationBootstrapResult(const ValidationBootstrapResult&)            = default;
  ValidationBootstrapResult& operator=(const ValidationBootstrapResult&) = default;
  ValidationBootstrapResult(ValidationBootstrapResult&&)                 = default;
  ValidationBootstrapResult& operator=(ValidationBootstrapResult&&)      = default;

  /// Was a bootstrap actually run? False if the paired series was too small.
  bool wasRun() const { return mWasRun; }

  unsigned int getBlockLengthAuto() const { return mBlockLengthAuto; }
  unsigned int getBlockLengthHalf() const { return mBlockLengthHalf; }
  unsigned int getBlockLengthDouble() const { return mBlockLengthDouble; }

  const BCaInterval& getPrimaryAtAuto()    const { return mPrimaryAtAuto; }
  const BCaInterval& getPrimaryAtHalf()    const { return mPrimaryAtHalf; }
  const BCaInterval& getPrimaryAtDouble()  const { return mPrimaryAtDouble; }
  const BCaInterval& getProfitFactorRatio() const { return mProfitFactorRatio; }
  const BCaInterval& getArithmeticMean()    const { return mArithmeticMean; }

  /// Annualized compound-growth differential = primary point estimate * 252.
  const Decimal& getAnnualizedDifferential() const { return mAnnualizedDifferential; }

private:
  friend class ValidationBootstrap;

  bool          mWasRun = false;
  unsigned int  mBlockLengthAuto   = 0;
  unsigned int  mBlockLengthHalf   = 0;
  unsigned int  mBlockLengthDouble = 0;

  // Default-constructed BCaInterval not allowed (no default ctor).
  // We initialize lazily inside ValidationBootstrap.
  BCaInterval   mPrimaryAtAuto    {Decimal{}, Decimal{}, Decimal{}, 0.0, Decimal{}, true, true};
  BCaInterval   mPrimaryAtHalf    {Decimal{}, Decimal{}, Decimal{}, 0.0, Decimal{}, true, true};
  BCaInterval   mPrimaryAtDouble  {Decimal{}, Decimal{}, Decimal{}, 0.0, Decimal{}, true, true};
  BCaInterval   mProfitFactorRatio{Decimal{}, Decimal{}, Decimal{}, 0.0, Decimal{}, true, true};
  BCaInterval   mArithmeticMean   {Decimal{}, Decimal{}, Decimal{}, 0.0, Decimal{}, true, true};

  Decimal       mAnnualizedDifferential {};
};

/**
 * @class ValidationBootstrapRequest
 * @brief Inputs to a single direction's bootstrap.
 *
 * Construction validates:
 *   - paired series is non-empty
 *   - numResamples >= 100
 *   - confidenceLevel in (0, 1)
 *   - blockLengthMaxCap >= 2
 */
class ValidationBootstrapRequest
{
public:
  ValidationBootstrapRequest(const std::vector<PairedDailyReturn>& paired,
                             unsigned int numResamples,
                             double confidenceLevel,
                             unsigned int blockLengthOverride,  // 0 = auto
                             unsigned int blockLengthMaxCap,    // for auto-selection
                             uint64_t seed)
    : mPaired(paired),
      mNumResamples(numResamples),
      mConfidenceLevel(confidenceLevel),
      mBlockLengthOverride(blockLengthOverride),
      mBlockLengthMaxCap(blockLengthMaxCap),
      mSeed(seed)
  {
    if (mNumResamples < 100)
      throw std::invalid_argument(
          "ValidationBootstrapRequest: numResamples must be >= 100");
    if (mConfidenceLevel <= 0.0 || mConfidenceLevel >= 1.0)
      throw std::invalid_argument(
          "ValidationBootstrapRequest: confidenceLevel must be in (0, 1)");
    if (mBlockLengthMaxCap < 2)
      throw std::invalid_argument(
          "ValidationBootstrapRequest: blockLengthMaxCap must be >= 2");
  }

  ValidationBootstrapRequest(const ValidationBootstrapRequest&)            = default;
  // No assignment because mPaired is a const reference
  ValidationBootstrapRequest& operator=(const ValidationBootstrapRequest&) = delete;
  ValidationBootstrapRequest(ValidationBootstrapRequest&&)                 = default;
  ValidationBootstrapRequest& operator=(ValidationBootstrapRequest&&)      = delete;

  const std::vector<PairedDailyReturn>& getPaired() const { return mPaired; }
  unsigned int getNumResamples()        const { return mNumResamples; }
  double       getConfidenceLevel()     const { return mConfidenceLevel; }
  unsigned int getBlockLengthOverride() const { return mBlockLengthOverride; }
  unsigned int getBlockLengthMaxCap()   const { return mBlockLengthMaxCap; }
  uint64_t     getSeed()                const { return mSeed; }

private:
  const std::vector<PairedDailyReturn>& mPaired;
  unsigned int mNumResamples;
  double       mConfidenceLevel;
  unsigned int mBlockLengthOverride;
  unsigned int mBlockLengthMaxCap;
  uint64_t     mSeed;
};

/**
 * @class ValidationBootstrap
 * @brief Runs the BCa bootstrap and L sensitivity scan for one direction.
 *
 * Constructed with a request and an output stream for progress/diagnostics.
 * run() returns a populated ValidationBootstrapResult.
 *
 * The bootstrap requires at least ~30 paired days to produce meaningful
 * BCa intervals (block-length auto-selection has a built-in small-sample
 * fallback, but the BCa transform itself becomes degenerate on tiny
 * samples). If the paired series is smaller than 30 days, run() returns
 * a result with wasRun=false and emits a warning.
 */
class ValidationBootstrap
{
public:
  ValidationBootstrap(const ValidationBootstrapRequest& request,
                      std::ostream& outputStream)
    : mRequest(request),
      mOutputStream(outputStream)
  {}

  ValidationBootstrap(const ValidationBootstrap&)            = delete;
  ValidationBootstrap& operator=(const ValidationBootstrap&) = delete;

  ValidationBootstrapResult run();

private:
  /**
   * BCa run for one statistic at one block length.
   *
   * @param stat            Statistic functor over vector<PairedDailyReturn>.
   *                        Wrapped as std::function so this method is not
   *                        a template — implementation lives in the .cpp.
   * @param blockLength     Mean block length for the stationary block resampler.
   * @param oneSidedUpper   If true, BCa is configured for ONE_SIDED_UPPER;
   *                        otherwise TWO_SIDED. The geomean-diff statistic
   *                        uses one-sided-upper (directional hypothesis);
   *                        supplementary statistics use two-sided.
   */
  BCaInterval runOnePass(
      std::function<Decimal(const std::vector<PairedDailyReturn>&)> stat,
      unsigned int blockLength,
      bool oneSidedUpper) const;

  /**
   * Select the auto block length by running StatUtils::suggestStationaryBlockLength
   * on the baseline daily return series (extracted from the paired series).
   */
  unsigned int selectAutoBlockLength() const;

  const ValidationBootstrapRequest& mRequest;
  std::ostream&                     mOutputStream;
};

} // namespace palholdinganalysis

#endif // __VALIDATION_BOOTSTRAP_H
