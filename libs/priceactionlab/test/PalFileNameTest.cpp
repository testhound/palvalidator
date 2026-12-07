// PalFileNameTest.cpp - the "File:" field accepts any run of non-whitespace characters.

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

#include <unistd.h>

#include "PalAst.h"
#include "PalParseDriver.h"

namespace
{
  /// Parses `text`; returns the parser's result code and the system.
  std::pair<int, std::shared_ptr<PriceActionLabSystem>> parseText(const std::string& text)
  {
    static int counter = 0;
    const auto path = std::filesystem::temp_directory_path() /
                      ("pal_file_name_test_" + std::to_string(::getpid()) + "_" +
                       std::to_string(counter++) + ".txt");
    {
      std::ofstream out(path);
      out << text;
    }
    mkc_palast::PalParseDriver driver(path.string());
    const int rc = driver.Parse();
    std::filesystem::remove(path);
    return {rc, driver.getPalStrategies()};
  }

  std::string patternWithFileField(const std::string& fileField)
  {
    return "{File" + fileField + "  Index:12  Index Date:20170215"
           "  PL:62.50%  PS:37.5%  Trades:16  CL:2}\n"
           "\n"
           "IF CLOSE OF 0 BARS AGO > CLOSE OF 1 BARS AGO\n"
           "THEN BUY NEXT BAR ON THE OPEN WITH\n"
           "PROFIT TARGET AT ENTRY PRICE + 0.25 %\n"
           "AND STOP LOSS AT ENTRY PRICE - 0.3 %\n"
           "--------------------------------------------------\n";
  }
}

TEST_CASE("File names are any non-whitespace run", "[PalParseDriver][FileName]")
{
  for (const std::string name : {"DIA_IS.txt", "BRK-B_IS.txt", "^GSPC_IS.txt", "1QQQ_IS.txt",
                                 "data/SPY_IS.txt", "C:\\data\\SPY_IS.txt", "NOEXTENSION",
                                 "ES#F_IS.txt", "a:b}.txt", "IF", "Index"})
    {
      INFO(name);
      auto [rc, system] = parseText(patternWithFileField(":" + name));
      REQUIRE(rc == 0);
      REQUIRE(system->getNumPatterns() == 1);
      REQUIRE((*system->allPatternsBegin())->getPatternDescription()->getFileName() == name);
    }
}

TEST_CASE("Whitespace around the File colon is allowed", "[PalParseDriver][FileName]")
{
  auto [rc, system] = parseText(patternWithFileField(" :  BRK-B_IS.txt"));
  REQUIRE(rc == 0);
  REQUIRE((*system->allPatternsBegin())->getPatternDescription()->getFileName() == "BRK-B_IS.txt");
}

TEST_CASE("The rest of the pattern still parses after an unusual file name", "[PalParseDriver][FileName]")
{
  auto [rc, system] = parseText(patternWithFileField(":^GSPC_IS.txt") +
                                patternWithFileField(":1QQQ_IS.txt"));
  REQUIRE(rc == 0);
  REQUIRE(system->getNumPatterns() == 2);
  auto p = *system->allPatternsBegin();
  REQUIRE(p->getpatternIndex() == 12);
  REQUIRE(p->getIndexDate() == 20170215ULL);
  REQUIRE(p->getPatternDescription()->numTrades() == 16);
}

TEST_CASE("A missing file name is a parse error", "[PalParseDriver][FileName]")
{
  REQUIRE(parseText(patternWithFileField(":")).first != 0);
}
