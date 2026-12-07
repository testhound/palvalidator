#include "CleanStartSelection.h"

#include <sstream>
#include <stdexcept>

#include "QuantizationAnalyzer.h"
#include "SecurityAttributesFactory.h"

using namespace mkc_timeseries;

namespace mkc_palsetup
{

CleanStartSelection selectCleanStart(const SetupConfiguration& config, const OHLCTimeSeries<Num>& series)
{
    CleanStartSelection selection;

    // Determine known tick (from CLI or SecurityAttributes)
    if (config.getSecurityTick().getAsDouble() > 0)
      {
        selection.knownTick = config.getSecurityTick().getAsDouble();
      }
    else
      {
        // Try SecurityAttributesFactory if not provided via CLI
        try {
          auto attrs = getSecurityAttributes<Num>(config.getTickerSymbol());
          selection.knownTick = attrs->getTick().getAsDouble();
        } catch (const SecurityAttributesFactoryException&) {
          // attributes not found; will infer from data
        }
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
