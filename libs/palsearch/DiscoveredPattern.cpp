// DiscoveredPattern.cpp

#include "DiscoveredPattern.h"

#include <algorithm>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

#include "PalExportFormat.h"

namespace mkc_palsearch
{
  std::uint32_t DiscoveredPattern::delay() const
  {
    std::uint32_t d = std::numeric_limits<std::uint32_t>::max();
    for (const auto& c : conditions)
      d = std::min({d, c.lhs.offset, c.rhs.offset});
    return conditions.empty() ? 0 : d;
  }

  std::vector<PricePoint> DiscoveredPattern::points() const
  {
    std::vector<PricePoint> pts;
    for (const auto& c : conditions)
      pts.push_back(c.lhs);
    if (!conditions.empty())
      pts.push_back(conditions.back().rhs);
    return pts;
  }

  SearchMode DiscoveredPattern::searchMode() const
  {
    return classifySearchMode(points());
  }

  std::string DiscoveredPattern::fieldFamily() const
  {
    static const char kFieldChar[] = {'O', 'H', 'L', 'C'};
    const std::vector<PricePoint> pts = points();

    std::map<std::uint32_t, unsigned> fieldsPerBar;   // offset -> bit set of fields
    unsigned allFields = 0;
    for (const auto& p : pts)
      {
        const unsigned bit = 1u << static_cast<unsigned>(p.field);
        fieldsPerBar[p.offset] |= bit;
        allFields |= bit;
      }
    auto fieldString = [](unsigned set) {
      std::string s;
      for (unsigned f = 0; f < kNumPriceFields; ++f)
        if (set & (1u << f))
          s += kFieldChar[f];
      return s;
    };

    std::set<std::string> combos;
    for (const auto& kv : fieldsPerBar)
      combos.insert(fieldString(kv.second));

    std::string family = fieldString(allFields) + ":";
    bool first = true;
    for (const auto& c : combos)
      {
        if (!first)
          family += "/";
        family += c;
        first = false;
      }
    return family;
  }

  std::uint32_t DiscoveredPattern::percentLongHundredths() const
  {
    return side == Side::Long ? winPercentHundredths : 10000 - winPercentHundredths;
  }

  std::uint32_t DiscoveredPattern::percentShortHundredths() const
  {
    return side == Side::Short ? winPercentHundredths : 10000 - winPercentHundredths;
  }

  void DiscoveredPattern::validate() const
  {
    if (!pal_export::isParsableFileName(sourceFile))
      throw std::invalid_argument("DiscoveredPattern: file name '" + sourceFile +
                                  "' cannot be read by the PAL parser "
                                  "(it must be non-empty and contain no whitespace)");
    if (conditions.empty())
      throw std::invalid_argument("DiscoveredPattern: no conditions");
    for (std::size_t i = 1; i < conditions.size(); ++i)
      {
        if (conditions[i].lhs != conditions[i - 1].rhs)
          throw std::invalid_argument("DiscoveredPattern: conditions do not form a chain");
      }
    if (!(targetPercent > num::DefaultNumber(0)) || !(stopPercent > num::DefaultNumber(0)))
      throw std::invalid_argument("DiscoveredPattern: target and stop must be positive");
    if (winPercentHundredths > 10000)
      throw std::invalid_argument("DiscoveredPattern: win percentage above 100%");
  }
} // namespace mkc_palsearch
