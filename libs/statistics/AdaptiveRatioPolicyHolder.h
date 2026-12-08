#pragma once

// AdaptiveRatioPolicyHolder.h - type-safe storage for an m-out-of-n adaptive ratio policy.

#include <any>
#include <cstddef>
#include <functional>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <vector>

#include "AdaptiveRatioInternal.h"
#include "AdaptiveRatioPolicies.h"

namespace palvalidator
{
  namespace analysis
  {
    /**
     * @brief Holds an adaptive ratio policy for MOutOfNPercentileBootstrap without an unchecked cast.
     *
     * IAdaptiveRatioPolicy is templated on the statistic type the policy was written for, which can
     * differ from the bootstrap's own Sampler type (for example, a GeoMeanStat policy used with a
     * std::function sampler). The bootstrap therefore cannot name the policy's type in a member.
     *
     * The holder keeps the policy in two forms:
     * - a callable for computeRatio(), whose signature does not depend on the statistic type, so
     *   run() can use the policy without knowing that type;
     * - the typed pointer, which get() returns only when asked for the type it was built with, and
     *   otherwise throws.
     *
     * Construct one from the typed policy and share it; it is immutable after construction.
     */
    template <class Decimal>
    class AdaptiveRatioPolicyHolder
    {
    public:
      /**
       * @brief Wraps a typed policy.
       * @param policy The policy to hold; must not be null.
       * @throws std::invalid_argument if policy is null.
       */
      template <class BootstrapStatistic>
      explicit AdaptiveRatioPolicyHolder(
        std::shared_ptr<IAdaptiveRatioPolicy<Decimal, BootstrapStatistic>> policy)
        : mComputeRatio(),
          mTypedPolicy()
      {
        if (!policy)
        {
          throw std::invalid_argument("AdaptiveRatioPolicyHolder: policy cannot be null");
        }

        mComputeRatio = [policy](const std::vector<Decimal>& data,
                                 const detail::StatisticalContext<Decimal>& ctx,
                                 double confidenceLevel,
                                 std::size_t B,
                                 std::ostream* os)
        {
          return policy->computeRatio(data, ctx, confidenceLevel, B, os);
        };
        mTypedPolicy = std::move(policy);
      }

      /**
       * @brief Calls the held policy's computeRatio().
       * @param data            The sample.
       * @param ctx             Its statistical context.
       * @param confidenceLevel The bootstrap's confidence level.
       * @param B               The number of bootstrap replicates.
       * @param os              Optional diagnostic stream.
       * @return The subsample ratio the policy chooses.
       */
      double computeRatio(const std::vector<Decimal>& data,
                          const detail::StatisticalContext<Decimal>& ctx,
                          double confidenceLevel,
                          std::size_t B,
                          std::ostream* os) const
      {
        return mComputeRatio(data, ctx, confidenceLevel, B, os);
      }

      /**
       * @brief Returns the held policy as the type it was constructed with.
       * @tparam BootstrapStatistic The statistic type the policy was constructed with.
       * @return The typed policy.
       * @throws std::logic_error if BootstrapStatistic is not the type the policy was constructed with.
       */
      template <class BootstrapStatistic>
      std::shared_ptr<IAdaptiveRatioPolicy<Decimal, BootstrapStatistic>> get() const
      {
        using Typed = std::shared_ptr<IAdaptiveRatioPolicy<Decimal, BootstrapStatistic>>;
        const Typed* typed = std::any_cast<Typed>(&mTypedPolicy);
        if (typed == nullptr)
        {
          throw std::logic_error(
            "AdaptiveRatioPolicyHolder: the policy was installed for a different statistic type "
            "than the one requested");
        }
        return *typed;
      }

    private:
      std::function<double(const std::vector<Decimal>&,
                           const detail::StatisticalContext<Decimal>&,
                           double,
                           std::size_t,
                           std::ostream*)> mComputeRatio;
      std::any mTypedPolicy;
    };
  }
}
