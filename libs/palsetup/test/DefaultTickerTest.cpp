// DefaultTickerTest.cpp - the default ticker for a data file (defaultTickerForFile), the one rule
// palsetup's questions and palsearch's command line both use.

#include <catch2/catch_test_macros.hpp>

#include "SetupPipeline.h"

using mkc_palsetup::defaultTickerForFile;

TEST_CASE("defaultTickerForFile: the letters at the start of the file name", "[palsetup]")
{
    CHECK(defaultTickerForFile("QQQ.txt") == "QQQ");
    CHECK(defaultTickerForFile("QQQ_daily.txt") == "QQQ");
    CHECK(defaultTickerForFile("SSO_Hourly.txt") == "SSO");
    CHECK(defaultTickerForFile("/data/sets/GLD2024.csv") == "GLD");
    CHECK(defaultTickerForFile("spy-1.txt") == "spy");          // case is kept
}

TEST_CASE("defaultTickerForFile: the whole name when it does not start with a letter", "[palsetup]")
{
    CHECK(defaultTickerForFile("1QQQ.txt") == "1QQQ");
    CHECK(defaultTickerForFile("^GSPC.txt") == "^GSPC");
    CHECK(defaultTickerForFile("\xC3\xA9tf.txt") == "\xC3\xA9tf");   // non-ASCII first byte: no letter
}
