// PalExportWriter.h
//
// Writes DiscoveredPatterns as a PAL "Code For Selected Patterns" export (DESIGN.md 3.9).
// The output is byte-identical to PAL's except that conditions always say BARS AGO (PAL sometimes
// writes DAYS AGO; the parser accepts both). Lines end with '\n'.
//
//   Code For Selected Patterns
//   <130 dashes>
//   <one space>
//   {File:DIA_IS.txt  Index:5  Index Date:20170215  PL:76.19%  PS:23.81%  Trades:42  CL:4}
//   <empty>
//   IF CLOSE OF 3 BARS AGO > CLOSE OF 4 BARS AGO
//   AND ...
//   THEN BUY NEXT BAR ON THE OPEN WITH
//   PROFIT TARGET AT ENTRY PRICE + 1.08202 %
//   AND STOP LOSS AT ENTRY PRICE - 1.394308 %
//   <130 dashes>
//   <one space>
//   {next pattern} ...
//
// Patterns are written in the order given. Ordering them (PAL: Index Date newest first) is the
// search's job.

#pragma once

#include <ostream>
#include <string>
#include <vector>

#include "DiscoveredPattern.h"

namespace mkc_palsearch
{
  /**
   * @brief Writes patterns as PAL's "Code For Selected Patterns" export, the text file palvalidator
   *        reads (<SYM>_IR.txt).
   *
   * The format is in the file comment above. Every value is printed through PalExportFormat.h, the
   * conventions AstBuilder uses too. The patterns are written in the order given; sort them with
   * palExportOrder() first (PatternSearchEngine already does). All functions are static.
   */
  class PalExportWriter
  {
  public:
    /// The "{File:...  CL:n}" line, without a line ending.
    static std::string formatDescription(const DiscoveredPattern& p);

    /// One pattern's block: description to separator, followed by the one-space line.
    /// @throws std::invalid_argument if p.validate() fails.
    static std::string formatPattern(const DiscoveredPattern& p);

    /// The lines before the first pattern: title, separator, one-space line.
    static std::string formatFileHeader();

    /// A complete export.
    static void write(std::ostream& out, const std::vector<DiscoveredPattern>& patterns);

    /// A complete export, written to a file.
    /// @throws std::runtime_error if the file cannot be written.
    static void writeFile(const std::string& path, const std::vector<DiscoveredPattern>& patterns);
  };
} // namespace mkc_palsearch
