// The PAL profitability threshold shared by setup and validation (DESIGN.md 9.1, step 9e).

#include <catch2/catch_test_macros.hpp>
#include <sstream>
#include "number.h"
#include "DecimalConstants.h"
#include "PalProfitabilityThreshold.h"

using Num = num::DefaultNumber;
using mkc_timeseries::DecimalConstants;
using mkc_timeseries::palProfitabilityThreshold;

namespace
{
std::string text(const Num& value)
{
    std::ostringstream out;
    out << value;
    return out.str();
}
}

TEST_CASE("palProfitabilityThreshold gives the values palsetup writes", "[PalProfitabilityThreshold]")
{
    // DIA long and short from the golden PAL fixtures; palsetup's details file has these.
    CHECK(text(palProfitabilityThreshold(Num("1.08202"), Num("1.394308"))) == "72.04542098");
    CHECK(text(palProfitabilityThreshold(Num("1.197429"), Num("1.211169"))) == "66.91972159");
    // Corn (dataset/C2_122AR.txt, 60/40 split) long target and stop.
    CHECK(text(palProfitabilityThreshold(Num("1.305646"), Num("1.5588358"))) == "70.48265319");
    CHECK(text(palProfitabilityThreshold(Num("1"), Num("1"))) == "66.66666667");
}

TEST_CASE("palProfitabilityThreshold uses the profit factor it is given", "[PalProfitabilityThreshold]")
{
    // 100·3 / (3 + 1) = 75; 100·1.5 / (1.5 + 0.5) = 75.
    CHECK(palProfitabilityThreshold(Num("1"), Num("1"), Num("3")) == Num("75"));
    CHECK(palProfitabilityThreshold(Num("1"), Num("2"), Num("1.5")) == Num("75"));
}

TEST_CASE("palProfitabilityThreshold differs from validation's old formula only in rounding",
          "[PalProfitabilityThreshold]")
{
    // Validation used to compute (Pf / (Pf + T/S)) * 100, which rounds the quotient to
    // 8 decimals before scaling. These are the values it produced.
    const Num pf = DecimalConstants<Num>::DecimalTwo;
    const Num hundred = DecimalConstants<Num>::DecimalOneHundred;
    const Num diaTarget("1.08202"), diaStop("1.394308");
    const Num cornTarget("1.305646"), cornStop("1.5588358");
    CHECK(text((pf / (pf + diaTarget / diaStop)) * hundred) == "72.04542100");
    CHECK(text((pf / (pf + cornTarget / cornStop)) * hundred) == "70.48265300");
}
