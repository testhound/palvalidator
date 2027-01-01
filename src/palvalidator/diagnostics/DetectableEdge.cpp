#include "DetectableEdge.h"

#include <cmath>
#include <stdexcept>

#include "NormalDistribution.h"

namespace palvalidator::diagnostics
{
  namespace
  {
    double sampleStdDev(const std::vector<double>& x)
    {
      if (x.size() < 2)
        return 0.0;
      double mean = 0.0;
      for (double v : x)
        mean += v;
      mean /= static_cast<double>(x.size());
      double ss = 0.0;
      for (double v : x)
        ss += (v - mean) * (v - mean);
      return std::sqrt(ss / static_cast<double>(x.size() - 1));
    }
  }

  DetectableEdge::DetectableEdge(const std::vector<double>& tradeLogReturns, double tradesPerYear, double alpha,
                                 double power)
    : mTradeCount(tradeLogReturns.size()), mStdDev(sampleStdDev(tradeLogReturns)), mTradesPerYear(tradesPerYear),
      mZ(0.0)
  {
    if (!(alpha > 0.0 && alpha < 1.0))
      throw std::invalid_argument("DetectableEdge: alpha must be in (0, 1)");
    if (!(power > 0.0 && power < 1.0))
      throw std::invalid_argument("DetectableEdge: power must be in (0, 1)");
    if (!(tradesPerYear >= 0.0))
      throw std::invalid_argument("DetectableEdge: trades per year must not be negative");
    mZ = mkc_timeseries::NormalDistribution::inverseNormalCdf(1.0 - alpha) +
         mkc_timeseries::NormalDistribution::inverseNormalCdf(power);
  }

  bool DetectableEdge::isDefined() const
  {
    return mTradeCount >= 2 && mStdDev > 0.0 && mTradesPerYear > 0.0;
  }

  double DetectableEdge::getPerTradeLogEdge() const
  {
    if (!isDefined())
      throw std::logic_error("DetectableEdge: the edge is not defined");
    return mZ * mStdDev / std::sqrt(static_cast<double>(mTradeCount));
  }

  double DetectableEdge::getPerTradeEdge() const
  {
    return std::expm1(getPerTradeLogEdge());
  }

  double DetectableEdge::getAnnualizedEdge() const
  {
    return std::expm1(getPerTradeLogEdge() * mTradesPerYear);
  }
}
