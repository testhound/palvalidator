#include "CleanStartSelection.h"

#include <sstream>
#include <stdexcept>

#include "DecimalConstants.h"
#include "QuantizationAnalyzer.h"
#include "SecurityAttributesFactory.h"

using namespace mkc_timeseries;

namespace mkc_palsetup
{

CleanStartSelection selectCleanStart(const SetupConfiguration& config, const OHLCTimeSeries<Num>& series)
{
    CleanStartSelection selection;

    // The symbol's tick, if it is in SecurityAttributes.
    std::optional<Num> attributesTick;
    try {
      attributesTick = getSecurityAttributes<Num>(config.getTickerSymbol())->getTick();
    } catch (const SecurityAttributesFactoryException&) {
      // not registered
    }

    // Determine known tick (from the configuration or SecurityAttributes)
    if (config.getSecurityTick().getAsDouble() > 0)
      {
        selection.knownTick = config.getSecurityTick().getAsDouble();
        if (attributesTick && *attributesTick == config.getSecurityTick())
          selection.tickSource = "SecurityAttributes";
        else if (!attributesTick && config.getSecurityTick() == DecimalConstants<Num>::EquityTick)
          selection.tickSource = "DefaultEquityTick";
        else
          selection.tickSource = "Configured";
      }
    else if (attributesTick)
      {
        selection.knownTick = attributesTick->getAsDouble();
        selection.tickSource = "SecurityAttributes";
      }
    else
      {
        selection.tickSource = "Inferred";   // the analysis infers the tick from the data
      }

    // Find clean start index using quantization analysis
    if (config.getTimeFrame() == TimeFrame::INTRADAY && config.getIntradayMinutes() >= 1) {
      selection.trimConfig.adjustForTimeFrame(config.getTimeFrame(), series.getNumEntries(), config.getIntradayMinutes());
    }

    QuantizationAnalyzer quantAnalyzer;
    selection.cleanStart = quantAnalyzer.findCleanStartIndex(series, selection.trimConfig, selection.knownTick);

    if (!selection.cleanStart.isFound())
      {
        const CleanStartConfig& trimCfg = selection.trimConfig;
        std::ostringstream oss;
        oss << "No clean start window found for symbol '" << config.getTickerSymbol() << "'. "
            << "Bars=" << series.getNumEntries()
            << ", windowBarsTried=" << trimCfg.getWindowBars()
            << ", thresholds={maxRelTick=" << trimCfg.getMaxRelTick()
            << ", maxZeroFrac=" << trimCfg.getMaxZeroFrac()
            << ", minUniqueLevels=" << trimCfg.getMinUniqueLevels()
            << ", maxDegenerateBarFrac=" << trimCfg.getMaxDegenerateBarFrac() << "}.";
        throw std::runtime_error(oss.str());
      }
    return selection;
}

} // namespace mkc_palsetup
