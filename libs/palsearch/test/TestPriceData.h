// TestPriceData.h - helpers for building small synthetic price series in palsearch tests.

#pragma once

#include <array>
#include <vector>

#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>

#include "PriceMatrix.h"

namespace palsearch_test
{
  /// One bar: open, high, low, close.
  using Bar = std::array<double, 4>;

  /// Builds a daily PriceMatrix starting 2020-01-01, one bar per calendar day.
  inline mkc_palsearch::PriceMatrix makePrices(const std::vector<Bar>& bars)
  {
    std::vector<boost::posix_time::ptime> ts;
    std::vector<double> o, h, l, c;
    const boost::gregorian::date start(2020, 1, 1);
    for (std::size_t i = 0; i < bars.size(); ++i)
      {
        ts.emplace_back(start + boost::gregorian::days(static_cast<long>(i)));
        o.push_back(bars[i][0]);
        h.push_back(bars[i][1]);
        l.push_back(bars[i][2]);
        c.push_back(bars[i][3]);
      }
    return mkc_palsearch::PriceMatrix(std::move(ts), std::move(o), std::move(h), std::move(l), std::move(c));
  }

  /// A flat bar at `p`.
  inline Bar flat(double p) { return Bar{p, p, p, p}; }
} // namespace palsearch_test
