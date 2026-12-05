# palsearch — PAL replacement search engine

`libs/palsearch` (namespace `mkc_palsearch`) is a C++ replacement for the pattern search in
Price Action Lab (PAL). The goal is to find the same patterns PAL finds, with the same statistics,
on the same data, without running PAL itself.

- **Specification:** [`docs/pal-replacement/DESIGN.md`](../../docs/pal-replacement/DESIGN.md).
  Read it before changing anything here.
- **Executable specification:** the Python in
  [`docs/pal-replacement/reference/`](../../docs/pal-replacement/reference/) (`pal_ref.py`,
  `verify_export.py`). Where DESIGN.md and the reference code disagree, the code reflects what was
  measured against PAL. Raise the discrepancy instead of guessing.
- **Codebase survey and proposed layout:**
  [`docs/pal-replacement/SURVEY.md`](../../docs/pal-replacement/SURVEY.md).

## Status

The library is built in the steps of the DESIGN.md §9 implementation plan.

| Step | Content | State |
|------|---------|-------|
| 1 | Codebase survey (SURVEY.md) | done |
| 2 | `OutcomeTable` + delay-aware simulator; acceptance test 2 | **done** |
| 3+ | Template catalog, ranking search, acceptance filter, export writer, CLI, palvalidator integration | not started |

At this stage the library can evaluate a pattern parsed from a PAL export and reproduce PAL's
trade statistics for it exactly. It does not search yet.

## What the library does (so far)

Given in-sample OHLC data and a pattern, i.e. a chain of strict comparisons such as
`CLOSE OF 3 BARS AGO > HIGH OF 5 BARS AGO > ...`, the library:

1. finds every bar on which the pattern holds (`ConditionPattern`);
2. looks up the outcome of a trade signalled on each of those bars (`OutcomeTable`);
3. replays the signals one position at a time, honouring PAL's delay rule
   (`PalTradeSimulator`), to produce **Trades**, **win %** and **CL** (maximum consecutive
   losses);
4. formats the win % the way PAL prints it (`PalPercent.h`).

## Files

| File | Purpose |
|------|---------|
| `PalSearchTypes.h` | Basic value types: `Side` (Long/Short), `PriceField` (Open/High/Low/Close), `PricePoint` (field + bar offset), `GreaterThanCondition` (`lhs > rhs`). |
| `PriceMatrix.h/.cpp` | Read-only OHLC data as four contiguous `double` arrays plus timestamps. `fromTimeSeries()` builds one from an `OHLCTimeSeries`. It also looks up bars by timestamp or date. |
| `OutcomeTable.h/.cpp` | For one (side, target %, stop %), the outcome (Win / Loss / Unresolved) and exit bar of a trade signalled on every bar. It is computed once and shared by every pattern with those settings. DESIGN.md §3.6 rules 1–5. |
| `PalTradeSimulator.h` | One-position-at-a-time simulation from a pattern's formation bars and delay, producing `TradeStatistics` (trades, wins, max consecutive losses). DESIGN.md §3.6 rules 6–7. |
| `ConditionPattern.h/.cpp` | A pattern as a list of `GreaterThanCondition`s plus side, target and stop. `fromAst()` reads a parsed `PriceActionLabPattern` from `libs/priceactionlab`. It also provides the delay, firing bars and formation bars, and `withoutDelay()`. |
| `PalPercent.h` | PAL's win-percentage rounding and formatting, using exact integer arithmetic. |
| `CMakeLists.txt` | Static library `palsearch`, linking `priceactionlab` and `timeseries`, and the `palsearch_unit_tests` target. |
| `test/TestPriceData.h` | Helpers for small synthetic price series (`makePrices`, `flat`). |
| `test/OutcomeTableTest.cpp` | Entry, target, stop, same-bar conflict, unresolved and short-side rules. |
| `test/PalTradeSimulatorTest.cpp` | Position blocking, delay blocking on the formation bar, unresolved trades, max consecutive losses. |
| `test/ConditionPatternTest.cpp` | Strict `>` evaluation, delay handling, reading parsed long and short patterns. |
| `test/PalPercentTest.cpp` | Half-up rounding and formatting. |
| `test/PalExportFixtureTest.cpp` | Golden acceptance tests 2 and 3 on the DIA and UNG PAL exports. |

## Rules maintainers must preserve

These rules were measured against PAL and are checked by the golden tests. Do not "simplify"
them.

### Trade simulation (DESIGN.md §3.6)

- **Entry** is at the open of the bar after the signal bar: `entry = Open[t+1]`.
- **Long:** target = `entry * (1 + T/100)`, stop = `entry * (1 - S/100)`.
  **Short** is mirrored: target = `entry * (1 - T/100)`, stop = `entry * (1 + S/100)`.
- **Exits are checked from the entry bar itself** onward, using each bar's High and Low.
  Touching a level counts: for a long, `Low <= stop` or `High >= target`.
- **Stop is checked first.** If target and stop are both hit on the same bar, the trade is a
  loss.
- A trade with no exit by the last bar is **unresolved**. It is not counted and does not block
  later signals.
- **One position at a time, with delay.** A pattern with delay `d` (its smallest bar offset)
  fires on signal bar `t` when its undelayed ranking held on the formation bar `f = t - d`.
  The signal is taken only if `f >= exit bar of the previous counted trade`. For `d = 0`, a signal
  on the exit bar itself is allowed. Note that blocking uses the **formation** bar, not the
  signal bar.
  - This intentionally differs from `libs/backtesting`, which keeps its own, more realistic
    signal-bar rule (an agreed decision, SURVEY.md §7). Do not "fix" either one to match the
    other.
- **CL** is the *longest* run of consecutive losses, not the run in progress at the end.

### Pattern evaluation

- Every comparison is a **strict** `>`. Equal prices never satisfy a condition. This is why some
  exported patterns do not hold on their Index Date (acceptance test 3: tied prices).
- A pattern can be evaluated only on bars `t >= maxOffset()`.

### Win-percentage rounding (`PalPercent.h`)

PAL prints the traded side's win % with two decimals, **rounding exact halves up**: 25/32 =
78.125% is printed `78.13`. It prints the other side as **100 minus the rounded value**
(`21.87`, not `21.88`). C's `%.2f`, `std::round` on a binary double, and Python's `round()` all
get this case wrong. Always use `palWinPercentHundredths()` and `formatPalPercent()`. The Python
reference has the matching `pal_percents()`.

### Numerics (DESIGN.md N3)

- Prices are stored as `double`. The conversion from `num::DefaultNumber`
  (`dec::decimal<8>`) gives the double nearest to the decimal value, the same as Python's
  `float()`, so comparisons agree with the reference.
- Never round prices before comparing them.
- The target/stop arithmetic in `OutcomeTable.cpp` mirrors `pal_ref.py` operation for operation,
  so the computed levels are bit-identical to the reference. Keep that order if you touch it.

## Thread safety

`PriceMatrix` and `OutcomeTable` are immutable after construction and can be shared freely
between threads. `PalTradeSimulator` is stateless. The parallel search (DESIGN.md §5.9) is
expected to take an injected executor from `libs/concurrency` rather than create its own
threads. See SURVEY.md §3 for the hazards (the `BoostRunnerExecutor` singleton, chunk-size
clamping).

## Building and testing

From the repository's `build/` directory (already configured with CMake):

```bash
make -j 10 palsearch_unit_tests     # just this library's tests
./libs/palsearch/palsearch_unit_tests
./libs/palsearch/palsearch_unit_tests "[fixture]"   # only the golden PAL export tests

make -j 10 tests                    # all suites through ctest
```

- **Adding a test file:** tests are collected with `file(GLOB test/*.cpp)`, so re-run
  `cmake ..` after adding one. Otherwise it is silently left out of the build.
- **Fixtures:** the golden tests read `docs/pal-replacement/fixtures/` in place. They are not
  copied into the build tree (the DIA export alone is 7 MB). CMake passes the path to the tests
  as the compile definition `PALSEARCH_FIXTURE_DIR`. The fixture data files are CRLF
  `YYYYMMDD,O,H,L,C` files and load through the existing `PALFormatCsvReader`.
- **Expected golden results** (DESIGN.md §3.10):

  | Fixture | Patterns | Test 2: simulation exact | Test 3: holds on Index Date |
  |---------|----------|--------------------------|-----------------------------|
  | DIA (`DIA_IR_1_1_Delay5.txt`) | 12,060 | 12,060 | 11,817 |
  | UNG (`UNG_Patterns_1_1_Delay5.txt`) | 6,240 | 6,240 | 5,750 |

  The DIA export uses three (side, target, stop) combinations. 1,288 short patterns were
  exported with the long target and stop, and the test builds one `OutcomeTable` per
  combination.
- **Cross-check with the reference** if a golden test fails:

  ```bash
  cd docs/pal-replacement/reference
  python3 verify_export.py ../fixtures/DIA_IS.txt ../fixtures/DIA_IR_1_1_Delay5.txt
  python3 verify_export.py ../fixtures/UNG_IS.txt ../fixtures/UNG_Patterns_1_1_Delay5.txt
  ```

## Conventions

- Namespace `mkc_palsearch`.
- Classes in `CamelCase` files, one main class per header.
- The AST classes from `libs/priceactionlab` are in the global namespace. `PalParseDriver` and
  `AstResourceManager` are in `mkc_palast`. Only `ConditionPattern.cpp` depends on the AST. Keep the search core
  independent of it.
- Public functions throw `std::invalid_argument` on invalid input (non-positive target or stop,
  empty pattern, unsupported AST nodes).
- Do not use, extend or copy code from the removed legacy pattern-discovery libraries
  (`libs/pasearchalgo`, `libs/patterndiscovery`).
- "1:1" is a legacy name. The search uses one *base target/stop* per side, and the two are
  usually not equal.

## Planned files (later steps)

SURVEY.md §5 proposes the rest of the layout:

- `TemplateCatalog`: loads `docs/pal-replacement/reference/template_catalog.json`, the
  authoritative catalog.
- `SearchConfiguration`, `CandidateWindow`, `RankingSignature`, `TieExpansion`, `DelayPolicy`,
  `AcceptanceFilter`.
- `PatternSearchEngine`, `DiscoveredPattern`, `SearchSummary`.
- `AstBuilder` and `PalExportWriter`, which must round-trip the export byte for byte (test 4).
- The CLI in `src/palsearch/`.

Update this README as each step lands.
