#pragma once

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
