#include "filtering/stages/HurdleAnalysisStage.h"
#include "filtering/FilteringTypes.h"
#include "BackTester.h"
#include "PalStrategy.h"
#include <sstream>
#include <iomanip>

namespace palvalidator::filtering::stages
{
  using namespace palvalidator::filtering;
  using mkc_timeseries::DecimalConstants;

  HurdleAnalysisStage::HurdleAnalysisStage(const TradingHurdleCalculator& calc)
    : mHurdleCalculator(calc)
  {}

  HurdleAnalysisResult
  HurdleAnalysisStage::execute(const StrategyAnalysisContext& ctx, std::ostream& os) const
  {
    HurdleAnalysisResult R;

    // ── 1) Determine annualized trades λ (trades/year) ────────────────────────
    // Prefer the backtester’s estimate; do NOT assume ctx.annualizationFactor
    // is λ because the bootstrap now publishes bars/year there.
    double lambdaTradesPerYear = 0.0;
    try {
      if (ctx.backtester) {
	lambdaTradesPerYear = ctx.backtester->getEstimatedAnnualizedTrades();
      }
    } catch (...) {
      lambdaTradesPerYear = 0.0; // handled below
    }

    // Publish λ to the result struct
    Num annualizedTrades = Num(lambdaTradesPerYear);
    R.annualizedTrades = annualizedTrades;

    // ── 2) The mean round-trip cost of the strategy's trades under the cost model ──
    const auto& costModel = effectiveCostModel(ctx);
    Num meanRoundTrip = mkc_timeseries::DecimalConstants<Num>::DecimalZero;
    if (ctx.clonedStrategy)
      meanRoundTrip =
        ctx.clonedStrategy->getStrategyBroker().getClosedPositionHistory().getMeanRoundTripCost(costModel);
    R.meanRoundTripCost = meanRoundTrip;

    // ── 3) Hurdle = λ × mean round trip (DESIGN.md 9.7) ───────────────────────
    R.finalRequiredReturn = mHurdleCalculator.calculateTradingCostHurdle(annualizedTrades, meanRoundTrip);

    // ── 4) Log summary (clarify that 'annualizedTrades' is λ) ─────────────────
    os << std::fixed << std::setprecision(8)
       << "   [HurdleAnalysis] Components: "
       << "tradesPerYear(λ)=" << annualizedTrades
       << " meanRoundTrip=" << meanRoundTrip
       << " hurdle=" << R.finalRequiredReturn
       << " (" << (R.finalRequiredReturn * 100).getAsDouble() << "%)"
       << " [cost stress: the returns are already net of one round trip]\n";

    // This stage only computes the hurdle; pass/fail happens later in the pipeline.
    return R;
  }
} // namespace palvalidator::filtering::stages
