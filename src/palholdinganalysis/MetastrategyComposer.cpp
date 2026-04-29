// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "MetastrategyComposer.h"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <map>
#include <stdexcept>

#include "DecimalConstants.h"

namespace palholdinganalysis
{
  using mkc_timeseries::DecimalConstants;
  using boost::posix_time::ptime;
  using boost::posix_time::to_iso_extended_string;

  // ------------------------------------------------------------------
  // MetastrategyComposer::compose
  //
  // Algorithm:
  //   1. Build a date -> list-of-returns map across all patterns.
  //   2. For each date in sorted order, compute the arithmetic mean
  //      of that date's returns and emit one Entry.
  //
  // The map's natural sort order (boost::posix_time::ptime is totally
  // ordered) gives us date-sorted output for free.
  //
  // We accumulate (sum, count) per date rather than the full list.
  // The mean only needs the sum and count, and avoiding the per-date
  // vector cuts memory overhead substantially when many patterns
  // share many dates (which is common — most patterns cluster their
  // signals around the same regime-favorable periods).
  // ------------------------------------------------------------------

  DailyMetastrategySeries MetastrategyComposer::compose() const
  {
    // Per-date accumulator: (sum of returns, count of patterns in position).
    std::map<ptime, std::pair<Decimal, unsigned long>> accumulator;

    for (const auto& patternReturns : mPerPatternReturns)
    {
      for (const auto& dateReturn : patternReturns)
      {
        auto& cell = accumulator[dateReturn.first];
        cell.first  = cell.first + dateReturn.second;
        cell.second = cell.second + 1;
      }
    }

    // Emit entries in date-sorted order (map iteration).
    DailyMetastrategySeries series;
    series.reserveEntries(accumulator.size());

    for (const auto& kv : accumulator)
    {
      const auto& date  = kv.first;
      const auto& sum   = kv.second.first;
      const auto& count = kv.second.second;

      Decimal mean = DecimalConstants<Decimal>::DecimalZero;
      if (count > 0)
      {
        // Construct the divisor as a Decimal directly to avoid converting
        // through double and re-introducing precision noise.
        const Decimal divisor = num::fromString<Decimal>(std::to_string(count));
        mean = sum / divisor;
      }

      series.appendEntry(DailyMetastrategySeries::Entry(date, mean, count));
    }

    return series;
  }


  // ------------------------------------------------------------------
  // pairSeries
  //
  // Walks both series in lockstep using the date-sorted iteration that
  // DailyMetastrategySeries provides. Because each input series is
  // guaranteed to be sorted by date, we can do a merge-style two-pointer
  // walk: advance whichever side's date is earlier, and when they match,
  // emit a paired row from both.
  // ------------------------------------------------------------------

  std::vector<PairedDailyReturn>
  pairSeries(const DailyMetastrategySeries& baseline,
             const DailyMetastrategySeries& candidate)
  {
    std::vector<PairedDailyReturn> paired;
    paired.reserve(std::max(baseline.size(), candidate.size()));

    auto bIt = baseline.begin();
    auto cIt = candidate.begin();
    const Decimal zero = DecimalConstants<Decimal>::DecimalZero;

    while (bIt != baseline.end() && cIt != candidate.end())
    {
      if (bIt->getDate() == cIt->getDate())
      {
        const Decimal b = bIt->getMetastrategyReturn();
        const Decimal c = cIt->getMetastrategyReturn();
        paired.emplace_back(bIt->getDate(), b, c, c - b);
        ++bIt;
        ++cIt;
      }
      else if (bIt->getDate() < cIt->getDate())
      {
        const Decimal b = bIt->getMetastrategyReturn();
        paired.emplace_back(bIt->getDate(), b, zero, zero - b);
        ++bIt;
      }
      else
      {
        const Decimal c = cIt->getMetastrategyReturn();
        paired.emplace_back(cIt->getDate(), zero, c, c);
        ++cIt;
      }
    }

    // Drain whichever side has unmatched trailing entries.
    while (bIt != baseline.end())
    {
      const Decimal b = bIt->getMetastrategyReturn();
      paired.emplace_back(bIt->getDate(), b, zero, zero - b);
      ++bIt;
    }
    while (cIt != candidate.end())
    {
      const Decimal c = cIt->getMetastrategyReturn();
      paired.emplace_back(cIt->getDate(), zero, c, c);
      ++cIt;
    }

    return paired;
  }


  // ------------------------------------------------------------------
  // CSV writer
  // ------------------------------------------------------------------

  void writePairedSeriesCsv(const std::vector<PairedDailyReturn>& paired,
                            const std::string& csvPath)
  {
    std::ofstream out(csvPath);
    if (!out)
      throw std::runtime_error("writePairedSeriesCsv: cannot open " + csvPath);

    out << "date,baseline_return,candidate_return,differential\n";
    out << std::fixed << std::setprecision(8);

    for (const auto& row : paired)
    {
      out << to_iso_extended_string(row.getDate())     << ','
          << num::to_double(row.getBaselineReturn())   << ','
          << num::to_double(row.getCandidateReturn())  << ','
          << num::to_double(row.getDifferential())     << '\n';
    }
  }

} // namespace palholdinganalysis
