// ThresholdAgreementTest.cpp - palsetup's printed minimum profitability (computed in decimal<8>)
// and the value computed in double from the same target and stop (as the reference generator
// does) differ by up to 5e-8.
// This test proves, by exhaustive enumeration, that the difference cannot change any acceptance
// decision for up to 2,000 trades: for every achievable win % (100 * wins / trades), the
// AcceptanceFilter's comparison gives the same answer with either threshold.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>

#include "AcceptanceFilter.h"
#include "PalTradeSimulator.h"

using namespace mkc_palsearch;

namespace
{
  const std::string kFixtureDir = PALSEARCH_FIXTURE_DIR;
  constexpr std::uint32_t kMaxTrades = 2000;

  /// A "Name = 12.345%" or "Name = 12.345" value from a palsetup file.
  double palsetupValue(const std::string& text, const std::string& name)
  {
    const std::regex re(name + R"( = ([0-9.]+))");
    std::smatch m;
    REQUIRE(std::regex_search(text, m, re));
    return std::stod(m[1].str());
  }

  std::string readFile(const std::string& path)
  {
    std::ifstream in(path);
    REQUIRE(in.good());
    std::ostringstream s;
    s << in.rdbuf();
    return s.str();
  }

  /// The filter's win % test, as AcceptanceFilter::passes applies it.
  bool meets(double winPercent, double threshold)
  {
    return winPercent >= threshold - AcceptanceFilter::kTolerance;
  }
}

TEST_CASE("palsetup's and the recomputed threshold accept exactly the same win percentages",
          "[AcceptanceFilter][fixture]")
{
  for (const char* market : {"DIA", "UNG"})
    {
      const std::string text = readFile(kFixtureDir + "/" + market + "_palsetup.txt");
      for (const char* side : {"Long", "Short"})
        {
          DYNAMIC_SECTION(market << " " << side)
          {
            const double palsetup = palsetupValue(text, std::string(side) + " Profitability");
            const double target = palsetupValue(text, std::string(side) + " Profit Target");
            const double stop = palsetupValue(text, std::string(side) + " Stop");
            const double recomputed = profitabilityThreshold(target, stop);

            INFO("palsetup " << palsetup << ", recomputed " << recomputed);
            REQUIRE(palsetup != recomputed);              // they really do differ ...
            REQUIRE(std::abs(palsetup - recomputed) < 1e-7);

            // ... but no achievable win % lies between them.
            std::uint64_t checked = 0, disagreements = 0;
            std::string firstDisagreement;
            for (std::uint32_t trades = 1; trades <= kMaxTrades; ++trades)
              {
                for (std::uint32_t wins = 0; wins <= trades; ++wins)
                  {
                    TradeStatistics s;
                    s.trades = trades;
                    s.wins = wins;
                    const double w = s.winPercent();
                    ++checked;
                    if (meets(w, palsetup) != meets(w, recomputed))
                      {
                        if (disagreements++ == 0)
                          firstDisagreement = std::to_string(wins) + "/" + std::to_string(trades);
                      }
                  }
              }
            INFO("first disagreement at " << firstDisagreement);
            REQUIRE(checked == static_cast<std::uint64_t>(kMaxTrades) * (kMaxTrades + 3) / 2);
            REQUIRE(disagreements == 0);
          }
        }
    }
}
