// SearchSummary.cpp

#include "SearchSummary.h"

#include <cmath>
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

    std::string holdText(std::uint32_t bars)
    {
      return bars == 0 ? std::string("none") : std::to_string(bars) + " bars";
    }

    /// One line per pattern, in export order: what the export holds, plus the nominal profit
    /// factor and the time exits.
    void writePatterns(std::ostream& out, const SideSearchResult& r)
    {
      out << "  patterns (export order; PF = nominal profit factor, DESIGN.md 3.7):\n"
          << "    " << std::left << std::setw(10) << "mode" << std::right << std::setw(6) << "Index"
          << std::setw(16) << "Index Date" << std::setw(7) << "delay" << std::setw(8) << "trades"
          << std::setw(9) << "win %" << std::setw(10) << "PF" << std::setw(5) << "CL"
          << std::setw(12) << "time exits" << "\n";
      for (const DiscoveredPattern& p : r.patterns)
        {
          std::ostringstream win, pf;
          win << p.winPercentHundredths / 100 << '.' << std::setw(2) << std::setfill('0')
              << p.winPercentHundredths % 100;
          if (std::isinf(p.profitFactor))
            pf << "inf";
          else
            pf << std::fixed << std::setprecision(3) << p.profitFactor;
          out << "    " << std::left << std::setw(10) << searchModeName(p.searchMode()) << std::right
              << std::setw(6) << p.index << std::setw(16) << p.indexDate.toString() << std::setw(7)
              << p.delay() << std::setw(8) << p.trades << std::setw(9) << win.str() << std::setw(10)
              << pf.str() << std::setw(5) << p.maxConsecutiveLosses << std::setw(12) << p.timeExits
              << "\n";
        }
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
      writePatterns(out, r);
    }
  } // namespace

  void writeSearchSummary(std::ostream& out, const SearchSummary& s)
  {
    const SearchConfiguration& c = s.config;
    // Streaming a decimal sets the fill to '0' and leaves it (decimal.h); the stream may have
    // carried one before (palsetup's [Prices] line), so the table columns set their own fill.
    out << std::setfill(' ');
    out << "PAL pattern search summary\n"
        << "data: " << s.dataFile << "\n"
        << "file name in export: " << c.sourceFile << "\n";
    if (!s.pricesLine.empty())
      out << s.pricesLine << "\n";
    if (!s.summaryFile.empty())
      out << "summary file: " << s.summaryFile << "\n";
    for (const auto& line : s.setupLines)
      out << line << "\n";
    out << ""
        << "bars: " << s.numBars << " (" << s.firstBar << " to " << s.lastBar << ")\n"
        << "catalog: " << s.catalogFile << " (" << s.catalogSource << "), FNV-1a 64 " << s.catalogHash << ", "
        << s.catalogTemplates << " templates (" << s.numTemplates << " searched)\n"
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
        << "same-day exits: " << (c.sameDayExits ? "yes" : "no") << "\n"
        << "maximum holding period: long " << holdText(c.maxHoldingPeriodLong) << ", short "
        << holdText(c.maxHoldingPeriodShort) << "\n"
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
