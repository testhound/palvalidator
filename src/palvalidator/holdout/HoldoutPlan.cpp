#include "HoldoutPlan.h"

#include <cmath>
#include <stdexcept>

#include "NormalDistribution.h"

namespace palvalidator::holdout
{
  namespace
  {
    double meanOf(const std::vector<double>& x)
    {
      if (x.empty())
        return 0.0;
      double sum = 0.0;
      for (double v : x)
        sum += v;
      return sum / static_cast<double>(x.size());
    }

    double sampleStdDev(const std::vector<double>& x, double mean)
    {
      if (x.size() < 2)
        return 0.0;
      double ss = 0.0;
      for (double v : x)
        ss += (v - mean) * (v - mean);
      return std::sqrt(ss / static_cast<double>(x.size() - 1));
    }
  }

  HoldoutPlan::HoldoutPlan(const std::vector<double>& oosTradeLogReturns, double tradesPerYear, double holdoutYears,
                           double alpha, double power)
    : mOosTradeCount(oosTradeLogReturns.size()),
      mOosMean(meanOf(oosTradeLogReturns)),
      mOosStdDev(sampleStdDev(oosTradeLogReturns, mOosMean)),
      mTradesPerYear(tradesPerYear),
      mHoldoutYears(holdoutYears),
      mAlpha(alpha),
      mPower(power)
  {
    if (!(alpha > 0.0 && alpha < 1.0))
      throw std::invalid_argument("HoldoutPlan: alpha must be in (0, 1)");
    if (!(power > 0.0 && power < 1.0))
      throw std::invalid_argument("HoldoutPlan: power must be in (0, 1)");
    if (!(tradesPerYear >= 0.0))
      throw std::invalid_argument("HoldoutPlan: trades per year must not be negative");
    if (!(holdoutYears >= 0.0))
      throw std::invalid_argument("HoldoutPlan: the reserved period's length must not be negative");
  }

  bool HoldoutPlan::isDefined() const
  {
    return mOosTradeCount >= 2 && mOosStdDev > 0.0 && getExpectedTradeCount() >= 2.0;
  }

  double HoldoutPlan::getOosAnnualizedReturn() const
  {
    return std::expm1(mOosMean * mTradesPerYear);
  }

  double HoldoutPlan::getDetectablePerTradeLogEdge() const
  {
    requireDefined();
    const double z = mkc_timeseries::NormalDistribution::inverseNormalCdf(1.0 - mAlpha) +
                     mkc_timeseries::NormalDistribution::inverseNormalCdf(mPower);
    return z * mOosStdDev / std::sqrt(getExpectedTradeCount());
  }

  double HoldoutPlan::getDetectableAnnualizedReturn() const
  {
    return std::expm1(getDetectablePerTradeLogEdge() * mTradesPerYear);
  }

  double HoldoutPlan::getPowerAtOosEdge() const
  {
    requireDefined();
    const double shift = mOosMean * std::sqrt(getExpectedTradeCount()) / mOosStdDev;
    return mkc_timeseries::NormalDistribution::standardNormalCdf(
        shift - mkc_timeseries::NormalDistribution::inverseNormalCdf(1.0 - mAlpha));
  }

  void HoldoutPlan::requireDefined() const
  {
    if (!isDefined())
      throw std::logic_error("HoldoutPlan: the plan is not defined");
  }
}
