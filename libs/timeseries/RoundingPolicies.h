// Copyright (C) MKC Associates, LLC - All Rights Reserved
// Unauthorized copying of this file, via any medium is strictly prohibited
// Proprietary and confidential
// Written by Michael K. Collison <collison956@gmail.com>, July 2016

#ifndef MKC_ROUNDING_POLICIES_H_
#define MKC_ROUNDING_POLICIES_H_

#include <memory>
#include <utility>
#include <boost/date_time/gregorian/gregorian.hpp>
#include "number.h"
#include "DecimalConstants.h"
#include "SecurityAttributes.h"
#include "PriceTickPolicies.h"

namespace mkc_timeseries
{
  // ---------------------------------------------------------------------------
  // Rounding policies
  //
  // A RoundingPolicy<Decimal> is a type satisfying the call:
  //
  //   policy_instance.round(date, price, tick, tickDiv2) -> Decimal
  //
  // The CSV reader holds the policy as a member and invokes the call through
  // that instance. For stateless policies (NoRounding, TickRounding), `round`
  // can be a static method - C++ allows calling static methods through an
  // instance, so `mPolicy.round(...)` resolves to the static call. For
  // stateful policies (e.g. SecurityAttributesAwareRounding), `round` is a
  // non-static method that consults per-instance state.
  //
  // The original three-argument static methods - round(price, tick, tickDiv2),
  // roundHigh, and roundLow - are preserved on NoRounding and TickRounding for
  // direct callers (unit tests, other client code). The reader uses only the
  // new four-argument overload that prepends the bar's date.
  //
  // Stateful policies are constructed by the client and passed to the reader
  // via the policy-accepting constructor; the default reader constructor will
  // not compile against a non-default-constructible policy, which is the
  // intended behavior.
  // ---------------------------------------------------------------------------

  /**
   * @brief Pass-through policy. Leaves prices unchanged. Default for CSV readers.
   */
  template <class Decimal>
  struct NoRounding
  {
    // --- Original static interface - preserved for direct callers / unit tests ---

    static Decimal round(const Decimal& price,
                         const Decimal& /*tick*/,
                         const Decimal& /*tickDiv2*/)
    {
      return price;
    }

    static Decimal roundHigh(const Decimal& price,
                             const Decimal& /*tick*/,
                             const Decimal& /*tickDiv2*/)
    {
      return price;
    }

    static Decimal roundLow(const Decimal& price,
                            const Decimal& /*tick*/,
                            const Decimal& /*tickDiv2*/)
    {
      return price;
    }

    // --- New date-aware overload - used by TimeSeriesCsvReader::normalizePrice ---

    static Decimal round(const boost::gregorian::date& /*d*/,
                         const Decimal& price,
                         const Decimal& /*tick*/,
                         const Decimal& /*tickDiv2*/)
    {
      return price;
    }
  };

  /**
   * @brief Snaps a price to the nearest multiple of the reader's minimumTick.
   * Date-insensitive; the tick comes from the reader's constructor argument.
   */
  template <class Decimal>
  struct TickRounding
  {
    // --- Original static interface - preserved for direct callers / unit tests ---

    static Decimal round(const Decimal& price,
                         const Decimal& tick,
                         const Decimal& tickDiv2)
    {
      return num::Round2Tick(price, tick, tickDiv2);
    }

    static Decimal roundHigh(const Decimal& price,
                             const Decimal& tick,
                             const Decimal& /*tickDiv2*/)
    {
      return num::RoundUpToTick(price, tick);
    }

    static Decimal roundLow(const Decimal& price,
                            const Decimal& tick,
                            const Decimal& /*tickDiv2*/)
    {
      return num::RoundDownToTick(price, tick);
    }

    // --- New date-aware overload - used by TimeSeriesCsvReader::normalizePrice ---

    static Decimal round(const boost::gregorian::date& /*d*/,
                         const Decimal& price,
                         const Decimal& tick,
                         const Decimal& tickDiv2)
    {
      return num::Round2Tick(price, tick, tickDiv2);
    }
  };

  /**
   * @brief Symbol-aware rounding driven by SecurityAttributes and tick policies.
   *
   * Holds a SecurityAttributes pointer for the instrument being read. On each
   * call, computes the appropriate tick by:
   *
   *   1. Reading the base tick from SecurityAttributes (per-instrument).
   *   2. For equities only, widening for the historical fractional grid via
   *      FractionPolicy (e.g. NysePre2001Fractions).
   *   3. For equities only, applying Rule 612 sub-penny rules via SubPennyPolicy.
   *
   * The resulting tick is used with num::Round2Tick to snap the price.
   *
   * The reader's own minimumTick / tickDiv2 arguments are ignored: this policy
   * computes its own tick from the attached SecurityAttributes. The reader's
   * minimumTick is still honored elsewhere (e.g. via getTick()) for callers
   * that need it.
   *
   * Convenience aliases for the common configurations are provided below.
   *
   * @tparam FractionPolicy        Tick policy for historical equity fractions.
   * @tparam SubPennyPolicy        Tick policy for Rule 612 sub-penny rules.
   * @tparam PricesAreSplitAdjusted Forwarded to SubPennyPolicy; true for typical
   *                               dividend/split-adjusted historical series.
   */
  template <class Decimal,
            template <class> class FractionPolicy = NoFractions,
            template <class, bool> class SubPennyPolicy = Rule612SubPenny,
            bool PricesAreSplitAdjusted = true>
  class SecurityAttributesAwareRounding
  {
  public:
    explicit SecurityAttributesAwareRounding(
        std::shared_ptr<SecurityAttributes<Decimal>> attrs)
      : mAttrs(std::move(attrs))
    {}

    Decimal round(const boost::gregorian::date& d,
              const Decimal& price,
              const Decimal& /*tick*/,
              const Decimal& /*tickDiv2*/) const
{
    Decimal tick = mAttrs->getTick();
    if (mAttrs->isEquitySecurity())
    {
        Decimal widenedTick = FractionPolicy<Decimal>::apply(d, mAttrs, tick);

        // Safety: a widened fractional tick is only meaningful relative to
        // contemporaneous nominal prices. For heavily split-adjusted data
        // (e.g. NVDA, where cumulative splits push 2000-era prices below $1),
        // the widened tick can be a substantial fraction of the displayed
        // price. In that case the widening was conceptually wrong; fall back
        // to the base tick from SecurityAttributes.
        if constexpr (PricesAreSplitAdjusted) {
            const Decimal maxSafeRelTick = num::fromString<Decimal>("0.01");
            if (price > DecimalConstants<Decimal>::DecimalZero
                && (widenedTick / price) > maxSafeRelTick)
            {
                widenedTick = tick;
            }
        }

        tick = widenedTick;
        tick = SubPennyPolicy<Decimal, PricesAreSplitAdjusted>::apply(price, mAttrs, tick);
    }
    const Decimal tickDiv2 = tick / DecimalConstants<Decimal>::DecimalTwo;
    return num::Round2Tick(price, tick, tickDiv2);
}

    const std::shared_ptr<SecurityAttributes<Decimal>>& getAttributes() const
    {
      return mAttrs;
    }

  private:
    std::shared_ptr<SecurityAttributes<Decimal>> mAttrs;
  };

  // ---------------------------------------------------------------------------
  // Convenience aliases for fitting SecurityAttributesAwareRounding into the
  // single-parameter template<class> slot used by TimeSeriesCsvReader.
  // ---------------------------------------------------------------------------

  /**
   * @brief Symbol-aware rounding for split-adjusted historical equity series.
   * Disables Rule 612 sub-pennies (the typical, conservative choice).
   */
  template <class Decimal>
  using SplitAdjustedEquityRounding =
      SecurityAttributesAwareRounding<Decimal,
                                      NysePre2001Fractions,
                                      Rule612SubPenny,
                                      /*PricesAreSplitAdjusted=*/true>;

  /**
   * @brief Symbol-aware rounding for unadjusted historical equity quotes.
   * Allows Rule 612 sub-pennies when the price is genuinely below $1.
   */
  template <class Decimal>
  using UnadjustedEquityRounding =
      SecurityAttributesAwareRounding<Decimal,
                                      NysePre2001Fractions,
                                      Rule612SubPenny,
                                      /*PricesAreSplitAdjusted=*/false>;

  /**
   * @brief Symbol-aware rounding for futures contracts.
   *
   * Behaviorally, this is "snap to the tick reported by SecurityAttributes,
   * with no historical fraction widening and no Rule 612 sub-penny handling."
   * That matches reality for futures, which trade on fixed tick grids set by
   * the exchange and have no equity-style regime history.
   *
   * Note that SecurityAttributesAwareRounding's equity-only branches are
   * already guarded by `attrs->isEquitySecurity()` at runtime, so the
   * FractionPolicy and SubPennyPolicy template parameters are effectively
   * dead weight here - NoFractions just makes that explicit in the type
   * signature. The PricesAreSplitAdjusted parameter is irrelevant for
   * futures and is left at its default for consistency.
   *
   * If your codebase later adds other non-equity asset classes (bonds,
   * crypto, FX) and you want a more general name for this dispatch target,
   * rename this to NonEquityTickRounding or BaseTickRounding. The rename
   * is mechanical - the behavior would be unchanged.
   */
  template <class Decimal>
  using FuturesRounding =
      SecurityAttributesAwareRounding<Decimal,
                                      NoFractions,
                                      Rule612SubPenny,
                                      /*PricesAreSplitAdjusted=*/true>;

} // namespace mkc_timeseries

#endif // MKC_ROUNDING_POLICIES_H_
