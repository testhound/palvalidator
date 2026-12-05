// DiscoveredPattern.cpp

#include "DiscoveredPattern.h"

#include <algorithm>
#include <limits>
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
                                  "(expected letters, digits and '_', then '.' and an extension)");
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
