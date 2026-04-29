// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

/**
 * @file TradeTrajectoryRecord.h
 *
 * @brief Per-trade record carrying the data the decay analysis needs:
 *        the per-bar MFE/MAE trajectory, the terminal P&L, the bar at which
 *        the trade exited, the reason it exited, and the originating
 *        pattern's identity and direction.
 *
 * Records are created via TradeTrajectoryRecord's constructor, which
 * validates internal invariants. They are immutable once constructed —
 * there are no setters.
 *
 * Records are accumulated into per-direction pools (TrajectoryPool). The
 * pool is also immutable from the public perspective; the TrajectoryExtractor
 * is granted privileged access via friendship so it can append records
 * during construction without exposing append() in the public API.
 */

#ifndef __TRADE_TRAJECTORY_RECORD_H
#define __TRADE_TRAJECTORY_RECORD_H 1

#include <string>
#include <vector>
#include <cstdint>
#include <stdexcept>
#include <utility>

#include "ExcursionTrajectory.h"
#include "number.h"

namespace palholdinganalysis
{
  using Decimal = num::DefaultNumber;

  // Forward declaration: the extractor needs friend access to TrajectoryPool
  // so it can append records during the extraction loop.
  class TrajectoryExtractor;

  /**
   * @brief Why a trade exited.
   *
   * The decay analysis treats time-stopped trades as the conditioning
   * subset for the conditional expected P&L curve. PT and SL exits are
   * informative for context but do not contribute to "what happens at
   * bar N if still open" because they are not still open at the bars
   * after their actual exit.
   */
  enum class ExitReason
  {
    ProfitTarget,  // Exit price reached the pattern's profit target
    StopLoss,      // Exit price reached the pattern's stop loss
    TimeStop       // Exit because max holding period was reached
  };

  /**
   * @brief Convert ExitReason to a short string for CSV output.
   */
  inline const char* toString(ExitReason r)
  {
    switch (r)
    {
      case ExitReason::ProfitTarget: return "PT";
      case ExitReason::StopLoss:     return "SL";
      case ExitReason::TimeStop:     return "TS";
    }
    return "?";
  }

  /**
   * @class TradeTrajectoryRecord
   * @brief One record per closed trade.
   *
   * Construction validates the invariants:
   *   - patternHash is non-empty
   *   - trajectory is non-empty
   *   - exitBar > 0
   *   - exitBar == trajectory.size()  (trajectory length matches the bar count)
   *
   * Once constructed, the record is immutable.
   */
  class TradeTrajectoryRecord
  {
  public:
    using TrajectoryPoint = mkc_timeseries::ExcursionTrajectoryPoint<Decimal>;
    using TrajectoryVec   = std::vector<TrajectoryPoint>;

    TradeTrajectoryRecord(std::string patternHash,
                          bool isLong,
                          TrajectoryVec trajectory,
                          const Decimal& terminalPnLPercent,
                          unsigned int exitBar,
                          ExitReason exitReason)
      : mPatternHash(std::move(patternHash)),
        mIsLong(isLong),
        mTrajectory(std::move(trajectory)),
        mTerminalPnLPercent(terminalPnLPercent),
        mExitBar(exitBar),
        mExitReason(exitReason)
    {
      if (mPatternHash.empty())
        throw std::invalid_argument(
            "TradeTrajectoryRecord: patternHash must be non-empty");
      if (mTrajectory.empty())
        throw std::invalid_argument(
            "TradeTrajectoryRecord: trajectory must contain at least the entry bar");
      if (mExitBar == 0)
        throw std::invalid_argument(
            "TradeTrajectoryRecord: exitBar must be >= 1 (1-indexed)");
      if (mExitBar != mTrajectory.size())
        throw std::invalid_argument(
            "TradeTrajectoryRecord: exitBar must equal trajectory.size()");
    }

    TradeTrajectoryRecord(const TradeTrajectoryRecord&) = default;
    TradeTrajectoryRecord& operator=(const TradeTrajectoryRecord&) = default;
    TradeTrajectoryRecord(TradeTrajectoryRecord&&) = default;
    TradeTrajectoryRecord& operator=(TradeTrajectoryRecord&&) = default;

    const std::string&    getPatternHash()        const { return mPatternHash; }
    bool                  isLong()                const { return mIsLong; }
    const TrajectoryVec&  getTrajectory()         const { return mTrajectory; }
    const Decimal&        getTerminalPnLPercent() const { return mTerminalPnLPercent; }
    unsigned int          getExitBar()            const { return mExitBar; }
    ExitReason            getExitReason()         const { return mExitReason; }

  private:
    std::string    mPatternHash;
    bool           mIsLong;
    TrajectoryVec  mTrajectory;
    Decimal        mTerminalPnLPercent;
    unsigned int   mExitBar;       // 1-indexed
    ExitReason     mExitReason;
  };

  /**
   * @class TrajectoryPool
   * @brief Per-direction collection of TradeTrajectoryRecord objects.
   *
   * The pool is constructed empty and populated by the TrajectoryExtractor
   * during the extraction loop. External readers see only const access
   * (size, empty, begin/end iteration). The extractor is granted friendship
   * to allow appending records without exposing a public mutation surface.
   *
   * After extraction completes, the pool is effectively immutable from any
   * code that does not hold the TrajectoryExtractor's privileged access.
   */
  class TrajectoryPool
  {
  public:
    using RecordVec      = std::vector<TradeTrajectoryRecord>;
    using const_iterator = RecordVec::const_iterator;

    TrajectoryPool() = default;

    TrajectoryPool(const TrajectoryPool&) = default;
    TrajectoryPool& operator=(const TrajectoryPool&) = default;
    TrajectoryPool(TrajectoryPool&&) = default;
    TrajectoryPool& operator=(TrajectoryPool&&) = default;

    size_t size()  const { return mRecords.size(); }
    bool   empty() const { return mRecords.empty(); }

    const_iterator begin() const { return mRecords.begin(); }
    const_iterator end()   const { return mRecords.end(); }

    const TradeTrajectoryRecord& at(size_t index) const
    {
      if (index >= mRecords.size())
        throw std::out_of_range("TrajectoryPool::at: index out of range");
      return mRecords[index];
    }

    /**
     * Read-only access to the underlying record vector. Returned by const
     * reference so callers cannot mutate the vector through this view.
     */
    const RecordVec& getRecords() const { return mRecords; }

    /**
     * Test-only factory that constructs a populated pool from a vector of
     * already-built records. The "ForTesting" suffix is intentional: this
     * exists to enable unit tests of code that consumes a pool (notably
     * the CSV writer) without granting tests friend access to the private
     * mutation surface used by TrajectoryExtractor. Production code should
     * not call this; it should construct pools via TrajectoryExtractor.
     */
    static TrajectoryPool buildForTesting(RecordVec records)
    {
      TrajectoryPool pool;
      pool.mRecords = std::move(records);
      return pool;
    }

  private:
    // The extractor needs to call reserve() and append records during the
    // extraction loop. Granting friendship keeps the public API clean
    // (immutable from outside) while supporting incremental construction.
    friend class TrajectoryExtractor;

    void reserveCapacity(size_t n) { mRecords.reserve(n); }
    void appendRecord(TradeTrajectoryRecord r)
    {
      mRecords.push_back(std::move(r));
    }

    RecordVec mRecords;
  };

} // namespace palholdinganalysis

#endif // __TRADE_TRAJECTORY_RECORD_H