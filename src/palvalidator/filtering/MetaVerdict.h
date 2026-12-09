#pragma once

#include <algorithm>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace palvalidator
{
  namespace filtering
  {
    namespace meta
    {
      /// The pyramid level whose verdict is the meta-strategy's verdict. The other levels are
      /// reported for information only (DESIGN.md 9.10).
      constexpr unsigned int kDecisivePyramidLevel = 0;

      /// The result of one validation gate.
      enum class GateStatus
      {
        Pass,
        Fail,
        Skip   ///< The gate did not run (too little data); never counts as a pass
      };

      /**
       * @brief The outcome of one meta-strategy validation gate: passed, failed, or skipped
       *        with the reason it could not run.
       *
       * Build it with passOrFail() when the gate ran and skipped() when it could not.
       *
       * @param name The gate's name, as logged ("Regular", "Multi-split", ...).
       * @param status Pass, Fail or Skip.
       * @param reason Why the gate was skipped; empty when it ran.
       */
      class GateOutcome
      {
      public:
        GateOutcome(std::string name, GateStatus status, std::string reason = "")
          : mName(std::move(name)),
            mStatus(status),
            mReason(std::move(reason))
        {}

        /**
         * @brief The outcome of a gate that ran.
         * @param name The gate's name.
         * @param passed Whether it passed.
         * @return A Pass or Fail outcome.
         */
        static GateOutcome passOrFail(const std::string& name, bool passed)
        {
          return GateOutcome(name, passed ? GateStatus::Pass : GateStatus::Fail);
        }

        /**
         * @brief The outcome of a gate that could not run.
         * @param name The gate's name.
         * @param reason Why it could not run.
         * @return A Skip outcome.
         */
        static GateOutcome skipped(const std::string& name, const std::string& reason)
        {
          return GateOutcome(name, GateStatus::Skip, reason);
        }

        /** @brief The gate's name. @return The name. */
        const std::string& getName() const { return mName; }

        /** @brief Pass, Fail or Skip. @return The status. */
        GateStatus getStatus() const { return mStatus; }

        /** @brief Why the gate was skipped. @return The reason; empty when it ran. */
        const std::string& getReason() const { return mReason; }

        /** @brief Whether the gate ran and passed. @return True only for Pass. */
        bool passed() const { return mStatus == GateStatus::Pass; }

        /** @brief The status as logged. @return "PASS", "FAIL" or "SKIP". */
        const char* getLabel() const
        {
          switch (mStatus)
            {
            case GateStatus::Pass: return "PASS";
            case GateStatus::Fail: return "FAIL";
            default:               return "SKIP";
            }
        }

      private:
        std::string mName;
        GateStatus mStatus;
        std::string mReason;
      };

      /// A pyramid level's verdict.
      enum class VerdictKind
      {
        Passed,
        Failed,
        InsufficientData   ///< A gate could not run and none failed: not passed
      };

      /**
       * @brief A pyramid level's verdict from its gates.
       *
       * Every gate passed: Passed. Any gate failed: Failed (a failure outweighs a skip). Otherwise,
       * when any gate was skipped: InsufficientData, which is not a pass. The reason names the
       * failed and skipped gates.
       *
       * @param gates The outcomes of the level's gates.
       */
      class LevelVerdict
      {
      public:
        explicit LevelVerdict(std::vector<GateOutcome> gates)
          : mKind(VerdictKind::Passed),
            mGates(std::move(gates))
        {
          std::string failed;
          std::string skipped;
          for (const auto& g : mGates)
            {
              if (g.getStatus() == GateStatus::Fail)
                failed += (failed.empty() ? "" : ", ") + g.getName();
              else if (g.getStatus() == GateStatus::Skip)
                skipped += (skipped.empty() ? "" : ", ") + g.getName() + " (" + g.getReason() + ")";
            }

          if (!failed.empty())
            {
              mKind = VerdictKind::Failed;
              mReason = "failed: " + failed + (skipped.empty() ? "" : "; skipped: " + skipped);
            }
          else if (!skipped.empty())
            {
              mKind = VerdictKind::InsufficientData;
              mReason = "skipped: " + skipped;
            }
        }

        /**
         * @brief The verdict of a level whose gates could not run at all.
         * @param reason Why (e.g. fewer than 2 closed trades).
         * @return An InsufficientData verdict with no gates.
         */
        static LevelVerdict insufficientData(const std::string& reason)
        {
          return LevelVerdict(VerdictKind::InsufficientData, reason);
        }

        /**
         * @brief The verdict of a level whose analysis failed with an error.
         * @param reason The error.
         * @return A Failed verdict with no gates.
         */
        static LevelVerdict failed(const std::string& reason)
        {
          return LevelVerdict(VerdictKind::Failed, reason);
        }

        /** @brief Passed, Failed or InsufficientData. @return The kind. */
        VerdictKind getKind() const { return mKind; }

        /** @brief Whether the level passed. @return True only when every gate ran and passed. */
        bool passed() const { return mKind == VerdictKind::Passed; }

        /** @brief The failed and skipped gates, or the error. @return Empty when passed. */
        const std::string& getReason() const { return mReason; }

        /** @brief The gates the verdict was formed from. @return The outcomes. */
        const std::vector<GateOutcome>& getGates() const { return mGates; }

        /** @brief The verdict as logged. @return "PASS", "FAIL" or "INSUFFICIENT DATA". */
        const char* getLabel() const
        {
          switch (mKind)
            {
            case VerdictKind::Passed: return "PASS";
            case VerdictKind::Failed: return "FAIL";
            default:                  return "INSUFFICIENT DATA";
            }
        }

      private:
        LevelVerdict(VerdictKind kind, std::string reason)
          : mKind(kind),
            mReason(std::move(reason))
        {}

        VerdictKind mKind;
        std::string mReason;
        std::vector<GateOutcome> mGates;
      };

      /**
       * @brief The median of a set of values: the middle value, or the mean of the two middle
       *        values when the count is even. Used for the multi-split gate's slice lower bounds
       *        and the regime-mix gate's per-mix lower bounds.
       *
       * @tparam T A number type with operator<, operator+ and division by T(2).
       * @param values The values, in any order (taken by value and sorted).
       * @return The median.
       * @throws std::invalid_argument if values is empty.
       */
      template <class T>
      T medianOf(std::vector<T> values)
      {
        if (values.empty())
          throw std::invalid_argument("medianOf: no values");
        std::sort(values.begin(), values.end());
        const std::size_t n = values.size();
        return (n % 2 == 1) ? values[n / 2] : (values[n / 2 - 1] + values[n / 2]) / T(2);
      }

      /**
       * @brief Finds the result of the decisive pyramid level (level 0).
       *
       * The meta-strategy's verdict, its recommendation and its position sizing come from this
       * level alone; there is no ranking of levels.
       *
       * @tparam Result A per-level result with getPyramidLevel().
       * @param results The results of every analyzed level, in any order.
       * @return The level-0 result, or nullptr when level 0 was not analyzed.
       */
      template <class Result>
      const Result* findDecisiveLevel(const std::vector<Result>& results)
      {
        for (const auto& r : results)
          {
            if (r.getPyramidLevel() == kDecisivePyramidLevel)
              return &r;
          }
        return nullptr;
      }
    }
  }
}
