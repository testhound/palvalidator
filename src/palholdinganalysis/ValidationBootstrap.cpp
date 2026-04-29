// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "ValidationBootstrap.h"

#include <algorithm>
#include <stdexcept>

#include "BiasCorrectedBootstrap.h"
#include "BootstrapStatistics.h"
#include "BootstrapTypes.h"
#include "DecimalConstants.h"
#include "StatUtils.h"

namespace palholdinganalysis
{
  using mkc_timeseries::DecimalConstants;
  using mkc_timeseries::StatUtils;
  using mkc_timeseries::BCaBootStrap;
  using mkc_timeseries::StationaryBlockResampler;
  using palvalidator::analysis::IntervalType;

  namespace
  {
    // Trading days per year for compound-growth annualization.
    constexpr double kTradingDaysPerYear = 252.0;

    // Minimum paired-series length for the bootstrap to attempt a run.
    // Below this, BCa transform stability is unreliable and the
    // block-length auto-selection's small-sample fallback also kicks in.
    constexpr size_t kMinPairedDays = 30;

    /**
     * Extract the baseline daily return series as vector<Decimal> for
     * StatUtils::suggestStationaryBlockLength.
     */
    std::vector<Decimal>
    extractBaselineReturns(const std::vector<PairedDailyReturn>& paired)
    {
      std::vector<Decimal> baseline;
      baseline.reserve(paired.size());
      for (const auto& row : paired)
        baseline.push_back(row.getBaselineReturn());
      return baseline;
    }
  }


  // ------------------------------------------------------------------
  // ValidationBootstrap::selectAutoBlockLength
  //
  // Run StatUtils::suggestStationaryBlockLength on the baseline series
  // (not the differential), per design Section 6.3. The block-length
  // selector estimates dependence-scale from the autocorrelation of the
  // baseline daily returns, which is the dependence we want to preserve
  // in resampling. Use maxL = blockLengthMaxCap (default 30 from the
  // request, overriding the function's default of 12).
  // ------------------------------------------------------------------

  unsigned int ValidationBootstrap::selectAutoBlockLength() const
  {
    if (mRequest.getBlockLengthOverride() > 0)
      return mRequest.getBlockLengthOverride();

    const auto baseline = extractBaselineReturns(mRequest.getPaired());
    if (baseline.size() < 2)
      return 2;  // floor; a meaningful run requires more anyway

    const unsigned int L = StatUtils<Decimal>::suggestStationaryBlockLength(
        baseline,
        /*maxLag*/ 20,
        /*minL*/   2,
        /*maxL*/   mRequest.getBlockLengthMaxCap(),
        /*debugOs*/ nullptr);

    return L;
  }


  // ------------------------------------------------------------------
  // ValidationBootstrap::runOnePass
  //
  // One BCa pass at one block length with one statistic. We instantiate
  // the BCaBootStrap directly with the PairedDailyReturn sample type and
  // a StationaryBlockResampler<PairedDailyReturn> resampler at the given
  // block length. The statistic functor is wrapped as std::function so
  // this method is not a template and lives entirely in the .cpp.
  // ------------------------------------------------------------------

  BCaInterval ValidationBootstrap::runOnePass(
      std::function<Decimal(const std::vector<PairedDailyReturn>&)> stat,
      unsigned int blockLength,
      bool oneSidedUpper) const
  {
    using SamplerT = StationaryBlockResampler<PairedDailyReturn>;
    using BCa = BCaBootStrap<
        Decimal,
        SamplerT,
        randutils::mt19937_rng,
        void,
        PairedDailyReturn>;

    SamplerT sampler(blockLength);

    const IntervalType iType = oneSidedUpper
                                   ? IntervalType::ONE_SIDED_UPPER
                                   : IntervalType::TWO_SIDED;

    BCa bca(mRequest.getPaired(),
            mRequest.getNumResamples(),
            mRequest.getConfidenceLevel(),
            std::move(stat),
            std::move(sampler),
            iType);

    // Trigger lazy calculation and harvest results.
    const Decimal pointEstimate = bca.getMean();
    const Decimal lower         = bca.getLowerBound();
    const Decimal upper         = bca.getUpperBound();
    const double  z0            = bca.getZ0();
    const Decimal accel         = bca.getAcceleration();
    const auto    stability     = bca.getBcaTransformStability();

    return BCaInterval(pointEstimate,
                       lower,
                       upper,
                       z0,
                       accel,
                       stability.isStable(),
                       stability.isMonotone());
  }


  // ------------------------------------------------------------------
  // ValidationBootstrap::run
  //
  // Orchestrate the full per-direction bootstrap: select block length,
  // run primary statistic at L_auto / L/2 / 2L, run supplementary
  // statistics at L_auto, populate the result.
  // ------------------------------------------------------------------

  ValidationBootstrapResult ValidationBootstrap::run()
  {
    ValidationBootstrapResult result;

    const auto& paired = mRequest.getPaired();
    if (paired.size() < kMinPairedDays)
    {
      mOutputStream << "  Bootstrap skipped: paired series has only "
                    << paired.size() << " days (< " << kMinPairedDays
                    << " required for stable BCa).\n";
      result.mWasRun = false;
      return result;
    }

    // Select block length from baseline series.
    const unsigned int L_auto   = selectAutoBlockLength();
    const unsigned int L_half   = std::max<unsigned int>(2u, L_auto / 2u);
    const unsigned int L_double = L_auto * 2u;

    result.mBlockLengthAuto   = L_auto;
    result.mBlockLengthHalf   = L_half;
    result.mBlockLengthDouble = L_double;

    mOutputStream << "  Block length auto-selected: L = " << L_auto
                  << " (sensitivity scan at " << L_half << " and " << L_double << ")\n";

    // Primary statistic: geometric mean difference, ONE_SIDED_UPPER.
    GeometricMeanDifferenceStat geoStat;
    auto geoStatFn = [geoStat](const std::vector<PairedDailyReturn>& s) -> Decimal {
      return geoStat(s);
    };

    mOutputStream << "  Running primary BCa at L = " << L_auto << "...\n";
    result.mPrimaryAtAuto   = runOnePass(geoStatFn, L_auto,   /*oneSidedUpper*/ true);

    mOutputStream << "  Running primary BCa at L = " << L_half << "...\n";
    result.mPrimaryAtHalf   = runOnePass(geoStatFn, L_half,   /*oneSidedUpper*/ true);

    mOutputStream << "  Running primary BCa at L = " << L_double << "...\n";
    result.mPrimaryAtDouble = runOnePass(geoStatFn, L_double, /*oneSidedUpper*/ true);

    // Supplementary statistics at L_auto only.
    mOutputStream << "  Running profit-factor-ratio BCa at L = " << L_auto << "...\n";
    ProfitFactorRatioStat pfStat;
    auto pfStatFn = [pfStat](const std::vector<PairedDailyReturn>& s) -> Decimal {
      return pfStat(s);
    };
    result.mProfitFactorRatio = runOnePass(pfStatFn, L_auto, /*oneSidedUpper*/ false);

    mOutputStream << "  Running arithmetic-mean BCa at L = " << L_auto << "...\n";
    ArithmeticMeanDifferenceStat meanStat;
    auto meanStatFn = [meanStat](const std::vector<PairedDailyReturn>& s) -> Decimal {
      return meanStat(s);
    };
    result.mArithmeticMean = runOnePass(meanStatFn, L_auto, /*oneSidedUpper*/ false);

    // Annualized differential = primary point estimate * 252.
    const Decimal annualizationFactor =
        num::fromString<Decimal>(std::to_string(kTradingDaysPerYear));
    result.mAnnualizedDifferential =
        result.mPrimaryAtAuto.getPointEstimate() * annualizationFactor;

    result.mWasRun = true;

    mOutputStream << "  Bootstrap complete.\n";
    return result;
  }

} // namespace palholdinganalysis
