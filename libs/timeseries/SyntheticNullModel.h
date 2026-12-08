#pragma once

// SyntheticNullModel.h - how a permutation test's synthetic price series are shuffled.
//
// Every model splits each bar the same way: an inter-bar factor (open / previous close) and
// intra-bar factors (high, low and close / open, always kept together as the day's shape). The
// first bar is fixed. Only the factors' order changes, so every synthetic series has the source's
// total change (its drift). See SyntheticTimeSeries.h for the shuffle policies.

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>

namespace mkc_timeseries
{
  /**
   * @enum SyntheticNullModel
   * @brief Defines the randomization strategy used to generate the synthetic series.
   *
   * These models determine how much of the original market structure is destroyed.
   */
  enum class SyntheticNullModel
  {
    N1_MaxDestruction = 0,  // independent shuffles of gaps and intraday shapes (Masters)
    N0_PairedDay      = 1,  // shuffle day-units intact: (gap, H/L/C[, Volume]) together
    N2_BlockDays      = 2   // shuffle contiguous blocks of day-units; preserves local volatility regimes
  };

  /// The model's name, as it is spelled in the enum: "N1_MaxDestruction", ...
  inline std::string syntheticNullModelName(SyntheticNullModel model)
  {
    switch (model)
      {
      case SyntheticNullModel::N0_PairedDay:
        return "N0_PairedDay";
      case SyntheticNullModel::N2_BlockDays:
        return "N2_BlockDays";
      case SyntheticNullModel::N1_MaxDestruction:
      default:
        return "N1_MaxDestruction";
      }
  }

  /// What the model shuffles, in a few words.
  inline std::string syntheticNullModelDescription(SyntheticNullModel model)
  {
    switch (model)
      {
      case SyntheticNullModel::N0_PairedDay:
        return "whole days shuffled: each gap stays with its day's shape";
      case SyntheticNullModel::N2_BlockDays:
        return "blocks of whole days shuffled: keeps local volatility regimes";
      case SyntheticNullModel::N1_MaxDestruction:
      default:
        return "gaps and day shapes shuffled independently (Masters)";
      }
  }

  /// A model from its name (case ignored): N0, N1, N2, or the full enum name such as
  /// N0_PairedDay. Nothing for any other text.
  inline std::optional<SyntheticNullModel> parseSyntheticNullModel(const std::string& text)
  {
    std::string t = text;
    std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return std::toupper(c); });
    if (t == "N1" || t == "N1_MAXDESTRUCTION")
      return SyntheticNullModel::N1_MaxDestruction;
    if (t == "N0" || t == "N0_PAIREDDAY")
      return SyntheticNullModel::N0_PairedDay;
    if (t == "N2" || t == "N2_BLOCKDAYS")
      return SyntheticNullModel::N2_BlockDays;
    return std::nullopt;
  }
}
