// PatternComparison.cpp

#include "PatternComparison.h"

#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unordered_map>

#include "AstReader.h"
#include "LogPalPattern.h"
#include "PalExportWriter.h"

namespace palfilecompare
{
  namespace
  {
    std::string referenceText(const PriceBarReference& ref)
    {
      std::string s;
      switch (ref.getReferenceType())
        {
        case PriceBarReference::OPEN:  s = "O"; break;
        case PriceBarReference::HIGH:  s = "H"; break;
        case PriceBarReference::LOW:   s = "L"; break;
        case PriceBarReference::CLOSE: s = "C"; break;
        default: s = "REF" + std::to_string(static_cast<int>(ref.getReferenceType())) + "@"; break;
        }
      return s + std::to_string(ref.getBarOffset());
    }

    /// The expression tree as text, with its shape: what operator== compares structurally.
    /// Returns false for an expression type operator== never finds equal.
    bool expressionKey(const PatternExpression* expr, std::string& out)
    {
      if (const auto* gt = dynamic_cast<const GreaterThanExpr*>(expr))
        {
          out += "(" + referenceText(*gt->getLHS()) + ">" + referenceText(*gt->getRHS()) + ")";
          return true;
        }
      if (const auto* andExpr = dynamic_cast<const AndExpr*>(expr))
        {
          out += "&(";
          if (!expressionKey(andExpr->getLHS(), out))
            return false;
          out += ",";
          if (!expressionKey(andExpr->getRHS(), out))
            return false;
          out += ")";
          return true;
        }
      return false;
    }

    void collectConditions(const PatternExpression* expr, std::vector<std::string>& out)
    {
      if (const auto* gt = dynamic_cast<const GreaterThanExpr*>(expr))
        out.push_back(referenceText(*gt->getLHS()) + ">" + referenceText(*gt->getRHS()));
      else if (const auto* andExpr = dynamic_cast<const AndExpr*>(expr))
        {
          collectConditions(andExpr->getLHS(), out);
          collectConditions(andExpr->getRHS(), out);
        }
      else
        out.push_back("?");
    }

    using Buckets = std::unordered_map<std::string, std::vector<std::size_t>>;

    Buckets bucketsOf(const std::vector<PALPatternPtr>& patterns, std::vector<std::string>& keys)
    {
      Buckets buckets;
      keys.reserve(patterns.size());
      for (std::size_t i = 0; i < patterns.size(); ++i)
        {
          keys.push_back(matchKey(*patterns[i]));
          buckets[keys.back()].push_back(i);
        }
      return buckets;
    }

    /// For each pattern, the index of the first equal pattern in the same file (itself if first).
    std::vector<std::size_t> firstCopies(const std::vector<PALPatternPtr>& patterns,
                                         const std::vector<std::string>& keys, const Buckets& buckets)
    {
      std::vector<std::size_t> first(patterns.size());
      for (std::size_t i = 0; i < patterns.size(); ++i)
        {
          first[i] = i;
          for (std::size_t j : buckets.at(keys[i]))
            {
              if (j >= i)
                break;
              if (*patterns[j] == *patterns[i])
                {
                  first[i] = first[j];
                  break;
                }
            }
        }
      return first;
    }

    /// For each pattern of `from`, the index of the first equal pattern in `in`, or npos.
    std::vector<std::size_t> matchesIn(const std::vector<PALPatternPtr>& from, const std::vector<std::string>& fromKeys,
                                       const std::vector<PALPatternPtr>& in, const Buckets& inBuckets)
    {
      std::vector<std::size_t> match(from.size(), std::string::npos);
      for (std::size_t i = 0; i < from.size(); ++i)
        {
          const auto bucket = inBuckets.find(fromKeys[i]);
          if (bucket == inBuckets.end())
            continue;
          for (std::size_t j : bucket->second)
            if (*from[i] == *in[j])
              {
                match[i] = j;
                break;
              }
        }
      return match;
    }

    std::size_t distinctCount(const std::vector<std::size_t>& firstCopy)
    {
      std::size_t n = 0;
      for (std::size_t i = 0; i < firstCopy.size(); ++i)
        if (firstCopy[i] == i)
          ++n;
      return n;
    }

    std::string percentText(std::size_t part, std::size_t whole)
    {
      if (whole == 0)
        return "n/a";
      std::ostringstream s;
      s << std::fixed << std::setprecision(2) << 100.0 * static_cast<double>(part) / static_cast<double>(whole) << "%";
      return s.str();
    }

    /// A decimal without trailing zeros: 76.19000000 -> "76.19", 24.00000000 -> "24".
    std::string decimalText(const decimal7& value)
    {
      std::ostringstream s;
      s << value;
      std::string t = s.str();
      if (t.find('.') != std::string::npos)
        {
          while (!t.empty() && t.back() == '0')
            t.pop_back();
          if (!t.empty() && t.back() == '.')
            t.pop_back();
        }
      return t;
    }

    std::string sidesText(const SideCounts& c)
    {
      return std::to_string(c.total) + " (long " + std::to_string(c.longs) + ", short " +
             std::to_string(c.shorts) + ")";
    }
  } // namespace

  std::vector<PALPatternPtr> patternsOf(const PriceActionLabSystem& system)
  {
    return std::vector<PALPatternPtr>(system.allPatternsBegin(), system.allPatternsEnd());
  }

  std::string matchKey(const PriceActionLabPattern& pattern)
  {
    std::string key = pattern.isLongPattern() ? "L|" : "S|";
    key += std::to_string(pattern.getProfitTargetAsDecimal().getUnbiased()) + "|" +
           std::to_string(pattern.getStopLossAsDecimal().getUnbiased()) + "|" +
           std::to_string(static_cast<int>(pattern.getVolatilityAttribute())) + "|" +
           std::to_string(static_cast<int>(pattern.getPortfolioAttribute())) + "|";
    const auto expr = pattern.getPatternExpression();
    if (!expr || !expressionKey(expr.get(), key))
      {
        // operator== finds no other pattern equal to this one: a key of its own.
        std::ostringstream unique;
        unique << "unique:" << static_cast<const void*>(&pattern);
        return unique.str();
      }
    return key;
  }

  ComparisonResult comparePatterns(const std::vector<PALPatternPtr>& file1,
                                   const std::vector<PALPatternPtr>& file2)
  {
    std::vector<std::string> keys1, keys2;
    const Buckets buckets1 = bucketsOf(file1, keys1);
    const Buckets buckets2 = bucketsOf(file2, keys2);

    const auto first1 = firstCopies(file1, keys1, buckets1);
    const auto first2 = firstCopies(file2, keys2, buckets2);
    const auto match1 = matchesIn(file1, keys1, file2, buckets2);
    const auto match2 = matchesIn(file2, keys2, file1, buckets1);

    ComparisonResult r;
    r.file1Distinct = distinctCount(first1);
    r.file2Distinct = distinctCount(first2);

    for (std::size_t i = 0; i < file1.size(); ++i)
      {
        const bool isLong = file1[i]->isLongPattern();
        r.file1Patterns.add(isLong);
        if (match1[i] != std::string::npos)
          {
            r.common.add(isLong);
            if (first1[i] == i)
              r.pairs.push_back(MatchedPair{file1[i], file2[match1[i]]});
          }
        else
          {
            r.uniqueToFile1.add(isLong);
            r.onlyInFile1.push_back(file1[i]);
          }
      }

    for (std::size_t j = 0; j < file2.size(); ++j)
      {
        const bool isLong = file2[j]->isLongPattern();
        r.file2Patterns.add(isLong);
        if (match2[j] != std::string::npos)
          r.file2Matched.add(isLong);
        else
          {
            r.uniqueToFile2.add(isLong);
            r.onlyInFile2.push_back(file2[j]);
          }
      }
    return r;
  }

  void printComparisonReport(std::ostream& out, const ComparisonResult& r,
                             const std::string& file1Name, const std::string& file2Name)
  {
    const std::size_t n1 = r.file1Patterns.total, n2 = r.file2Patterns.total, c = r.common.total;

    out << "\n" << std::string(80, '=') << std::endl;
    out << "PATTERN COMPARISON REPORT" << std::endl;
    out << std::string(80, '=') << std::endl;

    out << "\nSUMMARY:" << std::endl;
    out << std::string(40, '-') << std::endl;
    out << "File 1: " << file1Name << std::endl;
    out << "  Total patterns: " << n1 << std::endl;
    out << "  Distinct patterns: " << r.file1Distinct << " (duplicates: " << r.file1Duplicates() << ")"
        << std::endl;

    out << "\nFile 2: " << file2Name << std::endl;
    out << "  Total patterns: " << n2 << std::endl;
    out << "  Distinct patterns: " << r.file2Distinct << " (duplicates: " << r.file2Duplicates() << ")"
        << std::endl;

    out << "\nComparison Results:" << std::endl;
    out << "  Common patterns (exist in both files): " << c << std::endl;
    out << "  Patterns unique to file 1: " << r.uniqueToFile1.total << std::endl;
    out << "  Patterns unique to file 2: " << r.uniqueToFile2.total << std::endl;
    out << "  File 2 contains " << percentText(c, n1) << " of file 1's patterns (long "
        << percentText(r.common.longs, r.file1Patterns.longs) << ", short "
        << percentText(r.common.shorts, r.file1Patterns.shorts) << ")" << std::endl;
    out << "  File 1 contains " << percentText(r.file2Matched.total, n2) << " of file 2's patterns (long "
        << percentText(r.file2Matched.longs, r.file2Patterns.longs) << ", short "
        << percentText(r.file2Matched.shorts, r.file2Patterns.shorts) << ")" << std::endl;

    out << "\nDetailed Breakdown:" << std::endl;
    out << std::string(40, '-') << std::endl;
    out << "Common patterns:" << std::endl;
    out << "  Long patterns:  " << r.common.longs << std::endl;
    out << "  Short patterns: " << r.common.shorts << std::endl;

    out << "\nPatterns unique to file 1 (" << file1Name << "):" << std::endl;
    out << "  Long patterns:  " << r.uniqueToFile1.longs << std::endl;
    out << "  Short patterns: " << r.uniqueToFile1.shorts << std::endl;

    out << "\nPatterns unique to file 2 (" << file2Name << "):" << std::endl;
    out << "  Long patterns:  " << r.uniqueToFile2.longs << std::endl;
    out << "  Short patterns: " << r.uniqueToFile2.shorts << std::endl;

    // Overlap (the Dice coefficient) and Jaccard similarity, computed as before.
    const double totalUnique = static_cast<double>(n1 + n2);
    const double overlapPercentage = (totalUnique > 0) ? (2.0 * c / totalUnique) * 100.0 : 0.0;

    out << "\nOverlap Analysis:" << std::endl;
    out << std::string(40, '-') << std::endl;
    out << std::fixed << std::setprecision(2);
    out << "Pattern overlap: " << overlapPercentage << "%" << std::endl;
    out << "Jaccard similarity: " << std::fixed << std::setprecision(4);
    if (n1 + n2 - c > 0)
      out << static_cast<double>(c) / static_cast<double>(n1 + n2 - c) << std::endl;
    else
      out << "1.0000" << std::endl;

    out << std::string(80, '=') << std::endl;
  }

  PatternStatistics statisticsOf(const PriceActionLabPattern& pattern)
  {
    auto desc = pattern.getPatternDescription();
    if (!desc)
      throw std::invalid_argument("palfilecompare: pattern has no description");
    PatternStatistics s;
    s.trades = desc->numTrades();
    s.winPercent = pattern.isLongPattern() ? *desc->getPercentLong() : *desc->getPercentShort();
    s.consecutiveLosses = desc->numConsecutiveLosses();
    return s;
  }

  StatisticsComparison compareStatistics(const std::vector<MatchedPair>& pairs, const decimal7& winTolerance)
  {
    if (winTolerance < decimal7(0))
      throw std::invalid_argument("palfilecompare: the win % tolerance must not be negative");

    StatisticsComparison r;
    r.winTolerance = winTolerance;
    for (const auto& pair : pairs)
      {
        const PatternStatistics a = statisticsOf(*pair.file1);
        const PatternStatistics b = statisticsOf(*pair.file2);
        const decimal7 winGap = a.winPercent > b.winPercent ? a.winPercent - b.winPercent : b.winPercent - a.winPercent;

        StatisticsDifference d{pair, a.trades != b.trades, winGap > winTolerance,
                               a.consecutiveLosses != b.consecutiveLosses};
        const bool isLong = pair.file1->isLongPattern();
        if (d.trades || d.winPercent || d.consecutiveLosses)
          {
            r.disagree.add(isLong);
            r.tradesDiffer += d.trades;
            r.winPercentDiffers += d.winPercent;
            r.consecutiveLossesDiffer += d.consecutiveLosses;
            r.differences.push_back(d);
          }
        else
          r.agree.add(isLong);
      }
    return r;
  }

  void printStatisticsReport(std::ostream& out, const StatisticsComparison& s)
  {
    SideCounts compared;
    compared.total = s.agree.total + s.disagree.total;
    compared.longs = s.agree.longs + s.disagree.longs;
    compared.shorts = s.agree.shorts + s.disagree.shorts;

    out << "\nStatistics of matched patterns (Trades, win %, CL):" << std::endl;
    out << std::string(40, '-') << std::endl;
    out << "Pairs compared: " << sidesText(compared) << std::endl;
    out << "Win % tolerance: " << decimalText(s.winTolerance) << " percentage points"
        << (s.winTolerance == decimal7(0) ? " (exact)" : "") << std::endl;
    out << "Agree on all three: " << sidesText(s.agree) << std::endl;
    out << "Disagree: " << sidesText(s.disagree) << std::endl;
    out << "  Trades differ: " << s.tradesDiffer << std::endl;
    out << "  Win % differs: " << s.winPercentDiffers << std::endl;
    out << "  CL differs: " << s.consecutiveLossesDiffer << std::endl;
  }

  std::string conditionsText(const PriceActionLabPattern& pattern)
  {
    std::vector<std::string> conditions;
    if (const auto expr = pattern.getPatternExpression())
      collectConditions(expr.get(), conditions);
    std::string s;
    for (std::size_t i = 0; i < conditions.size(); ++i)
      s += (i ? " AND " : "") + conditions[i];
    return s;
  }

  void writeStatisticsDifferences(std::ostream& out, const StatisticsComparison& s)
  {
    out << "Side\tTrades1\tWin%1\tCL1\tTrades2\tWin%2\tCL2\tDiffers\tIndex1\tIndexDate1\tIndex2\tIndexDate2"
           "\tTarget\tStop\tConditions\n";
    for (const auto& d : s.differences)
      {
        const auto& p1 = *d.pair.file1;
        const auto& p2 = *d.pair.file2;
        const PatternStatistics a = statisticsOf(p1);
        const PatternStatistics b = statisticsOf(p2);

        std::string differs;
        for (const auto& [flag, name] : {std::pair<bool, const char*>{d.trades, "Trades"},
                                         {d.winPercent, "Win%"},
                                         {d.consecutiveLosses, "CL"}})
          if (flag)
            differs += (differs.empty() ? "" : ",") + std::string(name);

        out << (p1.isLongPattern() ? "Long" : "Short") << '\t'
            << a.trades << '\t' << decimalText(a.winPercent) << '\t' << a.consecutiveLosses << '\t'
            << b.trades << '\t' << decimalText(b.winPercent) << '\t' << b.consecutiveLosses << '\t'
            << differs << '\t'
            << p1.getPatternDescription()->getpatternIndex() << '\t' << p1.getPatternDescription()->getIndexDate() << '\t'
            << p2.getPatternDescription()->getpatternIndex() << '\t' << p2.getPatternDescription()->getIndexDate() << '\t'
            << decimalText(p1.getProfitTargetAsDecimal()) << '\t' << decimalText(p1.getStopLossAsDecimal()) << '\t'
            << conditionsText(p1) << '\n';
      }
  }

  WriteResult writePatternFile(const std::filesystem::path& path, const std::vector<PALPatternPtr>& patterns)
  {
    std::ofstream out(path, std::ios::binary);
    if (!out)
      throw std::runtime_error("cannot write " + path.string());

    WriteResult r;
    out << mkc_palsearch::PalExportWriter::formatFileHeader();
    for (const auto& pattern : patterns)
      {
        try
          {
            out << mkc_palsearch::PalExportWriter::formatPattern(mkc_palsearch::discoveredPatternFromAst(*pattern));
          }
        catch (const std::invalid_argument&)
          {
            try
              {
                mkc_timeseries::LogPalPattern::LogPattern(pattern, out);
              }
            catch (const std::exception& e)
              {
                throw std::runtime_error("cannot write a pattern to " + path.string() + ": " + e.what());
              }
            ++r.fallback;
          }
        ++r.written;
      }
    out.flush();
    if (!out)
      throw std::runtime_error("cannot write " + path.string());
    return r;
  }
} // namespace palfilecompare
