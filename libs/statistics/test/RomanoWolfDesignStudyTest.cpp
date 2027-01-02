// RomanoWolfDesignStudyTest.cpp - the experiments of docs/studies/romano-wolf-design-study.md
// (branch 4a). Hidden: run them with
//   statistics_unit_tests "[RomanoWolfStudyE1]"   (E1 and E4: family-wise error with no edge)
//   statistics_unit_tests "[RomanoWolfStudyE1b]"  (E1 confirmed on independent null series)
//   statistics_unit_tests "[RomanoWolfStudyE2]"   (E2: power and strong control, planted edges)
// They print tables; they assert nothing about the variants (that is the study's job).
//
// The data: the 418 QQQ test patterns. Every column of the E1/E2 matrix is an N1 permutation of
// the QQQ test series, so under the null every column is exchangeable with the others, and each
// column in turn plays the real series against the rest (section 3, E1).
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <chrono>
#include <sstream>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "JointPermutationMatrix.h"
#include "NormalDistribution.h"
#include "RandomMersenne.h"
#include "Security.h"
#include "StepDownPermutationTest.h"
#include "SyntheticCache.h"
#include "TestUtils.h"

using namespace mkc_timeseries;

namespace
{
  using Matrix = JointPermutationMatrix<DecimalType>;

  /// The permutations' master seed.
  constexpr std::uint64_t kStudySeed = 0x52574445534947ull;
  /// The family-wise level.
  constexpr double kAlpha = 0.05;
  /// Columns in the E1/E2 matrix; E4 uses its first 501, 1,001 and 2,001.
  constexpr std::uint32_t kColumns = 2001;
  /// Columns that play the real series in E1.
  constexpr std::size_t kE1Experiments = 500;
  /// Columns with detail, which play the real series in E2.
  constexpr std::uint32_t kE2Experiments = 200;
  /// Columns E2 uses.
  constexpr std::size_t kE2Columns = 1001;

  /// The first columns of a matrix: E4's smaller permutation counts.
  class ColumnPrefix
  {
  public:
    ColumnPrefix(const Matrix& matrix, std::size_t columns) : mMatrix(matrix), mColumns(columns) {}
    std::size_t getPatternCount() const { return mMatrix.getPatternCount(); }
    std::size_t getColumnCount() const { return mColumns; }
    std::uint32_t getTrades(std::size_t i, std::size_t j) const { return mMatrix.getTrades(i, j); }
    double getStatistic(std::size_t i, std::size_t j, JointStatistic s) const { return mMatrix.getStatistic(i, j, s); }

  private:
    const Matrix& mMatrix;
    std::size_t mColumns;
  };

  /// One variant of the study (section 2).
  class Variant
  {
  public:
    using Runner = std::vector<double> (*)(const ColumnPrefix&, JointStatistic, std::size_t,
                                           const std::vector<std::pair<std::size_t, double>>&);
    Variant(std::string name, JointStatistic statistic, Runner runner)
      : mName(std::move(name)), mStatistic(statistic), mRunner(runner) {}
    const std::string& getName() const { return mName; }
    JointStatistic getStatistic() const { return mStatistic; }
    std::vector<double> run(const ColumnPrefix& m, std::size_t realColumn,
                            const std::vector<std::pair<std::size_t, double>>& overrides = {}) const
    {
      return mRunner(m, mStatistic, realColumn, overrides);
    }

  private:
    std::string mName;
    JointStatistic mStatistic;
    Runner mRunner;
  };

  template <class Acceptance, class Scale>
  std::vector<double> runVariant(const ColumnPrefix& m, JointStatistic statistic, std::size_t realColumn,
                                 const std::vector<std::pair<std::size_t, double>>& overrides)
  {
    return stepDownAdjustedPValues(buildStepDownValues<Acceptance, Scale>(m, statistic, realColumn, overrides));
  }

  std::vector<Variant> variants()
  {
    const auto pf = JointStatistic::kLogProfitFactor;
    const auto tlr = JointStatistic::kTotalLogReturn;
    return {
      Variant("V0 raw, lowest below min  (log PF)", pf, &runVariant<LowestBelowMinimumAcceptance, RawScale>),
      Variant("V0 raw, lowest below min  (TLR)   ", tlr, &runVariant<LowestBelowMinimumAcceptance, RawScale>),
      Variant("V1 raw, matched           (log PF)", pf, &runVariant<MatchedTradeCountAcceptance, RawScale>),
      Variant("V1 raw, matched           (TLR)   ", tlr, &runVariant<MatchedTradeCountAcceptance, RawScale>),
      Variant("V2 standardized, matched  (log PF)", pf, &runVariant<MatchedTradeCountAcceptance, StandardizedScale>),
      Variant("V2 standardized, matched  (TLR)   ", tlr, &runVariant<MatchedTradeCountAcceptance, StandardizedScale>),
      Variant("V3 trade t, matched               ", JointStatistic::kTradeTStatistic,
              &runVariant<MatchedTradeCountAcceptance, RawScale>),
      Variant("V4 min-p, matched         (log PF)", pf, &runVariant<MatchedTradeCountAcceptance, MinPScale>),
      Variant("V4 min-p, matched         (TLR)   ", tlr, &runVariant<MatchedTradeCountAcceptance, MinPScale>),
      // Added after E1 (section 7): every pattern has a value in every column.
      Variant("U2 standardized, all cells (log PF)", pf, &runVariant<AllCellsAcceptance, StandardizedScale>),
      Variant("U2 standardized, all cells (TLR)   ", tlr, &runVariant<AllCellsAcceptance, StandardizedScale>),
      Variant("U3 trade t, all cells             ", JointStatistic::kTradeTStatistic,
              &runVariant<AllCellsAcceptance, RawScale>),
      Variant("V5 stratified std, all cells (log PF)", pf, &runVariant<AllCellsAcceptance, StratifiedStandardizedScale>),
      Variant("V5 stratified std, all cells (TLR) ", tlr, &runVariant<AllCellsAcceptance, StratifiedStandardizedScale>),
      Variant("V5 stratified std, all cells (t)   ", JointStatistic::kTradeTStatistic,
              &runVariant<AllCellsAcceptance, StratifiedStandardizedScale>),
      Variant("V5 stratified std, all cells (PF any)", JointStatistic::kLogProfitFactorAnyTrades,
              &runVariant<AllCellsAcceptance, StratifiedStandardizedScale>),
      Variant("U2 standardized, all cells (PF any) ", JointStatistic::kLogProfitFactorAnyTrades,
              &runVariant<AllCellsAcceptance, StandardizedScale>),
    };
  }

  std::shared_ptr<Security<DecimalType>> qqq()
  {
    return std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Test QQQ", getRandomPriceSeries());
  }

  std::vector<std::shared_ptr<PalStrategy<DecimalType>>> allStrategies(const std::shared_ptr<Security<DecimalType>>& security)
  {
    auto portfolio = std::make_shared<Portfolio<DecimalType>>("p");
    portfolio->addSecurity(security);
    std::vector<std::shared_ptr<PalStrategy<DecimalType>>> strategies;
    const auto patterns = getRandomPricePatterns();
    for (auto it = patterns->allPatternsBegin(); it != patterns->allPatternsEnd(); ++it)
      strategies.push_back(makePalStrategy<DecimalType>("s", *it, portfolio));
    return strategies;
  }

  DateRange wholeSeries(const std::shared_ptr<Security<DecimalType>>& security)
  {
    const auto& ts = security->getTimeSeries();
    return DateRange(ts->getFirstDate(), ts->getLastDate());
  }

  /// The E1/E2 matrix: every column a permutation of QQQ, built once.
  const Matrix& studyMatrix()
  {
    static const Matrix matrix = [] {
      const auto security = qqq();
      const auto start = std::chrono::steady_clock::now();
      Matrix m(allStrategies(security), security, wholeSeries(security), kColumns, kStudySeed, false, kE2Experiments);
      const double seconds =
          std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
      std::cout << "Study matrix: " << m.getPatternCount() << " patterns x " << m.getColumnCount() << " columns in "
                << std::fixed << std::setprecision(1) << seconds << " s" << std::endl;
      return m;
    }();
    return matrix;
  }

  /// Runs body(e) for e in [0, count) on all cores.
  template <class Body>
  void parallelExperiments(std::size_t count, Body body)
  {
    const unsigned threads = std::max(1u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t)
      pool.emplace_back([&, t] {
        for (std::size_t e = t; e < count; e += threads)
          body(e);
      });
    for (auto& thread : pool)
      thread.join();
  }

  std::size_t countAtOrBelow(const std::vector<double>& p, double level)
  {
    std::size_t k = 0;
    for (double x : p)
      k += (!std::isnan(x) && x <= level + 1e-12) ? 1 : 0;
    return k;
  }

  std::size_t countTested(const std::vector<double>& p)
  {
    std::size_t k = 0;
    for (double x : p)
      k += std::isnan(x) ? 0 : 1;
    return k;
  }
}

TEST_CASE("Romano-Wolf study E1/E4: family-wise error with no edge", "[.][RomanoWolfStudyE1]")
{
  const auto& matrix = studyMatrix();
  const auto all = variants();
  std::cout << "\nE1/E4: P(any rejection at 0.05) over " << kE1Experiments
            << " columns playing the real series; binomial SE at 5% = "
            << std::setprecision(4) << std::sqrt(0.05 * 0.95 / kE1Experiments) << "\n";
  std::cout << std::left << std::setw(40) << "variant" << std::right;
  for (std::size_t columns : {501u, 1001u, 2001u})
    std::cout << std::setw(12) << ("M=" + std::to_string(columns - 1)) << std::setw(9) << "tested";
  std::cout << "\n";
  for (const auto& variant : all)
    {
      std::cout << std::left << std::setw(40) << variant.getName() << std::right << std::flush;
      for (std::size_t columns : {501u, 1001u, 2001u})
        {
          const ColumnPrefix view(matrix, columns);
          std::vector<char> anyRejected(kE1Experiments, 0);
          std::vector<std::size_t> tested(kE1Experiments, 0);
          parallelExperiments(kE1Experiments, [&](std::size_t e) {
            const auto p = variant.run(view, e);
            anyRejected[e] = countAtOrBelow(p, kAlpha) > 0 ? 1 : 0;
            tested[e] = countTested(p);
          });
          double fwer = 0.0, meanTested = 0.0;
          for (std::size_t e = 0; e < kE1Experiments; ++e)
            {
              fwer += anyRejected[e];
              meanTested += static_cast<double>(tested[e]);
            }
          std::cout << std::setw(12) << std::fixed << std::setprecision(3) << fwer / kE1Experiments << std::setw(9)
                    << std::setprecision(0) << meanTested / kE1Experiments << std::flush;
        }
      std::cout << "\n";
    }
}

TEST_CASE("Romano-Wolf study E1b: independent null series", "[.][RomanoWolfStudyE1b]")
{
  // Each "real" series is an N1 permutation of QQQ (no edge) with its own 1,000 joint permutations.
  constexpr std::size_t kSeries = 20;
  constexpr std::uint32_t kPermutations = 1000;
  const auto all = variants();
  std::vector<std::size_t> rejectedSeries(all.size(), 0);
  for (std::size_t s = 0; s < kSeries; ++s)
    {
      auto base = qqq();
      SyntheticCache<DecimalType, LogNLookupPolicy<DecimalType>, NoRounding, SyntheticNullModel::N1_MaxDestruction>
        cache(base);
      RandomMersenne rng(20270101ull + s);
      auto series = std::make_shared<OHLCTimeSeries<DecimalType>>(*cache.shuffleAndRebuild(rng)->getTimeSeries());
      auto security = std::make_shared<EquitySecurity<DecimalType>>("QQQ", "Null QQQ", series);
      const Matrix matrix(allStrategies(security), security, wholeSeries(security), kPermutations, kStudySeed + s, true);
      const ColumnPrefix view(matrix, matrix.getColumnCount());
      for (std::size_t v = 0; v < all.size(); ++v)
        rejectedSeries[v] += countAtOrBelow(all[v].run(view, 0), kAlpha) > 0 ? 1 : 0;
      std::cout << "." << std::flush;
    }
  std::cout << "\nE1b: null series with any rejection at 0.05, of " << kSeries << " (1,000 permutations each)\n";
  for (std::size_t v = 0; v < all.size(); ++v)
    std::cout << std::left << std::setw(40) << all[v].getName() << std::right << std::setw(4) << rejectedSeries[v]
              << "\n";
}

TEST_CASE("Romano-Wolf study E2: power and strong control with planted edges", "[.][RomanoWolfStudyE2]")
{
  const auto& matrix = studyMatrix();
  const ColumnPrefix view(matrix, kE2Columns);
  const auto all = variants();
  const double z = NormalDistribution::inverseNormalCdf(1.0 - kAlpha) + NormalDistribution::inverseNormalCdf(0.80);

  std::cout << "\nE2: " << kE2Experiments << " columns playing the real series, M = " << kE2Columns - 1
            << "; k patterns planted at a multiple of their detectable edge (80% power, one test at 5%)\n";
  std::cout << std::left << std::setw(40) << "variant" << std::right;
  for (std::size_t k : {1u, 5u, 20u})
    for (double mult : {1.0, 1.5, 2.0})
      {
        std::ostringstream h;
        h << "k" << k << "x" << mult;
        std::cout << std::setw(10) << h.str();
      }
  std::cout << "   (power; then FWER among unplanted)\n";

  for (const auto& variant : all)
    {
      std::cout << std::left << std::setw(40) << variant.getName() << std::right << std::flush;
      std::ostringstream fwerLine;
      for (std::size_t k : {1u, 5u, 20u})
        for (double mult : {1.0, 1.5, 2.0})
          {
            std::vector<double> power(kE2Experiments, 0.0);
            std::vector<char> falseRejection(kE2Experiments, 0);
            parallelExperiments(kE2Experiments, [&](std::size_t r) {
              // Candidates: patterns the matched design tests in this column, with a defined edge.
              std::vector<std::size_t> candidates;
              std::vector<double> edges(matrix.getPatternCount(), 0.0);
              for (std::size_t i = 0; i < matrix.getPatternCount(); ++i)
                {
                  const auto& detail = matrix.getDetail(i, r);
                  const auto& ends = detail.getClosedTradeEnds();
                  if (detail.getTrades() < 9 || ends.size() < 9)
                    continue;
                  std::vector<double> logs;
                  std::uint32_t start = 0;
                  for (auto end : ends)
                    {
                      double x = 0.0;
                      for (auto b = start; b < end; ++b)
                        x += std::log1p(detail.getBarReturns()[b]);
                      logs.push_back(x);
                      start = end;
                    }
                  double mean = 0.0, ss = 0.0;
                  for (double x : logs)
                    mean += x;
                  mean /= logs.size();
                  for (double x : logs)
                    ss += (x - mean) * (x - mean);
                  const double sd = std::sqrt(ss / (logs.size() - 1));
                  if (!(sd > 0.0))
                    continue;
                  edges[i] = z * sd / std::sqrt(static_cast<double>(logs.size()));
                  candidates.push_back(i);
                }
              std::mt19937_64 rng(kStudySeed + 1000003ull * r + 7919ull * k + static_cast<std::uint64_t>(mult * 10));
              std::shuffle(candidates.begin(), candidates.end(), rng);
              candidates.resize(std::min(k, candidates.size()));
              std::vector<char> planted(matrix.getPatternCount(), 0);
              std::vector<std::pair<std::size_t, double>> overrides;
              for (std::size_t i : candidates)
                {
                  planted[i] = 1;
                  const auto stats = JointBacktestStatistics<DecimalType>::compute(matrix.getDetail(i, r), mult * edges[i]);
                  overrides.emplace_back(i, static_cast<float>(stats.get(variant.getStatistic())));
                }
              const auto p = variant.run(view, r, overrides);
              std::size_t found = 0;
              bool falseOne = false;
              for (std::size_t i = 0; i < p.size(); ++i)
                {
                  const bool rejected = !std::isnan(p[i]) && p[i] <= kAlpha + 1e-12;
                  if (planted[i])
                    found += rejected ? 1 : 0;
                  else
                    falseOne = falseOne || rejected;
                }
              power[r] = candidates.empty() ? 0.0 : static_cast<double>(found) / candidates.size();
              falseRejection[r] = falseOne ? 1 : 0;
            });
            double meanPower = 0.0, fwer = 0.0;
            for (std::size_t r = 0; r < kE2Experiments; ++r)
              {
                meanPower += power[r];
                fwer += falseRejection[r];
              }
            std::cout << std::setw(10) << std::fixed << std::setprecision(3) << meanPower / kE2Experiments
                      << std::flush;
            fwerLine << std::setw(10) << std::fixed << std::setprecision(3) << fwer / kE2Experiments;
          }
      std::cout << "\n" << std::left << std::setw(40) << "   unplanted FWER" << std::right << fwerLine.str() << "\n";
    }
}

TEST_CASE("Romano-Wolf study: where the null maxima come from", "[.][RomanoWolfStudyDiag]")
{
  // For each null column, the tested pattern with the largest value: its trade count in that
  // column, and the 95th percentile of the column maxima (the first step's critical value).
  const auto& matrix = studyMatrix();
  const ColumnPrefix view(matrix, kE2Columns);
  const std::size_t realColumn = 0;
  auto report = [&](const char* name, auto values) {
    std::vector<double> maxima;
    std::vector<std::uint32_t> argmaxTrades;
    std::size_t tested = 0;
    for (std::size_t i = 0; i < values.getPatternCount(); ++i)
      tested += values.isTested(i) ? 1 : 0;
    for (std::size_t j = 0; j < view.getColumnCount(); ++j)
      {
        if (j == realColumn)
          continue;
        double best = -std::numeric_limits<double>::infinity();
        std::size_t arg = 0;
        for (std::size_t i = 0; i < values.getPatternCount(); ++i)
          if (values.isTested(i) && !std::isnan(values.get(i, j)) && values.get(i, j) > best)
            {
              best = values.get(i, j);
              arg = i;
            }
        maxima.push_back(best);
        argmaxTrades.push_back(matrix.getTrades(arg, j));
      }
    std::sort(maxima.begin(), maxima.end());
    std::vector<std::uint32_t> sortedTrades = argmaxTrades;
    std::sort(sortedTrades.begin(), sortedTrades.end());
    std::size_t few = 0;
    for (auto n : argmaxTrades)
      few += n < 9 ? 1 : 0;
    // Each tested pattern's real trades, for comparison.
    std::vector<std::uint32_t> realTrades;
    for (std::size_t i = 0; i < values.getPatternCount(); ++i)
      if (values.isTested(i))
        realTrades.push_back(matrix.getTrades(i, realColumn));
    std::sort(realTrades.begin(), realTrades.end());
    std::cout << std::left << std::setw(26) << name << std::right << std::fixed << std::setprecision(2)
              << "tested " << std::setw(4) << tested << "  95% of column max " << std::setw(6)
              << maxima[maxima.size() * 95 / 100] << "  trades of the max: median " << std::setw(4)
              << sortedTrades[sortedTrades.size() / 2] << ", below 9 in " << std::setw(5)
              << 100.0 * few / argmaxTrades.size() << "%  (tested patterns' median real trades "
              << realTrades[realTrades.size() / 2] << ")\n";
  };
  std::cout << "\nNull column maxima, real column 0, M = " << kE2Columns - 1 << "\n";
  report("V5 stratified (TLR)", buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(
                                    view, JointStatistic::kTotalLogReturn, realColumn));
  report("V5 stratified (t)", buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(
                                  view, JointStatistic::kTradeTStatistic, realColumn));
  report("V5 stratified (PF any)", buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(
                                       view, JointStatistic::kLogProfitFactorAnyTrades, realColumn));
  report("V5 stratified (PF, cutoff)", buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(
                                           view, JointStatistic::kLogProfitFactor, realColumn));
  report("U2 standardized (PF any)", buildStepDownValues<AllCellsAcceptance, StandardizedScale>(
                                         view, JointStatistic::kLogProfitFactorAnyTrades, realColumn));

  // How often the capped log profit factor sits at its cap (-log 0.01 = 4.605), by trade count.
  std::size_t cells[3] = {0, 0, 0}, capped[3] = {0, 0, 0};
  for (std::size_t j = 0; j < view.getColumnCount(); ++j)
    for (std::size_t i = 0; i < matrix.getPatternCount(); ++i)
      {
        const auto n = matrix.getTrades(i, j);
        const int band = n < 9 ? 0 : (n < 20 ? 1 : 2);
        ++cells[band];
        capped[band] += matrix.getStatistic(i, j, JointStatistic::kLogProfitFactorAnyTrades) > 4.5 ? 1 : 0;
      }
  std::cout << "log PF (no cutoff) above 4.5 (near its cap of 4.605): below 9 trades "
            << 100.0 * capped[0] / cells[0] << "% of " << cells[0] << " cells; 9-19 trades "
            << 100.0 * capped[1] / cells[1] << "%; 20+ " << 100.0 * capped[2] / std::max<std::size_t>(1, cells[2])
            << "%\n";
}

TEST_CASE("Romano-Wolf study: how far a planted edge moves each statistic", "[.][RomanoWolfStudyDiag]")
{
  // Over the patterns tested in real column r (r < 200), plant 1.5 x the detectable edge in one
  // pattern at a time and measure its stratified z before and after.
  const auto& matrix = studyMatrix();
  const ColumnPrefix view(matrix, kE2Columns);
  const double z = NormalDistribution::inverseNormalCdf(0.95) + NormalDistribution::inverseNormalCdf(0.80);
  for (auto statistic : {JointStatistic::kTotalLogReturn, JointStatistic::kLogProfitFactorAnyTrades,
                         JointStatistic::kLogProfitFactor, JointStatistic::kTradeTStatistic})
    {
      double sumShift = 0.0;
      std::size_t count = 0;
      for (std::size_t r = 0; r < 20; ++r)
        {
          const auto before = buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(view, statistic, r);
          for (std::size_t i = 0; i < matrix.getPatternCount(); ++i)
            {
              const auto& detail = matrix.getDetail(i, r);
              const auto& ends = detail.getClosedTradeEnds();
              if (!before.isTested(i) || ends.size() < 9)
                continue;
              std::vector<double> logs;
              std::uint32_t start = 0;
              for (auto end : ends)
                {
                  double x = 0.0;
                  for (auto b = start; b < end; ++b)
                    x += std::log1p(detail.getBarReturns()[b]);
                  logs.push_back(x);
                  start = end;
                }
              double mean = 0.0, ss = 0.0;
              for (double x : logs)
                mean += x;
              mean /= logs.size();
              for (double x : logs)
                ss += (x - mean) * (x - mean);
              const double delta = 1.5 * z * std::sqrt(ss / (logs.size() - 1)) / std::sqrt(double(logs.size()));
              const double planted =
                  static_cast<float>(JointBacktestStatistics<DecimalType>::compute(detail, delta).get(statistic));
              const auto after = buildStepDownValues<AllCellsAcceptance, StratifiedStandardizedScale>(
                  view, statistic, r, {{i, planted}});
              sumShift += after.get(i, r) - before.get(i, r);
              ++count;
            }
        }
      std::cout << "statistic " << static_cast<int>(statistic) << ": mean z shift from 1.5 x detectable edge "
                << std::fixed << std::setprecision(2) << sumShift / count << " over " << count << " plantings\n";
    }
}
