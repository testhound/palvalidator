#pragma once

#include "PalSetupTypes.h"
#include "TimeSeries.h"
#include "TimeFrame.h"
#include <vector>
#include <optional>
#include <iterator>

namespace mkc_palsetup
{

/**
 * @brief Finds the clean start of a series: the first bar from which prices are fine-grained and
 *        the market traded normally (CleanStartResult), and estimates a series' effective tick.
 *
 * "Quantization" is prices sitting on a grid that is coarse relative to the price: a stock
 * split-adjusted down to $0.50 still moves in whole cents, so most of its moves are 0 or 2%. Such
 * data, and thinly traded early history, would distort patterns and statistics. The analysis
 * slides a window over the series and measures five things (see findCleanStartIndex()). Used
 * through selectCleanStart().
 */
class QuantizationAnalyzer {
public:
    QuantizationAnalyzer();
    ~QuantizationAnalyzer() = default;
    
    /**
     * @brief Estimate the effective price tick from the data (not the exchange rule).
     * 
     * This infers the smallest price increment (grid step) that your stored prices
     * adhere to—useful when split-adjusted equity data was rounded to a coarse grid
     * (e.g., 2 decimals) or when futures/FX have fractional ticks.
     */
    template <typename Decimal>
    double estimateEffectiveTick(const mkc_timeseries::OHLCTimeSeries<Decimal>& series,
                                int maxDecimals = 6,
                                double integralThreshold = 0.98);

    /**
     * @brief Finds a suitable starting index for a time series to mitigate
     *        data quantization issues AND thin early-trading pathologies.
     *
     * Applies five window-level quality criteria:
     *   1. relTick           - tick / median price ratio not too coarse
     *   2. zeroFrac          - not too many close-to-close moves below one tick
     *   3. uniqueLevels      - enough distinct price levels visited
     *   4. degenerateBarFrac - not too many bars with collapsed intra-bar range (H==L)
     *   5. lowVolumeBarFrac  - not too many bars with volume below
     *                          minRelativeVolumeFloor x recent-period median volume
     *
     * Metrics 4 and 5 detect frequency-based thin-trading pathologies that the
     * close-only metrics cannot see. By using frequency (rather than strict
     * min/max checks), they correctly distinguish two failure modes:
     *
     *  - Systematic immaturity: many sub-threshold bars clustered together,
     *    indicating the symbol has not yet reached its mature trading regime.
     *    Metric fires and trim pushes past the affected region.
     *  - Isolated outliers: one or two sub-threshold bars in an otherwise-clean
     *    window, indicating mid-life quiet days within a mature regime.
     *    Metric tolerates these.
     *
     * The reference volume for metric 5 is the median of the last windowBars
     * (typically 252) volumes of the full series - the symbol's mature trading
     * baseline. minRelativeVolumeFloor defines the per-bar threshold as a
     * fraction of that reference; maxLowVolumeBarFrac caps how many bars are
     * allowed below the threshold.
     *
     * Most effective once OHL fields have been snapped to the correct historical
     * tick grid upstream (e.g., via the SecurityAttributesAwareRounding policy
     * on CSV read).
     */
    template <typename Decimal>
    CleanStartResult findCleanStartIndex(const mkc_timeseries::OHLCTimeSeries<Decimal>& series,
                                        const CleanStartConfig& cfg,
                                        std::optional<double> knownTick);

    /**
     * @brief Determines the appropriate window and buffer sizes based on time frame.
     */
    WindowParameters determineWindowParameters(mkc_timeseries::TimeFrame::Duration timeFrame, 
                                             size_t seriesTotalBars, 
                                             int intradayMinutes);

private:
    /**
     * @brief Estimates the effective price tick from a range of price data.
     * 
     * Core implementation for tick estimation. Finds the smallest power-of-ten 
     * scaling factor that makes most prices look like integers, then computes 
     * the GCD of differences between unique integer levels.
     */
    double estimateTickFromRange(std::vector<double>::const_iterator begin,
                               std::vector<double>::const_iterator end,
                               int maxDecimals = 8,
                               double integralThreshold = 0.99);
    
    /**
     * @brief Calculates the relative tick size for a window of prices.
     * 
     * Computes the median of prices and returns the ratio of tick to median price.
     * A high value indicates significant quantization.
     */
    double calculateRelativeTick(std::vector<double>& window_prices, double tick);
    
    /**
     * @brief Counts the number of unique price levels on a specified tick grid.
     * 
     * Helps ensure there is enough price variation in the window for meaningful analysis.
     * Low unique levels suggest a "stuck" or heavily quantized market.
     */
    size_t countUniquePriceLevels(const std::vector<double>& window_prices, double tick);
    
    /**
     * @brief Calculates the fraction of "zero returns" in a window.
     * 
     * A zero return is a price change smaller than or equal to one effective tick.
     * High fraction indicates price frequently not moving enough to overcome quantization.
     */
    double calculateZeroReturnFraction(const std::vector<double>& window_prices, double tick);

    /**
     * @brief Calculates the fraction of "degenerate" (zero-range) bars in a window.
     *
     * A degenerate bar is one where High and Low collapse to the same tick-grid
     * level - i.e., the bar's entire intra-bar range is below one effective tick.
     * This is the signature of a single-print or near-single-print trading day
     * and indicates thin participation regardless of how cleanly the closes
     * themselves are quantized.
     *
     * Pairs cleanly with SecurityAttributesAwareRounding: once OHL fields are
     * snapped to the correct historical grid (1/8, 1/16, or penny), H==L
     * collapse is a reliable signal. Without rounding, the (h - l) < tick
     * comparison still tolerates floating-point residue.
     */
    double calculateDegenerateBarFraction(const std::vector<double>& window_highs,
                                          const std::vector<double>& window_lows,
                                          double tick);

    /**
     * @brief Computes the fraction of bars in a window with volume below a
     *        threshold expressed as a fraction of a reference volume.
     *
     * For each bar in window_volumes, counts it as "low volume" if
     *   bar.volume < thresholdFraction * referenceVolume
     * and returns the count divided by the number of valid bars.
     *
     * The caller compares the result against maxLowVolumeBarFrac. This frequency
     * formulation tolerates rare outliers in otherwise-mature data while still
     * firing on systematically thin regions where sub-threshold bars cluster.
     *
     * The reference volume is typically the median of the symbol's last
     * windowBars volumes - its mature trading baseline. Computed once before
     * the sliding window loop and passed in.
     *
     * Edge cases:
     *  - Non-finite or non-positive referenceVolume: returns 0.0, which
     *    effectively disables the metric. Used for series without usable
     *    volume data.
     *  - Empty window: returns 1.0 (all bars are "low" by vacuous truth),
     *    failing any positive threshold.
     *  - No valid (finite, non-negative) entries: returns 1.0, conservative.
     */
    double calculateLowVolumeBarFraction(const std::vector<double>& window_volumes,
                                         double referenceVolume,
                                         double thresholdFraction);
    
    /**
     * @brief Computes intraday bars per day based on minutes per bar.
     */
    int computeIntradayBarsPerDay(int minutesPerBar);
};

// Template implementations
template <typename Decimal>
double QuantizationAnalyzer::estimateEffectiveTick(const mkc_timeseries::OHLCTimeSeries<Decimal>& series,
                                                   int maxDecimals,
                                                   double integralThreshold) {
    // Extract all valid close prices into a vector of doubles
    const auto& entries = series.getEntriesCopy();
    std::vector<double> closes;
    closes.reserve(entries.size());
    for (const auto& e : entries) {
        const double x = e.getCloseValue().getAsDouble();
        if (std::isfinite(x)) closes.push_back(x);
    }

    if (closes.size() < 2)
        return 1e-2; // Fallback for tiny series

    // Delegate to the core range-based implementation
    return estimateTickFromRange(closes.cbegin(), closes.cend(), maxDecimals, integralThreshold);
}

template <typename Decimal>
CleanStartResult QuantizationAnalyzer::findCleanStartIndex(const mkc_timeseries::OHLCTimeSeries<Decimal>& series,
                                                          const CleanStartConfig& cfg,
                                                          std::optional<double> knownTick) {
    using namespace mkc_timeseries;

    const auto entries = series.getEntriesCopy();
    const size_t n = entries.size();

    auto params = determineWindowParameters(series.getTimeFrame(), n, cfg.getIntradayMinutesPerBar());
    
    // Create adjusted config using the determined window parameters
    // This matches the original behavior: cfg.windowBars = params.windowBars
    CleanStartConfig adjustedCfg(
        params.getWindowBars(),               // windowBars from params
        params.getStabilityBufferBars(),      // stabilityBufferBars from params
        cfg.getMaxRelTick(),                  // keep original maxRelTick
        cfg.getMaxZeroFrac(),                 // keep original maxZeroFrac
        cfg.getMinUniqueLevels(),             // keep original minUniqueLevels
        cfg.getMaxDegenerateBarFrac(),        // keep original maxDegenerateBarFrac
        cfg.getMinRelativeVolumeFloor(),      // keep original minRelativeVolumeFloor
        cfg.getMaxLowVolumeBarFrac(),         // keep original maxLowVolumeBarFrac
        cfg.getIntradayMinutesPerBar()        // keep original intradayMinutesPerBar
    );
    
    if (n < static_cast<size_t>(adjustedCfg.getWindowBars())) {
        return CleanStartResult(0, 0.01, 0.0, 0.0, 0.0, 0.0, false);
    }
    
    // Extract close, high, low, and volume series into separate vectors for efficient slicing.
    // OHLCTimeSeriesEntry exposes getVolumeValue() returning a const Decimal& (parallel to
    // getCloseValue / getHighValue / getLowValue), so the .getAsDouble() conversion matches
    // the rest of the OHLC extraction.
    std::vector<double> all_closes, all_highs, all_lows, all_volumes;
    all_closes.reserve(n);
    all_highs.reserve(n);
    all_lows.reserve(n);
    all_volumes.reserve(n);
    for (const auto& entry : entries) {
        all_closes.push_back(entry.getCloseValue().getAsDouble());
        all_highs.push_back(entry.getHighValue().getAsDouble());
        all_lows.push_back(entry.getLowValue().getAsDouble());
        all_volumes.push_back(entry.getVolumeValue().getAsDouble());
    }

    const size_t W = static_cast<size_t>(adjustedCfg.getWindowBars());

    // Compute reference volume from the most recent W bars of the full series.
    // This anchors the volume-floor threshold to the symbol's mature trading
    // regime. Computed once before the sliding loop.
    double referenceVolume = 0.0;
    {
        const size_t refStart = (n > W) ? (n - W) : 0;
        std::vector<double> refVolumes;
        refVolumes.reserve(n - refStart);
        for (size_t i = refStart; i < n; ++i) {
            const double v = all_volumes[i];
            if (std::isfinite(v) && v >= 0.0)
                refVolumes.push_back(v);
        }
        if (!refVolumes.empty()) {
            const size_t m = refVolumes.size() / 2;
            std::nth_element(refVolumes.begin(), refVolumes.begin() + m, refVolumes.end());
            referenceVolume = refVolumes[m];
            if ((refVolumes.size() % 2) == 0) {
                const double prev_max = *std::max_element(refVolumes.begin(),
                                                          refVolumes.begin() + m);
                referenceVolume = 0.5 * (referenceVolume + prev_max);
            }
        }
    }

    // Slide a window across the data and test each for "cleanliness"
    for (size_t L = 0, R = W - 1; R < n; ++L, ++R) {
        auto first = all_closes.cbegin() + L;
        auto last = all_closes.cbegin() + R + 1;
        
        // 1. Determine the effective tick for this specific window
        double winTick = estimateTickFromRange(first, last);

        if (knownTick && *knownTick > 0.0)
	  {
	    // Trust the exchange tick when SecurityAttributes provides one.
            // The rounding policy upstream has already snapped OHLC to the
            // correct historical grid, so the inferred tick is reliable but
            // can be a mixed-grid GCD when a window straddles a tick-regime
            // boundary (e.g. 2001-04-09 decimalization). The known exchange
            // tick is the right scale for the participation metrics.
            winTick = *knownTick;
	  }
        
        // Materialize window slices for the per-window helpers
        std::vector<double> window_prices (first, last);
        std::vector<double> window_highs  (all_highs.cbegin()   + L, all_highs.cbegin()   + R + 1);
        std::vector<double> window_lows   (all_lows.cbegin()    + L, all_lows.cbegin()    + R + 1);
        std::vector<double> window_volumes(all_volumes.cbegin() + L, all_volumes.cbegin() + R + 1);

        // 2. Calculate the five quality metrics
        const double relTick          = calculateRelativeTick(window_prices, winTick);
        const double zeroFrac         = calculateZeroReturnFraction(window_prices, winTick);
        const size_t uniqueLevels     = countUniquePriceLevels(window_prices, winTick);
        const double degenFrac        = calculateDegenerateBarFraction(window_highs, window_lows, winTick);
        const double lowVolumeFrac    = calculateLowVolumeBarFraction(window_volumes,
                                                                      referenceVolume,
                                                                      adjustedCfg.getMinRelativeVolumeFloor());
        
        // 3. Check if the window meets all quality criteria
        const bool is_clean = (relTick        <= adjustedCfg.getMaxRelTick())                       &&
                              (zeroFrac       <= adjustedCfg.getMaxZeroFrac())                      &&
                              (static_cast<int>(uniqueLevels) >= adjustedCfg.getMinUniqueLevels())  &&
                              (degenFrac      <= adjustedCfg.getMaxDegenerateBarFrac())             &&
                              (lowVolumeFrac  <= adjustedCfg.getMaxLowVolumeBarFrac());

        if (is_clean) {
            const size_t bufferedStart = L + static_cast<size_t>(std::max(0, adjustedCfg.getStabilityBufferBars()));
            const size_t finalStartIndex = std::min(n - 1, bufferedStart);
            
            return CleanStartResult(finalStartIndex, winTick, relTick, zeroFrac,
                                    degenFrac, lowVolumeFrac, true);
        }
    }

    // No qualifying window was found
    return CleanStartResult(0, 0.01, 0.0, 0.0, 0.0, 0.0, false);
}

} // namespace mkc_palsetup
