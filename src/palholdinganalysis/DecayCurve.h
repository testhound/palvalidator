// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file DecayCurve.h
 *
 * @brief Per-bar conditional expected P&L curve produced by the decay
 *        analysis.
 *
 * For each bar N the curve carries:
 *   - the fraction of trades still open at bar N (fractionOpen)
 *   - the conditional expected terminal P&L given still open at bar N
 *   - the standard error of that conditional expectation
 *   - the count of trades contributing to the conditional set
 *   - the marginal expected P&L from N to N+1 (zero for the last bar)
 *
 * The recommended holding period is the smallest N at which
 * marginalPnLPercent is non-positive. If the marginal stays positive
 * across all bars up to maxHoldingPeriod, the recommendation is the
 * boundary value and the analysis flags the "at boundary" condition
 * for the report (it suggests extending --max-hp).
 */

#ifndef __DECAY_CURVE_H
#define __DECAY_CURVE_H 1

#include <vector>
#include <stdexcept>
#include <utility>

#include "TradeTrajectoryRecord.h"
#include "number.h"

namespace palholdinganalysis
{
  // Forward declaration: the analyzer needs friend access to populate
  // the curve and result objects without exposing setters.
  class DecayAnalyzer;

  /**
   * @class DecayCurvePoint
   * @brief One bar's row in the decay curve.
   *
   * Constructor validates:
   *   - barNumber >= 1
   *   - 0 <= fractionOpen <= 1
   *   - tradesOpen >= 0
   *   - standardError >= 0
   */
  class DecayCurvePoint
  {
  public:
    DecayCurvePoint(unsigned int barNumber,
                    double       fractionOpen,
                    unsigned long tradesOpen,
                    const Decimal& conditionalExpectedPnLPercent,
                    const Decimal& standardError,
                    const Decimal& marginalPnLPercent)
      : mBarNumber(barNumber),
        mFractionOpen(fractionOpen),
        mTradesOpen(tradesOpen),
        mConditionalExpectedPnLPercent(conditionalExpectedPnLPercent),
        mStandardError(standardError),
        mMarginalPnLPercent(marginalPnLPercent)
    {
      if (barNumber == 0)
        throw std::invalid_argument(
            "DecayCurvePoint: barNumber must be >= 1");
      if (fractionOpen < 0.0 || fractionOpen > 1.0)
        throw std::invalid_argument(
            "DecayCurvePoint: fractionOpen must be in [0, 1]");
      if (standardError < num::fromString<Decimal>("0"))
        throw std::invalid_argument(
            "DecayCurvePoint: standardError must be non-negative");
    }

    DecayCurvePoint(const DecayCurvePoint&)            = default;
    DecayCurvePoint& operator=(const DecayCurvePoint&) = default;
    DecayCurvePoint(DecayCurvePoint&&)                 = default;
    DecayCurvePoint& operator=(DecayCurvePoint&&)      = default;

    unsigned int    getBarNumber()                      const { return mBarNumber; }
    double          getFractionOpen()                   const { return mFractionOpen; }
    unsigned long   getTradesOpen()                     const { return mTradesOpen; }
    const Decimal&  getConditionalExpectedPnLPercent()  const { return mConditionalExpectedPnLPercent; }
    const Decimal&  getStandardError()                  const { return mStandardError; }
    const Decimal&  getMarginalPnLPercent()             const { return mMarginalPnLPercent; }

  private:
    unsigned int    mBarNumber;
    double          mFractionOpen;
    unsigned long   mTradesOpen;
    Decimal         mConditionalExpectedPnLPercent;
    Decimal         mStandardError;
    Decimal         mMarginalPnLPercent;
  };

  /**
   * @class DecayCurve
   * @brief Ordered sequence of DecayCurvePoint, one per bar from 1 to maxBar.
   *
   * Public surface is read-only. The DecayAnalyzer is granted friend access
   * to populate the curve during analysis. A test-only static factory
   * buildForTesting allows unit tests to construct curves from hand-built
   * point sequences without breaking encapsulation.
   */
  class DecayCurve
  {
  public:
    using PointVec       = std::vector<DecayCurvePoint>;
    using const_iterator = PointVec::const_iterator;

    DecayCurve() = default;

    DecayCurve(const DecayCurve&)            = default;
    DecayCurve& operator=(const DecayCurve&) = default;
    DecayCurve(DecayCurve&&)                 = default;
    DecayCurve& operator=(DecayCurve&&)      = default;

    size_t size()  const { return mPoints.size(); }
    bool   empty() const { return mPoints.empty(); }

    const_iterator begin() const { return mPoints.begin(); }
    const_iterator end()   const { return mPoints.end(); }

    const DecayCurvePoint& at(size_t index) const
    {
      if (index >= mPoints.size())
        throw std::out_of_range("DecayCurve::at: index out of range");
      return mPoints[index];
    }

    /**
     * 1-indexed access by bar number. atBar(1) returns the first point,
     * atBar(size()) returns the last.
     */
    const DecayCurvePoint& atBar(unsigned int barNumber) const
    {
      if (barNumber == 0 || barNumber > mPoints.size())
        throw std::out_of_range(
            "DecayCurve::atBar: barNumber out of range (must be in [1, size()])");
      return mPoints[barNumber - 1];
    }

    /**
     * Test-only factory. The "ForTesting" suffix is intentional: this
     * exists to enable unit tests of code that consumes a curve without
     * granting tests friend access to the population surface used by
     * DecayAnalyzer. Production code constructs curves via DecayAnalyzer.
     */
    static DecayCurve buildForTesting(PointVec points)
    {
      DecayCurve c;
      c.mPoints = std::move(points);
      return c;
    }

  private:
    friend class DecayAnalyzer;

    void appendPoint(DecayCurvePoint p) { mPoints.push_back(std::move(p)); }
    void reservePoints(size_t n)        { mPoints.reserve(n); }

    PointVec mPoints;
  };

} // namespace palholdinganalysis

#endif // __DECAY_CURVE_H
