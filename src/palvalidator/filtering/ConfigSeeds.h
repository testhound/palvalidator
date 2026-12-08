#pragma once
#include <cstdint>
#include <cstdio>
#include <string>

namespace palvalidator::config
{
  /// The master seed of every bootstrap's random streams (DESIGN.md 8.9).
  inline constexpr uint64_t kDefaultCrnMasterSeed = 0xBEEFBEEFC0FFEE00ull;

  /// A seed as the reports print it: "0xbeefbeefc0ffee00".
  inline std::string seedText(uint64_t seed)
  {
    char buffer[24];
    std::snprintf(buffer, sizeof buffer, "0x%016llx", static_cast<unsigned long long>(seed));
    return buffer;
  }
}
