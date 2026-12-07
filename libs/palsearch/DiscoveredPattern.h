// DiscoveredPattern.h
//
// The engine's record of one accepted pattern (DESIGN.md 5.6). Both outputs are produced from it,
// so they cannot disagree:
//   - PalExportWriter: the PAL-format text export
//   - AstBuilder:      the priceactionlab AST handed to validation
//
// The conditions are stored as exported: the chain with the delay already applied, in chain
// order (P1 > P2, P2 > P3, ...).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "IndexDate.h"
#include "PalSearchTypes.h"
#include "TemplateCatalog.h"
#include "number.h"

namespace mkc_palsearch
{
  /**
   * @brief One accepted pattern: what PAL would print for it, and the source of both outputs.
   *
   * A pattern as PAL exports it (fixtures/DIA_IR_1_1_Delay5.txt):
   *
   *   {File:DIA_IS.txt  Index:5  Index Date:20170215  PL:76.19%  PS:23.81%  Trades:42  CL:4}
   *   IF CLOSE OF 3 BARS AGO > CLOSE OF 4 BARS AGO
   *   AND CLOSE OF 4 BARS AGO > CLOSE OF 5 BARS AGO
   *   ...
   *   THEN BUY NEXT BAR ON THE OPEN WITH
   *   PROFIT TARGET AT ENTRY PRICE + 1.08202 %
   *   AND STOP LOSS AT ENTRY PRICE - 1.394308 %
   *
   * Each field has a member: File (sourceFile), Index (index, the template's Index in its mode),
   * Index Date (indexDate, the last bar on which the pattern formed), PL/PS (winPercentHundredths
   * of the traded side; BUY means long), Trades, CL (maxConsecutiveLosses), the conditions, and the
   * target and stop. The smallest offset is the delay (3 here). profitFactor and timeExits are not
   * in PAL's export; the run summary prints them.
   *
   * PalExportWriter writes it as text and AstBuilder turns it into the AST palvalidator
   * validates; both read only this record, so the two outputs cannot disagree. validate() checks
   * that a record can be written and read back.
   */
  struct DiscoveredPattern
  {
    /// The "File:" field: the in-sample data file name, e.g. "DIA_IS.txt".
    std::string sourceFile;

    /// The template's Index within its search mode (pal_template_catalog.json numbering).
    std::uint32_t index = 0;

    IndexDate indexDate = IndexDate::fromValue(19700101);

    Side side = Side::Long;

    /// Profit target and stop loss in percent, exactly as configured (printed exactly).
    num::DefaultNumber targetPercent;
    num::DefaultNumber stopPercent;

    /// The pattern's conditions, delay applied, in chain order.
    std::vector<GreaterThanCondition> conditions;

    /// Statistics as PAL reports them.
    std::uint32_t trades = 0;
    std::uint32_t winPercentHundredths = 0;   ///< traded side, see palWinPercentHundredths()
    std::uint32_t maxConsecutiveLosses = 0;

    /// Not in PAL's export: the nominal profit factor (TradeStatistics::profitFactor; infinite
    /// with no losses) and the number of trades closed by the maximum holding period. Reported in
    /// the run summary.
    double profitFactor = 0.0;
    std::uint32_t timeExits = 0;

    /// Smallest bar offset in the conditions (DESIGN.md 3.4).
    std::uint32_t delay() const;

    /// The chain's points P1, P2, ..., Pk (highest first), delay applied.
    std::vector<PricePoint> points() const;

    /// The search mode the pattern's template belongs to, recognised from its fields
    /// (classifySearchMode).
    SearchMode searchMode() const;

    /**
     * @brief The field family of the template, as the reference generator's Pattern.family:
     *        the fields used (in O, H, L, C order), ':', then the distinct per-bar field
     *        combinations, sorted and joined by '/'. E.g. "C:C", "HL:HL", "HLC:C/HL".
     *        Used for the export order.
     */
    std::string fieldFamily() const;

    /// PL and PS in hundredths of a percent: the traded side is winPercentHundredths and the
    /// other side is 100% minus it.
    std::uint32_t percentLongHundredths() const;
    std::uint32_t percentShortHundredths() const;

    /**
     * @brief Checks that the record can be written and parsed back.
     * @throws std::invalid_argument naming the first problem found.
     */
    void validate() const;
  };
} // namespace mkc_palsearch
