#include "HoldoutDecision.h"

#include <cmath>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include <boost/math/distributions/students_t.hpp>

namespace palvalidator::holdout
{
  namespace
  {
    std::string percentText(double fraction)
    {
      std::ostringstream os;
      os << std::fixed << std::setprecision(2) << 100.0 * fraction << "%";
      return os.str();
    }

    std::string pValueText(double p)
    {
      std::ostringstream os;
      os << std::setprecision(4) << p;
      return os.str();
    }
  }

  std::string verdictText(HoldoutVerdict verdict)
  {
    switch (verdict)
      {
      case HoldoutVerdict::Pass:
        return "PASS";
      case HoldoutVerdict::Fail:
        return "FAIL";
      case HoldoutVerdict::InsufficientData:
        return "INSUFFICIENT DATA";
      }
    return "UNKNOWN";
  }

  HoldoutDecision::HoldoutDecision(const std::vector<double>& tradeLogReturns, double years, double hurdle,
                                   double alpha)
    : mTradeCount(tradeLogReturns.size()),
      mMean(0.0),
      mStdDev(0.0),
      mSumLog(0.0),
      mYears(years),
      mHurdle(hurdle),
      mAlpha(alpha),
      mAnnualizedReturn(0.0),
      mVerdict(HoldoutVerdict::InsufficientData)
  {
    if (!(years > 0.0))
      throw std::invalid_argument("HoldoutDecision: the reserved period must be longer than 0 years");
    if (!(alpha > 0.0 && alpha < 1.0))
      throw std::invalid_argument("HoldoutDecision: alpha must be in (0, 1)");

    for (double x : tradeLogReturns)
      mSumLog += x;
    if (mTradeCount > 0)
      mMean = mSumLog / static_cast<double>(mTradeCount);
    if (mTradeCount >= 2)
      {
        double ss = 0.0;
        for (double x : tradeLogReturns)
          ss += (x - mMean) * (x - mMean);
        mStdDev = std::sqrt(ss / static_cast<double>(mTradeCount - 1));
      }
    mAnnualizedReturn = std::expm1(mSumLog / mYears);

    std::ostringstream reason;
    if (mTradeCount < kMinimumTrades)
      {
        reason << mTradeCount << " trade" << (mTradeCount == 1 ? "" : "s") << " in the reserved period; the test needs at least "
               << kMinimumTrades;
        mReason = reason.str();
        return;
      }
    if (!(mStdDev > 0.0))
      {
        reason << "all " << mTradeCount << " trades have the same log return; the t-test cannot run";
        mReason = reason.str();
        return;
      }

    const double n = static_cast<double>(mTradeCount);
    mTStatistic = mMean / (mStdDev / std::sqrt(n));
    const boost::math::students_t distribution(n - 1.0);
    mPValue = boost::math::cdf(boost::math::complement(distribution, *mTStatistic));

    const bool significant = isSignificant();
    const bool clears = clearsHurdle();
    mVerdict = (significant && clears) ? HoldoutVerdict::Pass : HoldoutVerdict::Fail;

    reason << "mean trade return " << (significant ? "significant" : "not significant") << " (p = "
           << pValueText(*mPValue) << (significant ? " <= " : " > ") << pValueText(mAlpha) << ", " << mTradeCount
           << " trades); annualized return " << percentText(mAnnualizedReturn)
           << (clears ? " above" : " not above") << " the hurdle " << percentText(mHurdle);
    mReason = reason.str();
  }

  bool HoldoutDecision::isSignificant() const
  {
    return mPValue.has_value() && *mPValue <= mAlpha;
  }
}
