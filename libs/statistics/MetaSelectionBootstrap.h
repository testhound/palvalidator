/**
 * @file MetaSelectionBootstrap.h
 * @brief Meta-level bootstrap of a meta-strategy rebuilt from its component series.
 *
 * Each replicate resamples the components' series with one shared stationary block path,
 * rebuilds the meta with the caller's builder and takes its geometric mean; the result is a
 * percentile lower bound. It does not resample or re-select the components, so it does not
 * correct for how they were selected (palvalidator DESIGN.md 9.11).
 *
 * Copyright (C) MKC Associates, LLC — All Rights Reserved.
 */

#pragma once

#include <vector>
#include <functional>
#include <algorithm>
#include <random>
#include <stdexcept>
#include <limits>
#include <cmath>
#include <utility>

#include "BiasCorrectedBootstrap.h"
#include "Annualizer.h"
#include "StationaryMaskResamplers.h"
#include "StatUtils.h"
#include "randutils.hpp"

namespace palvalidator
{
  namespace analysis
  {
    template <class Rng>
    static inline std::vector<uint8_t> make_restart_mask(std::size_t m, double L, Rng &rng)
    {
      // Geometric with mean L => restart probability p = 1/L.
      // We encode a mask where mask[t] == 1 means "restart at t".
      const double p = (L <= 1.0) ? 1.0 : (1.0 / L);

      std::bernoulli_distribution restart_dist(p);

      std::vector<uint8_t> mask(m, 0);
      mask[0] = 1; // Always restart at t=0.

      for (std::size_t t = 1; t < m; ++t)
	{
	  mask[t] = restart_dist(rng) ? 1u : 0u;
	}
      return mask;
    }
    
    /**
     * @brief Selection-aware outer bootstrap for a single meta-strategy using synchronised blocks.
     *
     * For each replicate:
     *   1) Build a SHARED stationary-bootstrap index path of length m = min_i n_i
     *      using mean block length L (probability p = 1/L of restart).
     *   2) For each component series i, map the shared index path modulo n_i to
     *      produce a resampled component series of length m.
     *   3) Rebuild the meta using `metaBuilder(resampledComponents)`.
     *   4) Record the per-period GeoMean (log-aware) statistic.
     *
     * Returns a percentile CI (lower bound per-period + annualised).
     *
     * Synchronised restarts/extensions preserve cross-strategy timing co-movement,
     * reducing optimism relative to independent per-strategy resampling.
     *
     * @tparam Num Numeric type for returns (e.g., dec::decimal<8>).
     * @tparam Rng Random-number generator type (default: randutils::mt19937_rng).
     */
    template <class Num,
	      class Rng = randutils::mt19937_rng>
    class MetaSelectionBootstrap {
    public:
      using Series  = std::vector<Num>;
      using Matrix  = std::vector<Series>;
      using Builder = std::function<Series(const Matrix&)>;

      /// @brief Holds the output of a meta-selection bootstrap run.
      struct Result {
	Num      lbPerPeriod;    ///< Per-period lower bound.
	Num      lbAnnualized;   ///< Annualised lower bound.
	double   cl;             ///< Confidence level.
	std::size_t B;           ///< Number of bootstrap replicates used.
      };

      /**
       * @brief Construct a meta-selection bootstrap engine.
       *
       * @param B                Number of bootstrap replicates.
       * @param confidenceLevel  Confidence level in (0, 1).
       * @param meanBlockLength  Mean block length L for the stationary bootstrap.
       * @param periodsPerYear   Annualisation factor (e.g., 252 for daily).
       * @param winsorize        Whether the geometric mean winsorizes (GeoMeanStat's adaptive mode);
       *                         the meta-strategy analysis passes false.
       */
      MetaSelectionBootstrap(std::size_t B,
			     double confidenceLevel,
			     std::size_t meanBlockLength,
			     double periodsPerYear,
			     bool winsorize = true)
	: mB(B),
	  mCL(confidenceLevel),
	  mL(meanBlockLength),
	  mPPY(periodsPerYear),
	  mWinsorize(winsorize)
      {
	if (mB < 400)
	  throw std::invalid_argument("MetaSelectionBootstrap: B should be >= 400");

	if (!(mCL > 0.5 && mCL < 1.0))
	  throw std::invalid_argument("MetaSelectionBootstrap: CL must be in (0.5,1)");

	if (mL < 1)
	  throw std::invalid_argument("MetaSelectionBootstrap: mean block length must be >= 1");

	if (!(mPPY > 0.0))
	  throw std::invalid_argument("MetaSelectionBootstrap: periodsPerYear must be > 0");
      }

      Result run(const Matrix& componentReturns,
		 const Builder& metaBuilder,
		 Rng&           rng) const
      {
	if (componentReturns.empty())
	  {
	    throw std::invalid_argument("MetaSelectionBootstrap.run: no components");
	  }

	// Require at least 2 obs per component; find common length m
	std::size_t m = std::numeric_limits<std::size_t>::max();
	for (const auto& s : componentReturns)
	  {
	    if (s.size() < 2)
	      {
		throw std::invalid_argument("MetaSelectionBootstrap.run: component too short");
	      }
	    m = std::min(m, s.size());
	  }
	if (m < 2)
	  {
	    throw std::invalid_argument("MetaSelectionBootstrap.run: insufficient common length");
	  }

	// Statistic (log-aware geometric mean) with your ruin/winsor guards.
	mkc_timeseries::GeoMeanStat<Num> geoStat(
						 /*clip_ruin=*/true,
						 /*winsor_small_n=*/mWinsorize,
						 /*winsor_alpha=*/0.02,
						 /*ruin_eps=*/1e-8   // double overload expected
						 );

	std::vector<Num> stats;
	stats.reserve(mB);

	// Pre-size a reusable resampled matrix to avoid per-replicate reallocations
	const std::size_t k = componentReturns.size();
	Matrix resampled(k, Series(m));

	// Shared-index resampler (index mode) with mean block length L
	palvalidator::resampling::StationaryMaskIndexResampler idxResampler(mL);

	for (std::size_t b = 0; b < mB; ++b)
	  {
	    // (1) Build a SHARED stationary-bootstrap index path of length m.
	    //     We generate a "virtual" index stream with n = m for the shared clock.
	    std::vector<std::size_t> shared_idx;
	    idxResampler(/*n=*/m, /*out_idx=*/shared_idx, /*m_out=*/m, rng);       // operator()(n, out_idx, m, rng). :contentReference[oaicite:1]{index=1}

	    // (2) Apply the shared path to every component (modulo its own n_i)
	    bool degenerate = false;

	    for (std::size_t i = 0; i < k; ++i)
	      {
		const auto& src  = componentReturns[i];
		const std::size_t n_i = src.size();
		if (n_i < 2)
		  {
		    degenerate = true;
		    break;
		  }

		auto& dst = resampled[i];
		dst.resize(m);

		for (std::size_t t = 0; t < m; ++t)
		  {
		    const std::size_t j = shared_idx[t] % n_i;
		    dst[t] = src[j];
		  }
	      }

	    if (degenerate)
	      {
		continue; // skip replicate
	      }

	    // (3) Rebuild the meta using the production rule
	    Series meta = metaBuilder(resampled);
	    if (meta.size() < 2)
	      {
		continue; // degenerate replicate
	      }

	    // (4) Statistic: per-period GeoMean (log-aware)
	    const Num gm = geoStat(meta);
	    stats.emplace_back(gm);
	  }

	if (stats.size() < mB / 2)
	  {
	    throw std::runtime_error("MetaSelectionBootstrap: too many degenerate replicates");
	  }

	// (5) Hyndman–Fan type-7 quantile for the lower bound
	std::sort(stats.begin(), stats.end());
	const double alpha = 1.0 - mCL;
	const double n   = static_cast<double>(stats.size());
	const double p   = alpha;
	const double h   = (n - 1.0) * p + 1.0;                 // type-7 definition
	const std::size_t i = static_cast<std::size_t>(std::floor(h));
	const double frac   = h - static_cast<double>(i);

	Num lbPer;
	if (i <= 1)
	  {
	    lbPer = stats.front();
	  }
	else if (i >= n)
	  {
	    lbPer = stats.back();
	  }
	else
	  {
	    const Num x0 = stats[i - 1];
	    const Num x1 = stats[i];
	    lbPer = x0 + (x1 - x0) * Num(frac);
	  }

	using A = mkc_timeseries::Annualizer<Num>;
	const Num lbAnn = A::annualize_one(lbPer, mPPY);
	return Result{lbPer, lbAnn, mCL, mB};
      }
      
    private:
      std::size_t mB;
      double      mCL;
      std::size_t mL;
      double      mPPY;
      bool        mWinsorize;
    };

  }
} // namespace palvalidator::analysis
