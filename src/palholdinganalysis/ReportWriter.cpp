// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential

#include "ReportWriter.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>

#include "DecimalConstants.h"
#include "number.h"

namespace palholdinganalysis
{
  using mkc_timeseries::DecimalConstants;

  namespace
  {
    /// Stringify a Decimal in fixed-point notation with the given precision.
    std::string fmtDecimal(const Decimal& d, int precision = 6)
    {
      std::ostringstream oss;
      oss << std::fixed << std::setprecision(precision) << num::to_double(d);
      return oss.str();
    }

    std::string fmtPercent(const Decimal& d, int precision = 4)
    {
      std::ostringstream oss;
      oss << std::fixed << std::setprecision(precision)
          << (num::to_double(d) * 100.0) << "%";
      return oss.str();
    }

    /// Format an ISO-8601 local timestamp for the report header.
    std::string nowIsoLocal()
    {
      using std::chrono::system_clock;
      auto now = system_clock::to_time_t(system_clock::now());
      std::tm tm{};
#ifdef _WIN32
      localtime_s(&tm, &now);
#else
      localtime_r(&now, &tm);
#endif
      std::ostringstream oss;
      oss << std::put_time(&tm, "%Y-%m-%d %H:%M:%S");
      return oss.str();
    }

    /// Render a decision criterion as a checkbox.
    std::string checkbox(bool ok)
    {
      return ok ? "[x]" : "[ ]";
    }

    /**
     * Render a BCa interval row in the report. We show the point estimate,
     * the appropriate one-sided or two-sided bound depending on context,
     * and the diagnostics.
     */
    std::string fmtIntervalLine(const BCaInterval& interval, bool oneSidedUpper)
    {
      std::ostringstream oss;
      oss << "point estimate = " << fmtDecimal(interval.getPointEstimate(), 6);
      if (oneSidedUpper)
      {
        // For ONE_SIDED_UPPER, lower bound is the meaningful side
        // (the interval is [lower, +inf]). The upper bound is a finite
        // placeholder per the BCa documentation.
        oss << ", one-sided lower bound = " << fmtDecimal(interval.getLowerBound(), 6);
      }
      else
      {
        oss << ", CI [" << fmtDecimal(interval.getLowerBound(), 6)
            << ", "    << fmtDecimal(interval.getUpperBound(), 6) << "]";
      }
      oss << ", z0 = " << std::fixed << std::setprecision(3) << interval.getZ0()
          << ", a = "  << fmtDecimal(interval.getAcceleration(), 4);
      if (!interval.getTransformStable())   oss << " [BCa transform near-singular]";
      if (!interval.getTransformMonotone()) oss << " [BCa transform non-monotone]";
      return oss.str();
    }

    /**
     * Write the per-direction section: decay recommendation, bootstrap
     * results, decision criteria, adoption verdict.
     */
    void writeDirectionSection(std::ofstream& out,
                               const std::string& dirLabel,
                               const DecayAnalysisResult& decay,
                               unsigned long backtestErrors,
                               const ValidationBootstrapResult& boot,
                               const DecisionCriteria& criteria,
                               unsigned int baselineHp)
    {
      out << "## " << dirLabel << " direction\n\n";

      // -- Recommendation from decay analysis --
      out << "### Phase B recommendation\n\n";
      out << "- Recommended holding period: **" << decay.getRecommendedHoldingPeriod() << "**\n";
      out << "- Baseline holding period:    " << baselineHp << "\n";
      out << "- At-boundary flag: " << (decay.isAtBoundary() ? "yes" : "no") << "\n";
      out << "- Trades analyzed: " << decay.getEligibleTradeCount();
      if (decay.getExcludedTradeCount() > 0)
        out << " (excluded " << decay.getExcludedTradeCount() << " malformed)";
      out << "\n";

      // -- Plateau-end rule diagnostics --
      out << "- Plateau reference (cond E[PnL] at bar 2): "
          << fmtPercent(decay.getPlateauReferenceValue(), 4) << "\n";
      out << "- Plateau threshold (drop signaling structural break): "
          << fmtPercent(decay.getPlateauThresholdValue(), 4) << "\n";
      if (decay.getFirstNonPositiveMarginalBar() > 0
          && decay.getFirstNonPositiveMarginalBar() != decay.getRecommendedHoldingPeriod())
      {
        out << "- Alternative rule (first non-positive marginal): HP="
            << decay.getFirstNonPositiveMarginalBar()
            << " (informational only — primary recommendation uses the "
               "plateau-end rule, which identifies the structural break "
               "rather than the resolution boundary)\n";
      }

      if (decay.isAtBoundary())
      {
        out << "\n> **Caveat:** No structural break was detected within the search "
               "range. The conditional E[PnL] either stayed near or above the "
               "reference value (rising/stable curve) or dropped only "
               "transiently. This indicates either (a) edge accumulates over "
               "the full search range — rerun with a higher `--max-hp`, or "
               "(b) the strategy benefits from a long holding period that "
               "exceeds the analysis window.\n";
      }
      out << "\n";

      // -- Resolution profile --
      // Show how quickly trades resolve relative to the recommendation.
      // Anomaly-style strategies typically resolve a large fraction of trades
      // within the first 1-3 bars; momentum strategies show slower resolution.
      {
        const double res1  = decay.getResolutionFractionAt(1);
        const double res2  = decay.getResolutionFractionAt(2);
        const double res3  = decay.getResolutionFractionAt(3);
        const double res5  = decay.getResolutionFractionAt(5);
        const double res8  = decay.getResolutionFractionAt(8);
        const double res12 = decay.getResolutionFractionAt(12);

        out << "### Resolution profile\n\n";
        out << "Cumulative fraction of trades resolved (exited PT/SL/HP) by end of bar:\n\n";
        out << "| By bar | 1 | 2 | 3 | 5 | 8 | 12 |\n";
        out << "|--------|---|---|---|---|---|----|\n";
        out << "|        | "
            << std::fixed << std::setprecision(1) << (res1  * 100.0) << "% | "
            <<                                       (res2  * 100.0) << "% | "
            <<                                       (res3  * 100.0) << "% | "
            <<                                       (res5  * 100.0) << "% | "
            <<                                       (res8  * 100.0) << "% | "
            <<                                       (res12 * 100.0) << "% |\n\n";

        // Interpretive note for fast-resolution patterns.
        if (res2 >= 0.40)
        {
          out << "> **Anomaly-style fast resolution:** "
              << std::fixed << std::setprecision(0) << (res2 * 100.0)
              << "% of trades resolved within 2 bars. This is consistent with "
                 "anomaly-based patterns, where the predicted move plays out "
                 "quickly or not at all. The plateau-end rule identifies bar "
              << decay.getRecommendedHoldingPeriod()
              << " as the structural break — the last bar before the conditional "
                 "expected P&L drops below the threshold and stays there. Trades "
                 "still open past this point are predominantly noise. Holding "
                 "shorter cuts off slow winners that would have eventually hit "
                 "PT; holding longer extends exposure with diminishing edge. "
                 "The Phase C OOS test below tells you whether this conceptual "
                 "recommendation translates to a measurable improvement in "
                 "compound growth on out-of-sample data.\n\n";
        }
        else if (res5 >= 0.50)
        {
          out << "> **Moderate-speed resolution:** "
              << std::fixed << std::setprecision(0) << (res5 * 100.0)
              << "% of trades resolved within 5 bars. This sits between the "
                 "fast-resolution (anomaly-style) and slow-resolution "
                 "(momentum-style) regimes.\n\n";
        }
        else
        {
          out << "> **Slow resolution:** Most trades take more than 5 bars to "
                 "resolve, consistent with momentum-style or trend-following "
                 "patterns where edge accumulates over multiple bars rather "
                 "than playing out immediately.\n\n";
        }
      }

      // -- Bootstrap results --
      out << "### Phase C bootstrap results\n\n";
      if (!boot.wasRun())
      {
        out << "Bootstrap was not run for this direction (paired series too short for\n"
               "stable BCa). Decision criteria cannot be evaluated.\n\n";
        if (backtestErrors > 0)
          out << "Backtest errors during validation: " << backtestErrors << "\n\n";
        return;
      }

      out << "Block length: auto-selected L = " << boot.getBlockLengthAuto()
          << " (sensitivity scan at L/2 = " << boot.getBlockLengthHalf()
          << " and 2L = " << boot.getBlockLengthDouble() << ").\n\n";

      out << "**Primary statistic: geometric mean difference (one-sided upper)**\n\n";
      out << "- L = "     << boot.getBlockLengthAuto()   << ": "
          << fmtIntervalLine(boot.getPrimaryAtAuto(),   /*oneSidedUpper*/ true) << "\n";
      out << "- L/2 = "   << boot.getBlockLengthHalf()   << ": "
          << fmtIntervalLine(boot.getPrimaryAtHalf(),   true) << "\n";
      out << "- 2L = "    << boot.getBlockLengthDouble() << ": "
          << fmtIntervalLine(boot.getPrimaryAtDouble(), true) << "\n\n";

      out << "Annualized compound-growth differential (point estimate "
             "x 252): " << fmtPercent(boot.getAnnualizedDifferential(), 4) << "\n\n";

      out << "**Supplementary statistics (two-sided)**\n\n";
      out << "- Profit factor ratio: "
          << fmtIntervalLine(boot.getProfitFactorRatio(), false) << "\n";
      out << "- Arithmetic mean diff: "
          << fmtIntervalLine(boot.getArithmeticMean(), false) << "\n\n";

      // -- Decision criteria --
      out << "### Decision criteria\n\n";
      out << "- " << checkbox(criteria.getPrimaryExcludesZero())
          << " Primary BCa CI at L_auto excludes zero (one-sided lower bound > 0)\n";
      out << "- " << checkbox(criteria.getSensitivityRobust())
          << " Same conclusion holds at L/2 and 2L (block-length robustness)\n";
      out << "- " << checkbox(criteria.getPfRatioExcludesOne())
          << " Profit factor ratio CI excludes 1.0 (cross-statistic robustness)\n";
      out << "- " << checkbox(criteria.getEffectSizeMet())
          << " Annualized differential >= 0.5% (effect size threshold)\n";
      out << "- " << checkbox(criteria.getNotAtBoundary())
          << " Phase B recommendation not at --max-hp boundary\n\n";

      // -- Verdict --
      if (criteria.isAdopted())
      {
        out << "### Verdict: **ADOPT** the recommended HP for "
            << dirLabel << " strategies.\n\n";
        out << "All five criteria hold. The candidate HP demonstrably outperforms\n"
               "the baseline on out-of-sample data with a robust statistical signal\n"
               "and a meaningful effect size.\n";
      }
      else
      {
        out << "### Verdict: **DO NOT ADOPT** for " << dirLabel << " strategies.\n\n";
        out << "At least one decision criterion failed. The current baseline HP="
            << baselineHp << " is approximately optimal for this direction on the\n"
               "out-of-sample data, or the evidence is too weak to justify changing\n"
               "the production value.\n\n"
               "A failed adoption is itself a useful finding: it quantifies the lack\n"
               "of an actionable improvement signal rather than asserting one falsely.\n";
      }

      if (backtestErrors > 0)
      {
        out << "\n> Backtest errors during validation: " << backtestErrors << "\n";
      }
      out << "\n";
    }

  } // anonymous namespace


  // ------------------------------------------------------------------
  // evaluateDecisionCriteria
  // ------------------------------------------------------------------

  DecisionCriteria evaluateDecisionCriteria(
      const DecayAnalysisResult& decay,
      const ValidationBootstrapResult& boot,
      const Decimal& effectSizeThreshold)
  {
    if (!boot.wasRun())
    {
      // All five fail when the bootstrap couldn't run.
      return DecisionCriteria(false, false, false, false, !decay.isAtBoundary());
    }

    const Decimal zero = DecimalConstants<Decimal>::DecimalZero;
    const Decimal one  = DecimalConstants<Decimal>::DecimalOne;

    // Criterion 1: Primary BCa CI at L_auto excludes zero.
    // For ONE_SIDED_UPPER intervals, "excludes zero" means the lower bound > 0.
    const bool primaryExcludesZero =
        boot.getPrimaryAtAuto().getLowerBound() > zero;

    // Criterion 2: Same conclusion at L/2 and 2L.
    const bool sensitivityRobust =
        primaryExcludesZero
        && (boot.getPrimaryAtHalf().getLowerBound()   > zero)
        && (boot.getPrimaryAtDouble().getLowerBound() > zero);

    // Criterion 3: Profit factor ratio CI excludes 1.0.
    // Two-sided interval; "excludes 1.0" means lower > 1 OR upper < 1.
    const bool pfRatioExcludesOne =
        (boot.getProfitFactorRatio().getLowerBound() > one)
        || (boot.getProfitFactorRatio().getUpperBound() < one);

    // Criterion 4: Annualized differential >= effectSizeThreshold (0.005).
    const bool effectSizeMet =
        boot.getAnnualizedDifferential() >= effectSizeThreshold;

    // Criterion 5: Phase B recommendation not at boundary.
    const bool notAtBoundary = !decay.isAtBoundary();

    return DecisionCriteria(primaryExcludesZero,
                            sensitivityRobust,
                            pfRatioExcludesOne,
                            effectSizeMet,
                            notAtBoundary);
  }


  // ------------------------------------------------------------------
  // writeReport
  // ------------------------------------------------------------------

  void writeReport(const ReportInputs& inputs, const std::string& reportPath)
  {
    std::ofstream out(reportPath);
    if (!out)
      throw std::runtime_error("writeReport: cannot open " + reportPath);

    // Effect-size threshold for criterion 4: 0.5% annualized.
    const Decimal effectSize = num::fromString<Decimal>("0.005");

    const DecisionCriteria longCriteria = evaluateDecisionCriteria(
        inputs.getLongDecay(),  inputs.getLongBootstrap(),  effectSize);
    const DecisionCriteria shortCriteria = evaluateDecisionCriteria(
        inputs.getShortDecay(), inputs.getShortBootstrap(), effectSize);

    // -- Header --
    out << "# Holding period optimization report\n\n";
    out << "**Ticker:** " << inputs.getTickerSymbol() << "  \n";
    out << "**Generated:** " << nowIsoLocal() << "  \n";
    out << "**Configuration:** `" << inputs.getConfigPath() << "`  \n\n";

    out << "## Run parameters\n\n";
    out << "- Max holding period (in-sample replay): " << inputs.getMaxHoldingPeriod() << "\n";
    out << "- Baseline holding period (OOS comparison): " << inputs.getBaselineHoldingPeriod() << "\n";
    out << "- Bootstrap resamples: " << inputs.getNumResamples() << "\n";
    out << "- Confidence level: " << inputs.getConfidenceLevel() << "\n";
    out << "- RNG seed: " << inputs.getSeed() << "\n\n";

    // -- Summary table --
    out << "## Summary\n\n";
    out << "| Direction | Recommended HP | Annualized differential | Verdict |\n";
    out << "|-----------|----------------|-------------------------|---------|\n";

    auto summaryRow = [&](const std::string& dir,
                          const DecayAnalysisResult& decay,
                          const ValidationBootstrapResult& boot,
                          const DecisionCriteria& crit) {
      out << "| " << dir << " | " << decay.getRecommendedHoldingPeriod();
      if (decay.isAtBoundary()) out << " (boundary)";
      out << " | ";
      if (boot.wasRun())
        out << fmtPercent(boot.getAnnualizedDifferential(), 4);
      else
        out << "n/a";
      out << " | " << (crit.isAdopted() ? "**ADOPT**" : "do not adopt")
          << " |\n";
    };
    summaryRow("Long",  inputs.getLongDecay(),  inputs.getLongBootstrap(),  longCriteria);
    summaryRow("Short", inputs.getShortDecay(), inputs.getShortBootstrap(), shortCriteria);
    out << "\n";

    // -- Per-direction sections --
    writeDirectionSection(out, "Long",
                          inputs.getLongDecay(),
                          inputs.getValidation().getLongBacktestErrors(),
                          inputs.getLongBootstrap(),
                          longCriteria,
                          inputs.getBaselineHoldingPeriod());

    writeDirectionSection(out, "Short",
                          inputs.getShortDecay(),
                          inputs.getValidation().getShortBacktestErrors(),
                          inputs.getShortBootstrap(),
                          shortCriteria,
                          inputs.getBaselineHoldingPeriod());

    // -- Companion artifacts --
    out << "## Companion artifacts\n\n";
    out << "All artifacts live in `" << inputs.getOutputDir() << "/`:\n\n";
    out << "- `decay_curve_long.csv` / `decay_curve_short.csv` — per-bar conditional\n"
           "  expected P&L curves with marginal P&L and standard error.\n";
    out << "- `metastrategy_returns_long.csv` / `metastrategy_returns_short.csv` — daily\n"
           "  paired baseline/candidate metastrategy return series.\n";
    out << "- `validation_long.csv` / `validation_short.csv` — bootstrap output\n"
           "  (point estimates, confidence intervals, BCa diagnostics) for every\n"
           "  statistic and block length.\n";
    out << "- `run_metadata.json` — inputs and seeds for reproducibility.\n\n";

    out << "## Methodology notes\n\n";
    out << "Phase B (decay analysis) operates on the in-sample trajectory pool extracted\n"
           "at the unconstrained holding period (`--max-hp`). The recommendation is\n"
           "derived by the **plateau-end rule**: search for the smallest bar N at which\n"
           "the conditional expected P&L drops below a threshold (default 75% of the\n"
           "bar-2 conditional E[PnL]) and stays below for a sustained number of\n"
           "consecutive bars (default 3). The recommendation is N — the last bar before\n"
           "the structural break. This identifies where edge degrades meaningfully,\n"
           "rather than the resolution boundary where a transient dip from conditioning-\n"
           "set composition might otherwise produce a misleading recommendation.\n\n";

    out << "Phase C (OOS validation) runs per-pattern backtests at both the baseline\n"
           "and recommended HPs over the OOS date range, composes per-direction daily\n"
           "metastrategy return series via equal-weight position averaging, and pairs\n"
           "the two series by date. The bootstrap then operates on the paired daily\n"
           "series.\n\n";

    out << "The primary statistic is the geometric mean difference between candidate and\n"
           "baseline daily compound growth, with a one-sided upper BCa interval testing\n"
           "the directional hypothesis that the candidate compounds faster than the\n"
           "baseline. Block length is auto-selected via the stationary block-length\n"
           "estimator on the baseline series with a max cap of 30. Sensitivity scans\n"
           "at L/2 and 2L flag block-length sensitivity; the profit factor ratio at\n"
           "L_auto provides cross-statistic robustness.\n";
  }


  // ------------------------------------------------------------------
  // writeValidationCsv
  // ------------------------------------------------------------------

  namespace
  {
    void writeBcaRow(std::ofstream& out,
                     const std::string& statLabel,
                     unsigned int blockLength,
                     const BCaInterval& interval)
    {
      out << statLabel << ','
          << blockLength << ','
          << fmtDecimal(interval.getPointEstimate(), 8) << ','
          << fmtDecimal(interval.getLowerBound(),    8) << ','
          << fmtDecimal(interval.getUpperBound(),    8) << ','
          << std::fixed << std::setprecision(6) << interval.getZ0() << ','
          << fmtDecimal(interval.getAcceleration(),  6) << ','
          << (interval.getTransformStable()   ? "true" : "false") << ','
          << (interval.getTransformMonotone() ? "true" : "false") << '\n';
    }
  }

  void writeValidationCsv(const ValidationBootstrapResult& bootstrap,
                          const std::string& csvPath)
  {
    std::ofstream out(csvPath);
    if (!out)
      throw std::runtime_error("writeValidationCsv: cannot open " + csvPath);

    out << "statistic,blockLength,pointEstimate,lowerBound,upperBound,"
           "z0,acceleration,transformStable,transformMonotone\n";

    if (!bootstrap.wasRun())
    {
      // Write a single explanatory row so the file isn't empty.
      out << "not_run,0,0,0,0,0,0,false,false\n";
      return;
    }

    writeBcaRow(out, "geomean_diff_L_auto",   bootstrap.getBlockLengthAuto(),
                bootstrap.getPrimaryAtAuto());
    writeBcaRow(out, "geomean_diff_L_half",   bootstrap.getBlockLengthHalf(),
                bootstrap.getPrimaryAtHalf());
    writeBcaRow(out, "geomean_diff_L_double", bootstrap.getBlockLengthDouble(),
                bootstrap.getPrimaryAtDouble());
    writeBcaRow(out, "pf_ratio",             bootstrap.getBlockLengthAuto(),
                bootstrap.getProfitFactorRatio());
    writeBcaRow(out, "arithmetic_mean",      bootstrap.getBlockLengthAuto(),
                bootstrap.getArithmeticMean());
  }


  // ------------------------------------------------------------------
  // writeRunMetadata
  // ------------------------------------------------------------------

  namespace
  {
    /// Minimal JSON string escaper for the few characters that matter here.
    std::string jsonEscape(const std::string& s)
    {
      std::string out;
      out.reserve(s.size() + 8);
      for (char c : s)
      {
        switch (c)
        {
          case '\\': out += "\\\\"; break;
          case '"':  out += "\\\""; break;
          case '\n': out += "\\n";  break;
          case '\r': out += "\\r";  break;
          case '\t': out += "\\t";  break;
          default:
            if (static_cast<unsigned char>(c) < 0x20)
            {
              char buf[8];
              std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
              out += buf;
            }
            else
            {
              out += c;
            }
        }
      }
      return out;
    }
  }

  void writeRunMetadata(const ReportInputs& inputs, const std::string& jsonPath)
  {
    std::ofstream out(jsonPath);
    if (!out)
      throw std::runtime_error("writeRunMetadata: cannot open " + jsonPath);

    out << "{\n";
    out << "  \"generatedAt\":           \"" << jsonEscape(nowIsoLocal())              << "\",\n";
    out << "  \"tickerSymbol\":          \"" << jsonEscape(inputs.getTickerSymbol())   << "\",\n";
    out << "  \"configPath\":            \"" << jsonEscape(inputs.getConfigPath())     << "\",\n";
    out << "  \"outputDir\":             \"" << jsonEscape(inputs.getOutputDir())      << "\",\n";
    out << "  \"maxHoldingPeriod\":      " << inputs.getMaxHoldingPeriod()          << ",\n";
    out << "  \"baselineHoldingPeriod\": " << inputs.getBaselineHoldingPeriod()     << ",\n";
    out << "  \"numResamples\":          " << inputs.getNumResamples()              << ",\n";
    out << "  \"confidenceLevel\":       " << std::fixed << std::setprecision(4)
        << inputs.getConfidenceLevel() << ",\n";
    out << "  \"seed\":                  " << inputs.getSeed()                      << ",\n";
    out << "  \"recommendedHpLong\":     " << inputs.getLongDecay().getRecommendedHoldingPeriod()  << ",\n";
    out << "  \"recommendedHpShort\":    " << inputs.getShortDecay().getRecommendedHoldingPeriod() << ",\n";
    out << "  \"longAtBoundary\":        " << (inputs.getLongDecay().isAtBoundary()  ? "true" : "false") << ",\n";
    out << "  \"shortAtBoundary\":       " << (inputs.getShortDecay().isAtBoundary() ? "true" : "false") << ",\n";
    out << "  \"longBootstrapWasRun\":   " << (inputs.getLongBootstrap().wasRun()  ? "true" : "false") << ",\n";
    out << "  \"shortBootstrapWasRun\":  " << (inputs.getShortBootstrap().wasRun() ? "true" : "false") << "\n";
    out << "}\n";
  }

} // namespace palholdinganalysis
