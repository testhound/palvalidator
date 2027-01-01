#include "PermutationPowerSummary.h"

#include <algorithm>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>

namespace palvalidator::diagnostics
{
  namespace
  {
    std::optional<double> median(std::vector<double> x)
    {
      if (x.empty())
        return std::nullopt;
      std::sort(x.begin(), x.end());
      const std::size_t m = x.size() / 2;
      return x.size() % 2 == 1 ? x[m] : 0.5 * (x[m - 1] + x[m]);
    }

    std::string percent(const std::optional<double>& x)
    {
      if (!x)
        return "n/a";
      std::ostringstream os;
      os << std::fixed << std::setprecision(1) << 100.0 * *x << "%";
      return os.str();
    }

    /// A range of trade counts, lowest to highest inclusive, and its label.
    class Range
    {
    public:
      Range(std::string label, std::size_t lowest, std::size_t highest)
        : mLabel(std::move(label)), mLowest(lowest), mHighest(highest)
      {}
      const std::string& getLabel() const { return mLabel; }
      std::size_t getLowest() const { return mLowest; }
      std::size_t getHighest() const { return mHighest; }

    private:
      std::string mLabel;
      std::size_t mLowest;
      std::size_t mHighest;
    };

    const std::vector<Range>& ranges()
    {
      static const std::vector<Range> kRanges = {
        Range("below 9", 0, 8),   Range("9-11", 9, 11),   Range("12-15", 12, 15),
        Range("16-20", 16, 20),   Range("21-30", 21, 30), Range("31-50", 31, 50),
        Range("51+", 51, std::numeric_limits<std::size_t>::max())};
      return kRanges;
    }
  }

  PatternPower::PatternPower(std::size_t tradeCount, std::optional<double> perTradeEdge,
                             std::optional<double> annualizedEdge, double profitTarget)
    : mTradeCount(tradeCount), mPerTradeEdge(perTradeEdge), mAnnualizedEdge(annualizedEdge),
      mProfitTarget(profitTarget)
  {
    if (!(profitTarget > 0.0))
      throw std::invalid_argument("PatternPower: the profit target must be positive");
  }

  std::optional<double> PatternPower::getEdgeToTarget() const
  {
    if (!mPerTradeEdge)
      return std::nullopt;
    return *mPerTradeEdge / mProfitTarget;
  }

  bool PatternPower::isBeyondTarget() const
  {
    const auto ratio = getEdgeToTarget();
    return !ratio || *ratio >= 1.0;
  }

  PermutationPowerSummary::PermutationPowerSummary(std::vector<PatternPower> patterns, std::size_t untestedCount,
                                                   double alpha, double power)
    : mPatterns(std::move(patterns)), mUntestedCount(untestedCount), mAlpha(alpha), mPower(power)
  {}

  PermutationPowerSummary::Row PermutationPowerSummary::makeRow(const std::string& label, std::size_t lowest,
                                                                std::size_t highest) const
  {
    std::vector<double> perTrade, targets, ratios, annualized;
    std::size_t count = 0, beyond = 0;
    for (const auto& p : mPatterns)
      {
        if (p.getTradeCount() < lowest || p.getTradeCount() > highest)
          continue;
        ++count;
        targets.push_back(p.getProfitTarget());
        if (p.getPerTradeEdge())
          perTrade.push_back(*p.getPerTradeEdge());
        if (const auto ratio = p.getEdgeToTarget())
          ratios.push_back(*ratio);
        if (p.getAnnualizedEdge())
          annualized.push_back(*p.getAnnualizedEdge());
        beyond += p.isBeyondTarget() ? 1 : 0;
      }
    return Row(label, count, median(perTrade), median(targets), median(ratios), median(annualized), beyond);
  }

  std::vector<PermutationPowerSummary::Row> PermutationPowerSummary::getRows() const
  {
    std::vector<Row> rows;
    for (const auto& r : ranges())
      {
        Row row = makeRow(r.getLabel(), r.getLowest(), r.getHighest());
        if (row.getCount() > 0)
          rows.push_back(row);
      }
    rows.push_back(makeRow("all", 0, std::numeric_limits<std::size_t>::max()));
    return rows;
  }

  void PermutationPowerSummary::write(std::ostream& os) const
  {
    const auto flags = os.flags();
    const auto precision = os.precision();
    os << std::fixed;
    os << "=== Permutation test power by trade count ===\n";
    os << "Detectable edge: the smallest mean trade return above the shuffled-timing null that a pattern's test "
          "detects with "
       << std::setprecision(0) << 100.0 * mPower << "% power at alpha " << std::setprecision(3) << mAlpha
       << " (normal approximation from the pattern's own trades), per trade and annualized.\n";
    os << "Edge/target: the per-trade detectable edge as a share of the pattern's profit target. A mean trade return "
          "cannot exceed the target, so at 100% or more no achievable edge is detected (\"Beyond target\").\n";
    const std::size_t total = mPatterns.size() + mUntestedCount;
    os << "Tested patterns: " << mPatterns.size() << " of " << total;
    if (total > 0)
      os << " (" << std::setprecision(1) << 100.0 * static_cast<double>(mPatterns.size()) / static_cast<double>(total)
         << "%)";
    os << "; not tested: " << mUntestedCount << "\n";
    os << "  " << std::left << std::setw(10) << "Trades" << std::right << std::setw(10) << "Patterns"
       << std::setw(16) << "Edge/trade" << std::setw(12) << "Target" << std::setw(14) << "Edge/target"
       << std::setw(16) << "Edge/year" << std::setw(16) << "Beyond target" << "\n";
    for (const auto& row : getRows())
      {
        os << "  " << std::left << std::setw(10) << row.getLabel() << std::right << std::setw(10) << row.getCount()
           << std::setw(16) << percent(row.getMedianPerTradeEdge()) << std::setw(12)
           << percent(row.getMedianProfitTarget()) << std::setw(14) << percent(row.getMedianEdgeToTarget())
           << std::setw(16) << percent(row.getMedianAnnualizedEdge()) << std::setw(16)
           << row.getBeyondTargetCount() << "\n";
      }
    os << "Medians per row. Beyond target counts patterns whose edge is at or above their target, or undefined.\n";
    os.flags(flags);
    os.precision(precision);
  }
}
