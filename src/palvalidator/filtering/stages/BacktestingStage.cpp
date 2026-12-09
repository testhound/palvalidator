#include "filtering/stages/BacktestingStage.h"
#include "BackTester.h"
#include "PalStrategy.h"
#include <sstream>

namespace palvalidator::filtering::stages
{
  using namespace palvalidator::filtering;
  using mkc_timeseries::BackTester;
  using mkc_timeseries::Portfolio;
  using mkc_timeseries::Security;
  using mkc_timeseries::PalStrategy;

  void BacktestingStage::createFreshPortfolio(StrategyAnalysisContext& ctx) const
  {
    // Create a fresh portfolio for isolated backtesting
    const std::string name = ctx.strategy ? ctx.strategy->getStrategyName() + " Portfolio" : "Strategy Portfolio";
    ctx.portfolio = std::make_shared<Portfolio<Num>>(name);
    if (ctx.baseSecurity)
    {
      ctx.portfolio->addSecurity(ctx.baseSecurity);
    }
  }

  void BacktestingStage::runBacktest(StrategyAnalysisContext& ctx) const
  {
    if (!ctx.strategy)
      throw std::invalid_argument("BacktestingStage::runBacktest - null strategy");

    createFreshPortfolio(ctx);
    ctx.clonedStrategy = ctx.strategy->clone2(ctx.portfolio);
    ctx.backtester = mkc_timeseries::BackTesterFactory<Num>::backTestStrategy(ctx.clonedStrategy, ctx.timeFrame, ctx.oosDates);

    // The bar-level and trade-level returns, both net of the cost model's costs (DESIGN.md 9.7).
    // Without a model, the earlier fixed 0.10% per side with profit targets exempt.
    static const mkc_timeseries::FixedPerSideCostModel<Num> kFixedDefault(
      mkc_timeseries::DecimalConstants<Num>::DefaultEquitySlippage, true);
    const mkc_timeseries::TradeCostModel<Num>& costModel =
      ctx.costModel ? *ctx.costModel : static_cast<const mkc_timeseries::TradeCostModel<Num>&>(kFixedDefault);

    ctx.highResReturns = ctx.backtester->getAllHighResNetReturns(ctx.clonedStrategy.get(), costModel);
    ctx.tradeLevelReturns = ctx.backtester->getClosedTradeLevelNetReturns(ctx.clonedStrategy.get(), costModel);
  }


  FilterDecision BacktestingStage::execute(StrategyAnalysisContext& ctx, std::ostream& os) const
  {
    try
    {
      runBacktest(ctx);

      return FilterDecision::Pass();
    }
    catch (const std::exception& e)
    {
      os << "Warning: BacktestingStage failed for strategy '"
         << (ctx.strategy ? ctx.strategy->getStrategyName() : std::string("<unknown>"))
         << "': " << e.what() << "\n";
      return FilterDecision::Fail(FilterDecisionType::FailInsufficientData, std::string("Backtest error: ") + e.what());
    }
  }

} // namespace palvalidator::filtering::stages
