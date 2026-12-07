// AstReader.h
//
// The inverse of AstBuilder: turns a parsed PAL pattern (the priceactionlab AST) back into the
// DiscoveredPattern record PalExportWriter writes. With it, patterns read from any PAL export can be
// written again in PAL's exact format, with their original descriptions (palfilecompare's
// --unmatched-dir does this).
//
// For a pattern parsed from a PAL export, writing the result reproduces the pattern's export block
// exactly, apart from PAL's occasional "DAYS AGO", which the writer prints as "BARS AGO"
// (acceptance test 4, PalExportRoundTripTest).

#pragma once

#include <cstdint>

#include "DiscoveredPattern.h"
#include "PalAst.h"

namespace mkc_palsearch
{
  /**
   * @brief A PL or PS value from an export, in hundredths of a percent (76.19 -> 7619).
   * @throws std::invalid_argument if it is negative or has more than two decimals.
   */
  std::uint32_t percentHundredthsFromDecimal(const decimal7& value);

  /**
   * @brief The DiscoveredPattern a parsed pattern was written from.
   *
   * Reads the side, target, stop, conditions (in the order written; the AND tree's shape does not
   * matter) and every description field: File, Index, Index Date, the traded side's win % (PL for
   * a long pattern, PS for a short one), Trades and CL. profitFactor and timeExits are not in an
   * export and stay 0.
   *
   * @throws std::invalid_argument if PalExportWriter could not reproduce the pattern: a reference
   *         other than OPEN, HIGH, LOW or CLOSE; an expression other than AND and >; conditions
   *         that do not form a chain; a volatility or portfolio attribute; PL or PS with more than
   *         two decimals, or not adding up to 100; a file name or Index Date the writer cannot
   *         print; a target or stop that is not positive.
   */
  DiscoveredPattern discoveredPatternFromAst(const PriceActionLabPattern& ast);
} // namespace mkc_palsearch
