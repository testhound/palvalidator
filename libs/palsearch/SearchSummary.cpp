// SearchSummary.cpp

#include "SearchSummary.h"

#include <iomanip>
#include <sstream>

#include "PalExportFormat.h"

namespace mkc_palsearch
{
  namespace
  {
    std::string sideText(const SideParameters& p)
    {
      std::ostringstream s;
      s << "target " << pal_export::formatPercentValue(p.targetPercent) << "%, stop "
        << pal_export::formatPercentValue(p.stopPercent) << "%, minimum profitability "
        << std::setprecision(10) << p.minProfitabilityPercent << "%";
      return s.str();
    }

    void row(std::ostream& out, const std::string& label, const SideSearchResult::Counts& c)
    {
      out << "    " << std::left << std::setw(10) << label << std::right
          << std::setw(12) << c.rankings << std::setw(14) << c.tested << std::setw(14) << c.eligible
          << std::setw(10) << c.patterns << "\n";
    }

    void writeSide(std::ostream& out, const char* name, const SideSearchResult& r)
    {
      out << name << ":\n"
          << "  rankings (candidates): " << r.rankings << "\n"
          << "  hypotheses tested: " << r.tested << "\n"
          << "  hypotheses eligible: " << r.eligible << "\n"
          << "  patterns: " << r.patterns.size() << "\n"
          << "  per search mode:\n"
          << "    " << std::left << std::setw(10) << "mode" << std::right << std::setw(12) << "rankings"
          << std::setw(14) << "tested" << std::setw(14) << "eligible" << std::setw(10) << "patterns" << "\n";
      for (const auto& [mode, c] : r.perMode)
        row(out, searchModeName(mode), c);
      out << "  per delay:\n"
          << "    " << std::left << std::setw(10) << "delay" << std::right << std::setw(12) << "rankings"
          << std::setw(14) << "tested" << std::setw(14) << "eligible" << std::setw(10) << "patterns" << "\n";
      for (std::size_t d = 0; d < r.perDelay.size(); ++d)
        row(out, std::to_string(d), r.perDelay[d]);
    }
  } // namespace

  void writeSearchSummary(std::ostream& out, const SearchSummary& s)
  {
    const SearchConfiguration& c = s.config;
    // Streaming a decimal sets the fill to '0' and leaves it (decimal.h); the stream may have
    // carried one before (palsetup's [Rounding] line), so the table columns set their own fill.
    out << std::setfill(' ');
    out << "PAL pattern search summary\n"
        << "data: " << s.dataFile << "\n"
        << "file name in export: " << c.sourceFile << "\n";
    for (const auto& line : s.setupLines)
      out << line << "\n";
    out << ""
        << "bars: " << s.numBars << " (" << s.firstBar << " to " << s.lastBar << ")\n"
        << "catalog: " << s.catalogFile << " (" << s.numTemplates << " templates searched)\n"
        << "search modes:";
    for (SearchMode m : c.searchModes)
      out << " " << searchModeName(m);
    out << "\n"
        << "candidate window: "
        << (c.candidateWindowBars == 0 ? std::string("entire in-sample history")
                                       : std::to_string(c.candidateWindowBars) + " bars")
        << "\n"
        << "maximum delay: " << c.maxDelay << "\n"
        << "delay blocking: " << mkc_palsearch::delayBlockingRuleName(c.delayBlockingRule) << "\n"
        << "exit prices: "
        << (c.exitTickSymbol ? "rounded to the " + *c.exitTickSymbol + " tick" : std::string("unrounded (PAL)"))
        << "\n"
        << "minimum trades: " << c.minTrades << "\n"
        << "maximum consecutive losers: " << c.maxConsecutiveLosers << "\n"
        << "minimum profit factor: " << (c.minProfitFactor > 0 ? std::to_string(c.minProfitFactor) : "off") << "\n"
        << "ties: skipped\n"
        << "delay policy: PAL-compatible\n";
    if (c.longSide)
      out << "long: " << sideText(*c.longSide) << "\n";
    if (c.shortSide)
      out << "short: " << sideText(*c.shortSide) << "\n";
    out << "threads: " << s.threads << "\n"
        << "runtime: " << std::fixed << std::setprecision(3) << s.seconds << " s\n";
    out.unsetf(std::ios::fixed);
    out << std::setprecision(6);

    if (s.result.longResult)
      writeSide(out, "long", *s.result.longResult);
    if (s.result.shortResult)
      writeSide(out, "short", *s.result.shortResult);
    out << "total patterns: " << s.result.numPatterns() << "\n"
        << "note: these counts are in-sample diagnostics; validation corrects for the strategies "
           "tested out-of-sample (DESIGN.md 8.8)\n";
  }
} // namespace mkc_palsearch
