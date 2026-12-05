// PalExportFormat.h
//
// Text conventions of a PAL "Code For Selected Patterns" export (DESIGN.md 3.9), shared by
// PalExportWriter (which prints them) and AstBuilder (which builds the AST values the parser
// would read from that text). Keeping them in one place is what makes the two outputs agree.

#pragma once

#include <cstdint>
#include <string>

#include "DiscoveredPattern.h"
#include "PalSearchTypes.h"
#include "number.h"

namespace mkc_palsearch
{
  namespace pal_export
  {
    /// First line of an export.
    inline const std::string& title()
    {
      static const std::string s = "Code For Selected Patterns";
      return s;
    }

    /// The separator line: 130 dashes.
    inline const std::string& separator()
    {
      static const std::string s(130, '-');
      return s;
    }

    /// Field name as printed: OPEN, HIGH, LOW, CLOSE.
    const char* fieldName(PriceField field);

    /**
     * @brief A target or stop percentage, printed exactly: the decimal value with trailing zeros
     *        (and a bare point) removed, e.g. 1.08202 -> "1.08202", 2.50 -> "2.5", 3 -> "3".
     * @throws std::invalid_argument if the value is not positive.
     */
    std::string formatPercentValue(const num::DefaultNumber& value);

    /// PL as printed: two decimals on the long side, trailing zeros trimmed on the short side.
    std::string percentLongText(const DiscoveredPattern& p);

    /// PS as printed: two decimals on the short side, trailing zeros trimmed on the long side.
    std::string percentShortText(const DiscoveredPattern& p);

    /**
     * @brief True if the existing PAL parser can read `name` as the "File:" field.
     *
     * The lexer reads the file name as one run of characters other than space, tab, CR and LF
     * (e.g. DIA_IS.txt, BRK-B_IS.txt, ^GSPC_IS.txt). An empty name or one containing those
     * characters cannot be read back.
     */
    bool isParsableFileName(const std::string& name);
  } // namespace pal_export
} // namespace mkc_palsearch
