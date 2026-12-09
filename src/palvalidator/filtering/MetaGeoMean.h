#pragma once

#include "StatUtils.h"

/**
 * @file MetaGeoMean.h
 * @brief The geometric-mean statistics of the meta-strategy analysis (DESIGN.md 9.11).
 *
 * Every geometric mean the meta-strategy analysis computes (point estimates, the regular gate,
 * the multi-split slices, the regime-mix gate and the selection-aware gate) is taken without
 * winsorizing, as in the single-strategy stage. The library statistics winsorize by default, and
 * on the meta's position-bars (n > 100) that clips about 2% of the values per tail on every
 * series; these factories are the one place the meta analysis builds them.
 */

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      /// Whether the meta-strategy analysis winsorizes its geometric means: it does not.
      inline constexpr bool kMetaWinsorize = false;

      /**
       * @brief The geometric mean of percent returns used by the meta-strategy analysis.
       * @tparam Num Numeric type of the returns.
       * @return A GeoMeanStat that clips ruin and does not winsorize.
       */
      template <class Num>
      mkc_timeseries::GeoMeanStat<Num> makeMetaGeoMeanStat()
      {
        return mkc_timeseries::GeoMeanStat<Num>(/*clip_ruin=*/true, /*winsor_small_n=*/kMetaWinsorize);
      }

      /**
       * @brief The geometric mean of log-growth bars used by the meta-strategy's trade-level
       *        bootstraps.
       * @tparam Num Numeric type of the bars.
       * @return A GeoMeanFromLogBarsStat that does not winsorize.
       */
      template <class Num>
      mkc_timeseries::GeoMeanFromLogBarsStat<Num> makeMetaLogBarsGeoMeanStat()
      {
        return mkc_timeseries::GeoMeanFromLogBarsStat<Num>(/*winsor_small_n=*/kMetaWinsorize);
      }
    }
  }
}
