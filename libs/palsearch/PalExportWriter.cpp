// PalExportWriter.cpp

#include "PalExportWriter.h"

#include <fstream>
#include <stdexcept>

#include "PalExportFormat.h"

namespace mkc_palsearch
{
  std::string PalExportWriter::formatDescription(const DiscoveredPattern& p)
  {
    return "{File:" + p.sourceFile +
           "  Index:" + std::to_string(p.index) +
           "  Index Date:" + p.indexDate.toString() +
           "  PL:" + pal_export::percentLongText(p) + "%" +
           "  PS:" + pal_export::percentShortText(p) + "%" +
           "  Trades:" + std::to_string(p.trades) +
           "  CL:" + std::to_string(p.maxConsecutiveLosses) + "}";
  }

  std::string PalExportWriter::formatPattern(const DiscoveredPattern& p)
  {
    p.validate();

    std::string s;
    s.reserve(512);
    s += formatDescription(p);
    s += "\n\n";

    for (std::size_t i = 0; i < p.conditions.size(); ++i)
      {
        const auto& c = p.conditions[i];
        s += (i == 0) ? "IF " : "AND ";
        s += pal_export::fieldName(c.lhs.field);
        s += " OF " + std::to_string(c.lhs.offset) + " BARS AGO > ";
        s += pal_export::fieldName(c.rhs.field);
        s += " OF " + std::to_string(c.rhs.offset) + " BARS AGO\n";
      }

    const std::string target = pal_export::formatPercentValue(p.targetPercent);
    const std::string stop = pal_export::formatPercentValue(p.stopPercent);
    if (p.side == Side::Long)
      {
        s += "THEN BUY NEXT BAR ON THE OPEN WITH\n";
        s += "PROFIT TARGET AT ENTRY PRICE + " + target + " %\n";
        s += "AND STOP LOSS AT ENTRY PRICE - " + stop + " %\n";
      }
    else
      {
        s += "THEN SELL NEXT BAR ON THE OPEN WITH\n";
        s += "PROFIT TARGET AT ENTRY PRICE - " + target + " %\n";
        s += "AND STOP LOSS AT ENTRY PRICE + " + stop + " %\n";
      }

    s += pal_export::separator();
    s += "\n \n";
    return s;
  }

  std::string PalExportWriter::formatFileHeader()
  {
    return pal_export::title() + "\n" + pal_export::separator() + "\n \n";
  }

  void PalExportWriter::write(std::ostream& out, const std::vector<DiscoveredPattern>& patterns)
  {
    out << formatFileHeader();
    for (const auto& p : patterns)
      out << formatPattern(p);
  }

  void PalExportWriter::writeFile(const std::string& path, const std::vector<DiscoveredPattern>& patterns)
  {
    std::ofstream out(path, std::ios::binary);   // binary: '\n' line endings on every platform
    if (!out)
      throw std::runtime_error("PalExportWriter: cannot open " + path + " for writing");
    write(out, patterns);
    out.flush();
    if (!out)
      throw std::runtime_error("PalExportWriter: error writing " + path);
  }
} // namespace mkc_palsearch
