// Streaming a decimal must not change the stream's formatting state, and a width set before it
// applies to the whole number (it used to leave the stream filling with '0', right-adjusted).

#include <catch2/catch_test_macros.hpp>
#include <iomanip>
#include <sstream>
#include "number.h"

using Num = num::DefaultNumber;

TEST_CASE("Streaming a decimal leaves the fill and adjustment unchanged", "[decimal][stream]")
{
    std::ostringstream out;
    out << Num("1.5") << '|' << std::setw(4) << 3 << '|';
    CHECK(out.str() == "1.50000000|   3|");
    CHECK(out.fill() == ' ');

    std::ostringstream left;
    left << std::left << Num("2") << '|' << std::setw(4) << 7 << '|';
    CHECK(left.str() == "2.00000000|7   |");
}

TEST_CASE("A width before a decimal applies to the whole number", "[decimal][stream]")
{
    std::ostringstream right;
    right << std::setw(12) << Num("1") << '|';
    CHECK(right.str() == "  1.00000000|");

    std::ostringstream left;
    left << std::left << std::setw(12) << Num("-0.25") << '|';
    CHECK(left.str() == "-0.25000000 |");

    std::ostringstream filled;
    filled << std::setfill('*') << std::setw(12) << Num("3") << '|' << std::setw(3) << 4;
    CHECK(filled.str() == "**3.00000000|**4");
}
