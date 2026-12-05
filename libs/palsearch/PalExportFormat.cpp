// PalExportFormat.cpp

#include "PalExportFormat.h"

#include <cstdlib>
#include <stdexcept>

#include "PalPercent.h"

namespace mkc_palsearch
{
  namespace pal_export
  {
    const char* fieldName(PriceField field)
    {
      switch (field)
        {
        case PriceField::Open:  return "OPEN";
        case PriceField::High:  return "HIGH";
        case PriceField::Low:   return "LOW";
        case PriceField::Close: return "CLOSE";
        }
      throw std::invalid_argument("pal_export::fieldName: unknown field");
    }

    std::string formatPercentValue(const num::DefaultNumber& value)
    {
      // Exact: format the scaled integer rather than going through double.
      const long long unbiased = value.getUnbiased();
      if (unbiased <= 0)
        throw std::invalid_argument("pal_export::formatPercentValue: value must be positive");

      constexpr int kDecimals = num::DefaultNumber::decimal_points;
      long long scale = 1;
      for (int i = 0; i < kDecimals; ++i)
        scale *= 10;

      std::string frac = std::to_string(unbiased % scale);
      frac.insert(0, static_cast<std::size_t>(kDecimals) - frac.size(), '0');
      while (!frac.empty() && frac.back() == '0')
        frac.pop_back();

      std::string s = std::to_string(unbiased / scale);
      if (!frac.empty())
        s += "." + frac;
      return s;
    }

    std::string percentLongText(const DiscoveredPattern& p)
    {
      return formatPalPercent(p.percentLongHundredths(), /*trimZeros=*/p.side != Side::Long);
    }

    std::string percentShortText(const DiscoveredPattern& p)
    {
      return formatPalPercent(p.percentShortHundredths(), /*trimZeros=*/p.side != Side::Short);
    }

    bool isParsableFileName(const std::string& name)
    {
      // lexer.ll, start condition FILE_NAME: [^ \t\r\n]+
      return !name.empty() && name.find_first_of(" \t\r\n") == std::string::npos;
    }
  } // namespace pal_export
} // namespace mkc_palsearch
