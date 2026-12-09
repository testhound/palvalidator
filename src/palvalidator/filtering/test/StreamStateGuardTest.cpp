#include <catch2/catch_test_macros.hpp>
#include <iomanip>
#include <sstream>
#include <boost/io/ios_state.hpp>

// The meta-strategy analyzer's regime-mix gate and block-length sensitivity check format
// numbers with std::fixed / std::setprecision / std::left and restore the caller's stream with
// boost::io::ios_all_saver. This pins down the guarantee they rely on.
TEST_CASE("ios_all_saver restores the caller's number formatting", "[MetaStrategyAnalyzer][format]")
{
  std::ostringstream os;
  os << std::setprecision(6);
  {
    const boost::io::ios_all_saver guard(os);
    os << std::left << std::fixed << std::setprecision(1) << 1.25;
  }
  os << " " << 9.21218;
  REQUIRE(os.str() == "1.2 9.21218");
  REQUIRE_FALSE(os.flags() & std::ios::fixed);
  REQUIRE_FALSE(os.flags() & std::ios::left);
  REQUIRE(os.precision() == 6);
}
