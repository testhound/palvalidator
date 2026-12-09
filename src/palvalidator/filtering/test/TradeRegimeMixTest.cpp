#include <catch2/catch_test_macros.hpp>
#include <map>
#include <numeric>
#include <vector>
#include <boost/date_time/gregorian/gregorian.hpp>
#include <boost/date_time/posix_time/posix_time.hpp>
#include "randutils.hpp"
#include "filtering/TradeRegimeMix.h"

using namespace palvalidator::filtering;
using boost::posix_time::ptime;

namespace
{
  ptime day(int d)
  {
    return ptime(boost::gregorian::date(2024, 1, d));
  }
}

TEST_CASE("labelTradesByEntryDate uses the entry date's label, else the prior bar's", "[TradeRegimeMix]")
{
  const std::map<ptime, int> dateToLabel{{day(3), 0}, {day(4), 2}, {day(8), 1}};

  const auto labels = meta::labelTradesByEntryDate(dateToLabel, {day(4), day(6), day(8), day(2)});

  CHECK(labels.getLabels() == std::vector<int>{2, 2, 1, 0});   // day 6 -> day 4; day 2 -> first bar
  CHECK(labels.getExactMatches() == 2);
  CHECK(labels.getFallbackMatches() == 2);
  CHECK_THROWS_AS(meta::labelTradesByEntryDate({}, {day(4)}), std::invalid_argument);
}

TEST_CASE("findThinRegime skips on a visited regime with too few trades, not on enough", "[TradeRegimeMix]")
{
  const std::vector<int> periodLabels{0, 1, 2, 2, 1, 0};

  std::vector<int> enough(30);
  for (std::size_t i = 0; i < enough.size(); ++i)
    enough[i] = static_cast<int>(i % 3);
  CHECK_FALSE(meta::findThinRegime(enough, periodLabels, 10).has_value());

  std::vector<int> thinHigh(enough);
  thinHigh.erase(thinHigh.begin() + 2);   // high: 9 trades
  const auto reason = meta::findThinRegime(thinHigh, periodLabels, 10);
  REQUIRE(reason.has_value());
  CHECK(*reason == "high-volatility regime has 9 trades, fewer than 10");

  // A regime the period visits without any trade is thin too: it is not dropped.
  const std::vector<int> noMid{0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2};
  const auto missing = meta::findThinRegime(noMid, periodLabels, 10);
  REQUIRE(missing.has_value());
  CHECK(*missing == "mid-volatility regime has 0 trades, fewer than 10");
}

TEST_CASE("allocateRegimeQuotas splits draws by weight with largest remainders", "[TradeRegimeMix]")
{
  CHECK(meta::allocateRegimeQuotas({0.2, 0.3, 0.5}, {4, 4, 4}, 10) == std::vector<std::size_t>{2, 3, 5});
  // 1.4 / 2.1 / 3.5: the one draw left over goes to the largest remainder
  CHECK(meta::allocateRegimeQuotas({0.2, 0.3, 0.5}, {4, 4, 4}, 7) == std::vector<std::size_t>{1, 2, 4});
  // A regime without trades gets nothing; the others share its weight (tie: lower regime first)
  CHECK(meta::allocateRegimeQuotas({1.0 / 3, 1.0 / 3, 1.0 / 3}, {5, 0, 5}, 9) == std::vector<std::size_t>{5, 0, 4});
  CHECK_THROWS_AS(meta::allocateRegimeQuotas({0.5, 0.5}, {1, 1, 1}, 3), std::invalid_argument);
}

TEST_CASE("TradeRegimeResampler draws each regime's quota from its own trades", "[TradeRegimeMix]")
{
  using Rng = randutils::mt19937_rng;
  // Trade value = 100 * regime + index, so a draw's regime is value / 100.
  std::vector<int> labels;
  std::vector<int> trades;
  for (int i = 0; i < 30; ++i)
    {
      labels.push_back(i % 3);
      trades.push_back(100 * (i % 3) + i);
    }
  meta::TradeRegimeResampler<int, Rng> sampler(labels, {0.2, 0.3, 0.5});
  Rng rng(17u);

  for (int rep = 0; rep < 20; ++rep)
    {
      const auto y = sampler(trades, 30, rng);
      REQUIRE(y.size() == 30);
      std::vector<std::size_t> perRegime(3, 0);
      for (int v : y)
        {
          const int regime = v / 100;
          ++perRegime[static_cast<std::size_t>(regime)];
          const auto pos = static_cast<std::size_t>(v % 100);
          CHECK(labels[pos] == regime);   // drawn from its own regime's trades
        }
      CHECK(perRegime == std::vector<std::size_t>{6, 9, 15});
    }

  CHECK(sampler.getL() == 1);
  const auto jk = sampler.jackknife(trades, [](const std::vector<int>& v) {
    return static_cast<double>(std::accumulate(v.begin(), v.end(), 0)); });
  CHECK(jk.size() == trades.size());

  CHECK_THROWS_AS(sampler(std::vector<int>(5, 0), 5, rng), std::invalid_argument);
  CHECK_THROWS_AS((meta::TradeRegimeResampler<int, Rng>({0, 3}, {0.5, 0.5})), std::invalid_argument);
}
