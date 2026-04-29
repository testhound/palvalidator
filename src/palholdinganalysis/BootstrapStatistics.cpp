// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "BootstrapStatistics.h"

#include <cmath>

#include "DecimalConstants.h"

namespace palholdinganalysis
{
  using mkc_timeseries::DecimalConstants;

  namespace
  {
    // Sentinel for "infinite" profit factor (no losing returns).
    // Following Masters' convention; a finite cap keeps the bootstrap
    // numerically well-behaved.
    constexpr double kInfinitePfSentinel = 100.0;
  }

  // ------------------------------------------------------------------
  // GeometricMeanDifferenceStat
  // ------------------------------------------------------------------

  Decimal GeometricMeanDifferenceStat::operator()(
      const std::vector<PairedDailyReturn>& sample) const
  {
    if (sample.empty())
      return DecimalConstants<Decimal>::DecimalZero;

    // Accumulate log(1+r) for each side. Decimals don't have a built-in
    // log function with the precision we want over the bootstrap
    // resamples, so we route through double for the log/exp pair. The
    // input returns are bounded daily values (typically |r| < 0.10),
    // far from where double precision matters.
    double sumLogBaseline  = 0.0;
    double sumLogCandidate = 0.0;
    const double n = static_cast<double>(sample.size());

    for (const auto& row : sample)
    {
      const double b = num::to_double(row.getBaselineReturn());
      const double c = num::to_double(row.getCandidateReturn());

      // Guard against returns <= -1 (which would imply total loss in a
      // single bar). These are not expected on equity bar returns but
      // we clamp defensively to avoid log of non-positive numbers.
      const double bArg = std::max(1.0 + b, 1e-12);
      const double cArg = std::max(1.0 + c, 1e-12);

      sumLogBaseline  += std::log(bArg);
      sumLogCandidate += std::log(cArg);
    }

    const double meanLogBaseline  = sumLogBaseline  / n;
    const double meanLogCandidate = sumLogCandidate / n;

    const double geomeanBaseline  = std::exp(meanLogBaseline);  // = (prod(1+b))^(1/n)
    const double geomeanCandidate = std::exp(meanLogCandidate);

    const double diff = geomeanCandidate - geomeanBaseline;

    return num::fromString<Decimal>(std::to_string(diff));
  }


  // ------------------------------------------------------------------
  // ProfitFactorRatioStat
  // ------------------------------------------------------------------

  Decimal ProfitFactorRatioStat::operator()(
      const std::vector<PairedDailyReturn>& sample) const
  {
    if (sample.empty())
      return DecimalConstants<Decimal>::DecimalOne;

    double basePos = 0.0, baseNeg = 0.0;
    double candPos = 0.0, candNeg = 0.0;

    for (const auto& row : sample)
    {
      const double b = num::to_double(row.getBaselineReturn());
      const double c = num::to_double(row.getCandidateReturn());

      if (b > 0.0)      basePos += b;
      else if (b < 0.0) baseNeg += -b;

      if (c > 0.0)      candPos += c;
      else if (c < 0.0) candNeg += -c;
    }

    // Compute each side's PF, with sentinels for the edge cases
    // described in the header.
    auto pfFor = [](double pos, double neg) -> double {
      if (pos == 0.0 && neg == 0.0) return 1.0;     // trivially equal
      if (neg == 0.0)               return kInfinitePfSentinel;
      if (pos == 0.0)               return 0.0;
      return pos / neg;
    };

    const double basePF = pfFor(basePos, baseNeg);
    const double candPF = pfFor(candPos, candNeg);

    // Ratio. Both sides being trivial (1.0) yields ratio 1.0 (no
    // information either way). Baseline being zero (no winning days
    // at all) is degenerate — return 1.0 conservatively.
    if (basePF == 0.0) return DecimalConstants<Decimal>::DecimalOne;

    const double ratio = candPF / basePF;
    return num::fromString<Decimal>(std::to_string(ratio));
  }


  // ------------------------------------------------------------------
  // ArithmeticMeanDifferenceStat
  // ------------------------------------------------------------------

  Decimal ArithmeticMeanDifferenceStat::operator()(
      const std::vector<PairedDailyReturn>& sample) const
  {
    if (sample.empty())
      return DecimalConstants<Decimal>::DecimalZero;

    Decimal sumDiff = DecimalConstants<Decimal>::DecimalZero;
    for (const auto& row : sample)
      sumDiff = sumDiff + row.getDifferential();

    const Decimal divisor =
        num::fromString<Decimal>(std::to_string(sample.size()));
    return sumDiff / divisor;
  }

} // namespace palholdinganalysis
