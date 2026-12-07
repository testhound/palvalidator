// PalTestSupport.h - parsing PAL text and comparing ASTs in palsearch tests.

#pragma once

#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>

#include <unistd.h>
#include <zlib.h>

#include "AstReader.h"
#include "ConditionPattern.h"
#include "DiscoveredPattern.h"
#include "IndexDate.h"
#include "PalAst.h"
#include "PalParseDriver.h"

namespace palsearch_test
{
  /// Parses a PAL export file with the existing parser; throws if parsing fails.
  inline std::shared_ptr<PriceActionLabSystem> parsePalFile(const std::string& path)
  {
    mkc_palast::PalParseDriver driver(path);
    if (driver.Parse() != 0)
      throw std::runtime_error("PAL parser failed on " + path);
    return driver.getPalStrategies();
  }

  /// Parses PAL export text (written to a temporary file) with the existing parser.
  inline std::shared_ptr<PriceActionLabSystem> parsePalText(const std::string& text)
  {
    static int counter = 0;
    const auto path = std::filesystem::temp_directory_path() /
                      ("palsearch_test_" + std::to_string(::getpid()) + "_" +
                       std::to_string(counter++) + ".txt");
    {
      std::ofstream out(path, std::ios::binary);
      out << text;
    }
    try
      {
        auto system = parsePalFile(path.string());
        std::filesystem::remove(path);
        return system;
      }
    catch (...)
      {
        std::filesystem::remove(path);
        throw;
      }
  }

  /// The DiscoveredPattern a parsed PAL pattern corresponds to (the library's AstReader).
  inline mkc_palsearch::DiscoveredPattern discoveredFromAst(const PriceActionLabPattern& ast)
  {
    return mkc_palsearch::discoveredPatternFromAst(ast);
  }

  /**
   * @brief Compares two patterns as validation would see them.
   * @return An empty string if they are the same, otherwise the first difference.
   *
   * PriceActionLabPattern::operator== compares side, target, stop, attributes and the expression
   * tree, but not the description, so the description fields and hash codes are compared too.
   */
  inline std::string astDifference(PriceActionLabPattern& a, PriceActionLabPattern& b)
  {
    if (!(a == b))
      return "operator== (side, target, stop, attributes or expression)";
    auto da = a.getPatternDescription();
    auto db = b.getPatternDescription();
    if (da->getFileName() != db->getFileName()) return "file name";
    if (da->getpatternIndex() != db->getpatternIndex()) return "Index";
    if (da->getIndexDate() != db->getIndexDate()) return "Index Date";
    if (*da->getPercentLong() != *db->getPercentLong()) return "PL";
    if (*da->getPercentShort() != *db->getPercentShort()) return "PS";
    if (da->numTrades() != db->numTrades()) return "Trades";
    if (da->numConsecutiveLosses() != db->numConsecutiveLosses()) return "CL";
    if (a.isLongPattern() != b.isLongPattern()) return "entry side";
    if (a.getMaxBarsBack() != b.getMaxBarsBack()) return "max bars back";
    if (a.getPatternExpression()->hashCode() != b.getPatternExpression()->hashCode())
      return "expression hash";
    if (da->hashCode() != db->hashCode()) return "description hash";
    if (a.getProfitTargetAsDecimal() != b.getProfitTargetAsDecimal()) return "profit target";
    if (a.getStopLossAsDecimal() != b.getStopLossAsDecimal()) return "stop loss";
    if (a.getProfitTarget()->hashCode() != b.getProfitTarget()->hashCode()) return "profit target hash";
    if (a.getStopLoss()->hashCode() != b.getStopLoss()->hashCode()) return "stop loss hash";
    if (a.hashCode() != b.hashCode()) return "pattern hash";
    return "";
  }
  /// The whole contents of a gzip file (the golden reference outputs).
  inline std::string readGzipFile(const std::string& path)
  {
    gzFile f = gzopen(path.c_str(), "rb");
    if (!f)
      throw std::runtime_error("cannot open " + path);
    std::string out;
    char buf[1 << 16];
    int n;
    while ((n = gzread(f, buf, sizeof(buf))) > 0)
      out.append(buf, static_cast<std::size_t>(n));
    gzclose(f);
    if (n < 0)
      throw std::runtime_error("cannot decompress " + path);
    return out;
  }
} // namespace palsearch_test
