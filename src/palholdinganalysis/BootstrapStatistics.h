// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file BootstrapStatistics.h
 *
 * @brief Statistic functors used by BCaBootStrap for OOS validation.
 *
 * Each functor maps a std::vector<PairedDailyReturn> to a single Decimal
 * scalar, the "statistic" that the bootstrap is estimating the
 * distribution of. The functors are stateless and cheap to copy, so they
 * can be passed by value to BCaBootStrap.
 *
 * Three functors are provided:
 *
 *   GeometricMeanDifferenceStat — primary statistic per design Section 6.3.
 *     Computes (geomean(1+candidate))^(1/n) - (geomean(1+baseline))^(1/n) - 1.
 *     Compounds growth across the resampled days; the difference compares
 *     daily compound growth between the two HPs.
 *
 *   ProfitFactorRatioStat — supplementary statistic per design Section 6.4.
 *     Computes profit_factor(candidate) / profit_factor(baseline), where
 *     profit factor over a daily return series is
 *     sum(positive returns) / |sum(negative returns)|. A ratio > 1 means
 *     the candidate compounds wins faster than losses relative to baseline.
 *
 *   ArithmeticMeanDifferenceStat — supplementary statistic per design Section 6.4.
 *     Computes mean(candidate) - mean(baseline). Numerically simpler than
 *     the geometric variant; serves as a sanity check that the more
 *     complex statistic isn't affected by numerical issues.
 *
 * All three statistics are defined on PAIRED days. The bootstrap resampler
 * draws blocks of paired days; within each replicate, candidate and
 * baseline see the identical resampled set. This pairing is essential —
 * resampling the two series independently would conflate "different
 * market paths" variance with the differential signal we want to measure.
 */

#ifndef __BOOTSTRAP_STATISTICS_H
#define __BOOTSTRAP_STATISTICS_H 1

#include <vector>

#include "PairedDailyReturn.h"
#include "number.h"

namespace palholdinganalysis
{

/**
 * @brief Geometric mean difference statistic for paired daily returns.
 *
 * For a sample of paired returns, computes:
 *
 *   geomean(1 + candidate) - geomean(1 + baseline)
 *
 * where geomean(x) = (prod(x))^(1/n).
 *
 * The result has units of "compound daily growth rate." Multiplying by
 * 252 (trading days per year) gives an annualized compound-growth
 * differential. Positive values mean the candidate HP compounds faster
 * than the baseline.
 *
 * Numerical note: we accumulate the geometric mean in log space
 * (sum of log(1+r) instead of product of (1+r)) to avoid overflow on
 * long series and to preserve precision on returns near zero.
 */
class GeometricMeanDifferenceStat
{
public:
  Decimal operator()(const std::vector<PairedDailyReturn>& sample) const;
};

/**
 * @brief Profit factor ratio statistic for paired daily returns.
 *
 * For each side, profit factor over the daily return series is
 *
 *   PF = sum(positive returns) / |sum(negative returns)|
 *
 * The statistic returns PF(candidate) / PF(baseline). A ratio > 1 means
 * the candidate side has higher PF than the baseline.
 *
 * Edge cases:
 *   - If baseline has zero negative-sum (no losing days), baseline PF
 *     is treated as a large sentinel. The ratio then reflects whether
 *     the candidate is better in absolute terms (> 1) or worse (< 1).
 *   - If candidate has zero positive-sum (no winning days), the ratio
 *     is zero.
 *   - If both sides have zero negative-sum, the ratio is 1 (both
 *     equally good in the trivial sense).
 *   - If both sides have zero positive-sum, the ratio is 1 (both
 *     equally bad).
 */
class ProfitFactorRatioStat
{
public:
  Decimal operator()(const std::vector<PairedDailyReturn>& sample) const;
};

/**
 * @brief Arithmetic mean difference statistic for paired daily returns.
 *
 * Computes mean(candidate) - mean(baseline). Linear in the sample, so
 * numerically the simplest of the three statistics. Used as a cross-check
 * that the geometric-mean computation hasn't been affected by numerical
 * issues — if arithmetic mean improvement is positive but geometric
 * mean improvement is not, that signals volatility drag.
 */
class ArithmeticMeanDifferenceStat
{
public:
  Decimal operator()(const std::vector<PairedDailyReturn>& sample) const;
};

} // namespace palholdinganalysis

#endif // __BOOTSTRAP_STATISTICS_H
