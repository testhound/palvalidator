#pragma once

// BootstrapSeeding.h - seeded random streams for the bootstraps that TradingBootstrapFactory does not
// build: the meta-strategy analysis and the per-strategy regime-mix stage (DESIGN.md 8.9).
//
// Every stream comes from a CRNKey: the master seed (palvalidator::config::kDefaultCrnMasterSeed in
// palvalidator), a domain tag, an identity (the strategy, or the meta-strategy's set of patterns), the
// place in the analysis, then whatever distinguishes calls at that place (block length, slice). A BCa
// bootstrap takes the key through a CRNEngineProvider, which builds one engine per replicate, so its
// draws do not depend on the thread count or on scheduling. A component that takes a single generator
// gets one engine made from the key.

#include <algorithm>
#include <cstdint>
#include <vector>

#include "RngUtils.h"
#include "randutils.hpp"

namespace palvalidator::seeding
{
  using Engine   = randutils::mt19937_rng;
  using Provider = mkc_timeseries::rng_utils::CRNEngineProvider<Engine>;
  using Key      = mkc_timeseries::rng_utils::CRNKey;

  /// The first tag after the master seed. TradingBootstrapFactory puts a strategy hash there; these
  /// constants keep the streams below apart from the factory's.
  inline constexpr std::uint64_t kMetaStrategyDomain = 0x4d4554415f535452ull;   // "META_STR"
  inline constexpr std::uint64_t kRegimeMixDomain    = 0x5245474d49585354ull;   // "REGMIXST"

  /// The place in the meta-strategy analysis a stream is for.
  namespace MetaSite
  {
    inline constexpr std::uint64_t BOOTSTRAP_GEO          = 1;   // performBootstrapAnalysis, geometric mean
    inline constexpr std::uint64_t BOOTSTRAP_MEAN         = 2;   // performBootstrapAnalysis, arithmetic mean
    inline constexpr std::uint64_t SLICE_GEO              = 3;   // bootstrapReturnSlices (multi-split gate)
    inline constexpr std::uint64_t FUTURE_RETURNS         = 4;   // BoundFutureReturns
    inline constexpr std::uint64_t DRAWDOWN               = 5;   // BoundedDrawdowns
    inline constexpr std::uint64_t LOSING_STREAK          = 6;   // MetaLosingStreakBootstrapBound
    inline constexpr std::uint64_t SELECTION              = 7;   // MetaSelectionBootstrap
    inline constexpr std::uint64_t REGIME_MIX_STATIONARY  = 8;   // RegimeMixStressRunner, stationary
    inline constexpr std::uint64_t REGIME_MIX_FIXED       = 9;   // RegimeMixStressRunner, fixed blocks
    inline constexpr std::uint64_t REGIME_MIX_TRADE       = 10;  // trade-level regime-mix gate
    inline constexpr std::uint64_t SELECTION_OPTIMISM     = 11;  // SelectionOptimismEstimator (reported only)
  }

  /// Which regime-mix runner a per-strategy stream is for.
  namespace RegimeMixRunner
  {
    inline constexpr std::uint64_t STATIONARY = 1;
    inline constexpr std::uint64_t FIXED      = 2;
  }

  /// The trade-level and bar-level variants of a place get different streams.
  inline constexpr std::uint64_t kBarLevel   = 0;
  inline constexpr std::uint64_t kTradeLevel = 1;

  /// An identity for a set of strategies that does not depend on their order: the hashes sorted,
  /// then combined. The survivors' order can change between runs (DESIGN.md 8.9).
  inline std::uint64_t setIdentity(std::vector<std::uint64_t> hashes)
  {
    std::sort(hashes.begin(), hashes.end());
    std::uint64_t h = mkc_timeseries::rng_utils::splitmix64(static_cast<std::uint64_t>(hashes.size()));
    for (std::uint64_t v : hashes)
      h = mkc_timeseries::rng_utils::hash_combine64({h, v});
    return h;
  }

  /// One engine for a component that takes a single generator.
  inline Engine makeEngine(const Key& key)
  {
    return Provider(key).make_engine(0);
  }
}
