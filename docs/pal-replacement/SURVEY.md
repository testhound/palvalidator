# PAL replacement — codebase survey (implementation plan step 1)

Branch `feature/pal-search-engine`, surveyed 2026-12-05. No C++ was written or changed in this step.
File references are `path:line` against the current tree.

---

## 0. Environment check (reference implementation)

Python 3.12.3, NumPy 1.26.4.

```
$ cd docs/pal-replacement/reference
$ python3 verify_export.py ../fixtures/DIA_IS.txt ../fixtures/DIA_IR_1_1_Delay5.txt
patterns: 12060
simulation exact match (Trades, win%, CL): 12060/12060
ranking holds strictly on Index Date:      11817/12060  (remainder = equal prices on Index Date, see DESIGN.md 'Ties')
(exit 0, 1.2 s)

$ python3 verify_export.py ../fixtures/UNG_IS.txt ../fixtures/UNG_Patterns_1_1_Delay5.txt
patterns: 6240
simulation exact match (Trades, win%, CL): 6240/6240
ranking holds strictly on Index Date:      5750/6240  (remainder = equal prices on Index Date, see DESIGN.md 'Ties')
(exit 0, 0.5 s)
```

Both match DESIGN.md §3.10 and §6 tests 2–3 exactly. The environment is good.

Other observations about the fixtures and catalog:

- `fixtures/*_IS.txt` have **CRLF** line endings (4,303 / 2,761 `\r`), and prices have at most 8 decimals.
  8 decimals fit `num::DefaultNumber` (`dec::decimal<8>`) exactly.
- `reference/pal_template_catalog.json` now holds **521** templates from **42** source exports, with 0 conflicts.
  DESIGN.md still says 520 from 24 (see §6.1 below). Current gaps:
  Close 1, 9, 10, 14, 15, 20–23 (58/67); Mixed 110–119, 156–160 (157/172); High Low and Open Close
  complete (153/153 each; Open Close 130 is now recovered).
- **Six** shapes are shared by two Indexes, not five: Close 5/24, 6/29, **7/40** (new), 8/31, 16/17, Mixed 31/169.

---

## 1. Pattern representation, parsing, and the strategy list

### 1.1 AST classes (`libs/priceactionlab/PalAst.h`, global namespace; `PalParseDriver` and `AstResourceManager` are in `mkc_palast`)

| Class | Role | Notes for the engine |
|---|---|---|
| `PriceBarReference` (abstract) → `PriceBarOpen/High/Low/Close` (+ Volume, ROC1, IBS1-3, Meander, VChart*) | `(field, barOffset)` leaf | `getBarOffset()`, `getReferenceType()`; only O/H/L/C are needed |
| `PatternExpression` (abstract) → `GreaterThanExpr(lhs, rhs)`, `AndExpr(lhs, rhs)` | condition tree | The parser builds AND chains **left-nested**: `And(And(c1,c2),c3)` (`grammar.yy`, rule `conds`) |
| `MarketEntryExpression` → `LongMarketEntryOnOpen`, `ShortMarketEntryOnOpen` | side + entry | factory singletons |
| `LongSide/ShortSideProfitTargetInPercent`, `LongSide/ShortSideStopLossInPercent` | T and S | hold `shared_ptr<decimal7>`; side comes from the `+`/`-` sign in the text |
| `PatternDescription` | `{File, Index, Index Date, PL, PS, Trades, CL}` | PL/PS are `shared_ptr<decimal7>` (`decimal7 = dec::decimal<8>`); Index Date is stored as `unsigned long`, but `getIndexDate()` returns `unsigned int` |
| `PriceActionLabPattern` | description + expression + entry + target + stop + volatility/portfolio attrs | the constructor computes `mMaxBarsBack` (via `PalPatternMaxBars`) and the payoff ratio. `hashCode()` includes the description, so **PL/PS strings, Index and Index Date all affect identity** |
| `PriceActionLabSystem` | the pattern collection | see 1.3 |
| `AstFactory` / `AstResourceManager` | interning of leaves, entries, targets, stops and decimals | leaves are cached for offsets 0–14 (`MaxNumBarOffsets = 15`); larger offsets get a fresh object each time (works, but not shared). Decimal/target/stop caches are protected by mutexes |

`operator==(PriceActionLabPattern, …)` (`PalAst.h:2130`) compares direction, T, S, attributes and the **structure** of the
expression tree. It ignores file name and Index. AST equivalence (test 5) therefore needs that check **plus**
a description comparison, and `AstBuilder` must use the same left-nested `AndExpr` shape as the parser.

**AST target for one discovered pattern** (what `AstBuilder` must produce, identical to what the parser yields):

```
PriceActionLabPattern(
  PatternDescription(fileName, perModeIndex, indexDateYYYYMMDD,
                     PL = decimal7 parsed from the printed PL string ("76.19" / "24"),
                     PS = decimal7 parsed from the printed PS string,
                     trades, maxConsecutiveLosers),
  AndExpr(AndExpr(GT(P1,P2), GT(P2,P3)), GT(P3,P4)) ...      // left-nested chain
  Long|ShortMarketEntryOnOpen,                             // from the factory
  Long|ShortSideProfitTargetInPercent(decimal7 T),
  Long|ShortSideStopLossInPercent(decimal7 S),
  VOLATILITY_NONE, PORTFOLIO_FILTER_NONE)
```

All of it is built through an `AstResourceManager`, as `grammar.yy` does (`createPattern`, `getPriceOpen`, …).
To make the AST equal to the parsed one, PL/PS and T/S should be built **from the same strings the writer emits**.
Then text output and AST output cannot differ.

### 1.2 Parsing a PAL export

- `PalParseDriver(fileName)` → `Parse()` (`libs/priceactionlab/PalParseDriver.cpp:62`) runs a Flex scanner (`lexer.ll`)
  and a Bison LALR(1) C++ parser (`grammar.yy`). `getPalStrategies()` returns the `PriceActionLabSystem`.
- The lexer ignores the `Code For Selected Patterns` header and lines of two or more dashes, and maps `DAYS` to the same
  token as `BARS`. `DAYS AGO` is already accepted (DESIGN §3.9 / test 1).
- `PL:24%` (integer) and `PL:76.19%` (float) are both accepted. `CL:-` maps to 1.
- **File name token:** `[_a-zA-Z][_a-zA-Z0-9]*"."[a-zA-Z]*`. A name that starts with a digit or contains `-`
  (e.g. `BRK-B_IS.txt`) will not parse. The writer must only emit names this regex accepts.
- Existing parser tests (`libs/priceactionlab/test/PalParserTest.cpp`) have a single `TEST_CASE`. Nothing parses
  the DIA/UNG fixtures yet, so test 1 is new work.
- Callers: `src/palvalidator/ValidatorConfiguration.cpp:290` (the main path; it **ignores `Parse()`'s return value**),
  `src/palvalidator/utils/OutputUtils.cpp:145` (re-reads survivor files), `src/palcodegen`, `src/palanalyzer`,
  `src/palfilecompare`.

### 1.3 Where the "linked list of strategies" lives

1. **Pattern list.** `PriceActionLabSystem::addPattern` (`libs/priceactionlab/PriceActionLabSystem.cpp:189`) appends every
   pattern to `std::list<PALPatternPtr> mAllPatterns` (insertion order = file order). It also inserts into
   `multimap<hash, PALPatternPtr>` maps for longs and shorts. The parser's system has the tie-breaker **off**, so
   duplicates are kept. `allPatternsBegin/End` iterates the list.
2. **Validator config.** `ValidatorConfiguration` holds `shared_ptr<PriceActionLabSystem>` (`getPricePatterns()`); `main.cpp:527`
   passes it to `validation->runPermutationTests(security, patterns, **oosDateRange**, …)`.
3. **Strategies.** Each pattern becomes a `PalStrategy` through `makePalStrategy(name, pattern, portfolio, options, sameDayExits)`
   (`libs/backtesting/PalStrategy.h:1344`), in two places:
   - `libs/statistics/StrategyDataPreparer.h:109` (Masters and Romano-Wolf paths): one task per pattern, results appended under a mutex;
   - `libs/statistics/PALMonteCarloValidation.h:417` (unadjusted / BH paths): copies the list into a vector and uses `parallel_for_chunked`.

**Integration point:** the engine only has to produce a `shared_ptr<PriceActionLabSystem>` (built with
`addPattern`, tie-breaker off, in the N1 order). Everything downstream already consumes that type.

---

## 2. The backtester vs DESIGN.md §3.6

### 2.1 How it works

- `BackTester::backtest()` (`libs/backtesting/BackTester.h:714`): for `idx = 1..n-1`, it processes **order bar** `idx-1`
  (`processStrategyBar`: bump bar number; if in a position call `eventExitOrders`, then `eventEntryOrders`), and then
  `eventProcessPendingOrders(bar idx)` fills orders on the next bar.
- Entry (`PalLongStrategy::eventEntryOrders`, `PalStrategy.h:1097`): only when flat (or pyramiding is allowed), only if
  `barNumber > maxBarsBack`, and only if the compiled pattern evaluator fires (strict `>`, `PALPatternInterpreter.h:162`).
  It then submits `EnterLongOnOpen` with T/S stored on the order.
- Fill rules (`TradingOrderManager.h`, `ProcessOrderVisitor`):
  - market-on-open entries fill at `Open`;
  - a sell limit fills if `High ≥ limit`, at `max(Open, limit)`;
  - a sell stop fills if `Low ≤ stop`, at `min(Open, stop)` (gap-aware);
  - short orders are mirrored.
- Order of processing per bar (`processPendingOrders`, `TradingOrderManager.h:916`): market exits, market entries,
  **stop exits, then limit exits**. When a stop fills, the limit sees a flat position and is canceled, so a bar
  that hits both stop and target counts as a **loss**.
- Exit orders are re-submitted each bar from `eventExitOrders` (`PalStrategy.h:1021`). Target and stop prices are computed
  from the entry fill price and then **rounded to the execution tick** (`StrategyBroker::roundToExecutionTick`,
  `StrategyBroker.h:1934`; tick from `SecurityAttributes`, with fractional-era and Rule 612 policies for equities).
- `sameDayExits` (constructor flag, off by default): when an entry fills, the broker immediately submits a stop and a limit
  dated on the fill bar, and `processSameDayExitOrders` checks them against **the entry bar's** High/Low, stop first
  (`StrategyBroker.h:1318`, `TradingOrderManager.h:949`).
- `StrategyOptions` (`BacktesterStrategy.h:28`): pyramiding, max pyramid positions, and max holding period per side.
  **`defaultStrategyOptions = (false, 0, 8)`** (`BacktesterStrategy.cpp:5`), i.e. an **8-bar max holding period**
  with a market exit on the next open. palvalidator prompts for it; 0 means unlimited (`src/palvalidator/main.cpp:925`).
- Statistics:
  - `BackTester::getNumTrades()` (`BackTester.h:464`) = closed trades **plus open position units**.
  - Win = `tradeReturn > 0` (`TradingPosition.h:694`).
  - `ClosedPositionHistory::getNumConsecutiveLosses()` returns the **trailing** losing streak. It is reset to 0 on
    every win (`ClosedPositionHistory.h:268, 297`), so it is not the maximum.

### 2.2 Differences from DESIGN.md §3.6

| # | Rule (DESIGN §3.6) | Existing backtester | Effect on agreement (F11 / test 10) |
|---|---|---|---|
| D1 | Entry at `Open[t+1]` | same | none |
| D2 | Target and stop = `entry × (1 ± pct/100)`, unrounded | computed in `decimal<8>`, then **rounded to the tick** (`roundToExecutionTick`) | Can flip `High ≥ target` / `Low ≤ stop` when a bar touches within half a tick. Needs a "no tick rounding" option, or a zero or very small tick in the test |
| D3 | Exits checked **from the entry bar** | Off by default: first exit check is on bar **t+2**. Same as PAL only with `sameDayExits = true` | Large: changes outcomes and exit bars for many trades. Test 10 must run with `sameDayExits = true` |
| D4 | Both hit on one bar → loss | stop is processed before the limit in both paths, so loss | none |
| D5 | Trade not exited by the last bar is not counted | it stays open; `getNumTrades()` **counts it**; win % uses closed positions only | Trades can be off by 1. Use the closed-position count in the test |
| D6 | One position at a time; a signal at `t` is taken if `t − d ≥ previous exit bar` | Flat check at signal bar `t`. A position closed by a fill on bar `e` is flat when bar `e` is processed, so the rule is effectively `t ≥ e` (the `SignalBar` rule of §8.6). The backtester has no notion of delay | Same for d = 0. For d > 0 it takes **extra** trades with `e ≤ t < e + d` (DESIGN §8.6, confirmed). `PalFormationBar` would need the delay, which can be derived from the AST as the minimum bar offset |
| D7 | No holding-period limit | **8 bars by default**; market exit at the next open | Large. Test 10 must use max hold 0 (unlimited) on both sides |
| D8 | `CL` = maximum consecutive losers | was the trailing streak; **fixed** to the maximum (§7) | none after the fix |
| D9 | Win = target hit, loss = stop hit | win = return > 0 | Same classification when max hold = 0 (target exits are always > 0, stop exits always < 0, including gap fills) |
| D10 | Signal valid from `t ≥ max offset` (data start) | `barNumber > maxBarsBack`, where the bar number counts from the **start of the backtest date range** | Same only if the range starts at the first bar of the data. Otherwise the backtester ignores early signals that PAL would take |
| D11 | Pyramiding not allowed | off by default | none |
| D12 | Prices compared raw | evaluator compares raw `decimal<8>` series values; the PAL reader uses `NoRounding` | none, since fixture prices fit `decimal<8>` exactly |

Conclusion for §8.6: the backtester agrees with PAL only with `sameDayExits = true`, max hold = 0 and no tick rounding, and
even then it still differs on D5 and D6 (D8 has since been fixed, §7). Implementing `PalFormationBar` (option 1) means adding a delay-aware entry gate
to `PalLongStrategy/PalShortStrategy::eventEntryOrders`, plus the last-exit-bar state. Any of these changes alters
backtester/validation behaviour, which needs the owner's approval under CLAUDE.md.

---

## 3. Concurrency (`libs/concurrency`) and DESIGN §5.9

Available:

| Utility | Behaviour | Fit |
|---|---|---|
| `IParallelExecutor` | `submit(std::function<void()>) → std::future<void>`, `waitAll` | the engine should take an `IParallelExecutor&` (or a template parameter), so the caller picks inner-parallel or single-threaded mode |
| `SingleThreadExecutor` | runs inline | **single-threaded mode** inside an outer permutation loop (§5.9 level 2) |
| `ThreadPoolExecutor<N>` | fixed pool; **each instance creates its own threads** | good for one standalone search. Creating one per search inside an outer loop would oversubscribe the CPU and pay thread start-up costs every time |
| `BoostRunnerExecutor` | process-wide singleton `runner` | **nesting hazard**: if an outer task on the runner submits inner tasks to the same runner and blocks in `waitAll`, all workers can end up waiting (starvation or deadlock). The engine must never create its own runner tasks when called from one |
| `StdAsyncExecutor` | one thread per task | unsuitable for 500+ small tasks |
| `parallel_for(total, exec, body)` | static split into `hardware_concurrency` chunks | poor balance for uneven template costs |
| `parallel_for_chunked(total, exec, body, hint)` | `computeChunkSize` **clamps to at least 512** unless a hint is given | with 521 templates and no hint, only **2 tasks** would be created. Pass `chunkSizeHint = 1..4` |

Who uses what today: `PALMonteCarloValidation` defaults to `StdAsyncExecutor`, `StrategyDataPreparer` uses
`BoostRunnerExecutor`, `StrategyAutoBootstrap` uses `ThreadPoolExecutor<>`, and the bootstraps use `SingleThreadExecutor`.

Proposed fit:

- One task per template (or chunks of 1–4) through `parallel_for_chunked` with an explicit hint, on the executor passed in.
- Each task writes into its **own pre-sized slot** (`std::vector<TemplateResult>` indexed by catalog position), so no mutex
  is needed. After `waitAll`, merge in (mode, Index) order, de-duplicate shared shapes (lowest Index wins), and sort into
  the N1 order. Thread count then cannot affect the output.
- Build the two `OutcomeTable`s before submitting work; they are read-only after that. The engine core uses plain `double`
  arrays (no `AstFactory`, no shared caches).
- Build ASTs (`AstBuilder`) **after** the merge, on the calling thread. The `AstFactory` caches use mutexes, but building
  serially keeps hash/insertion order deterministic and avoids lock contention.
- The `threads` setting maps to: 1 → `SingleThreadExecutor`; otherwise the caller's pool, or a `ThreadPoolExecutor<>`
  owned by the CLI (not by the engine).

---

## 4. palsetup: where the logic lives, and what folding it in touches

palsetup is an **executable** (`src/palsetup`, about 3,400 lines). None of its logic is in a library.

| Concern | Location |
|---|---|
| Orchestration | `src/palsetup/main.cpp` (interactive; `UserInterface.cpp` reads `std::cin`) |
| Quantization-aware clean start (tick inference, trimming the early history) | `QuantizationAnalyzer::findCleanStartIndex` (`main.cpp:78`) |
| IS / OOS / reserved split | `TimeSeriesProcessor::splitTimeSeries` (`TimeSeriesProcessor.cpp:144`) |
| Target/stop per side | `StatisticsCalculator::calculateSeparateStopAndTarget` → `ComputeBootStrappedLongStopAndTarget` / `ComputeBootStrappedShortStopAndTarget(series, holdingPeriod)` (`libs/timeseries/BootStrapIndicators.h:493, 534`); `holdingPeriod` defaults to 1 |
| **Minimum profitability** `100·Pf/(Pf + T/S)`, Pf = 2 | computed **inline** in `FileOperations::writeSeparateDetailsFile` (`FileOperations.cpp:288–313`) using `decimal<8>`, and only written to the details file. There is no reusable function |
| Outputs | PAL data file `<SYM>_IS.txt` (CRLF, OHLC or IBS-indicator mode), `.TRS` target/stop files, validation config and `_ALL` / `_OOS` files, details file with spread analysis (`BidAskAnalyzer`) |

**Output layout** (`DirectoryManager.cpp`, `FileOperations.cpp`), under `<SYM>_Validation/<TimeFrame>/Roc<holdingPeriod>/`:

```
PAL_Files/pal_<i>/                 inputs for the legacy PAL instances
  <SYM>_IS.txt                     in-sample data, PAL format, CRLF
  <SYM>_{0_5,1_0,2_0}_{LONG,SHORT}.TRS   target/stop per side for reward ratios 0.5x, 1x, 2x the target
Validation_Files/
  <SYM>_OOS.txt, <SYM>_Reserved.txt (if any), details file (T/S, thresholds for the 1:1 ratio only, spreads)
  Risk_Reward_{0_5,1_1,2_1}/
    <SYM>_ALL.txt                  complete series (IS + OOS)
    <SYM>_config.csv               Symbol, IRPath=./<SYM>_IR.txt, DataPath=./<SYM>_ALL.txt, Format, IS/OOS dates, TimeFrame
    <SYM>_IR.txt                   (not written by palsetup) the PAL export the user saves here; palvalidator reads it via IRPath
```

So the legacy hand-off point is `<SYM>_config.csv` plus the PAL export saved next to it. palvalidator's
`ValidatorConfigurationFileReader` reads exactly that config row, then parses the `IRPath` file.

Folding it into palvalidator would touch:

1. **Extract a library** (e.g. `libs/palsetup` or `libs/timeseries`): `QuantizationAnalyzer`, `TimeSeriesProcessor`,
   `StatisticsCalculator`, plus a new `minProfitability(T, S, Pf)` function. Give it a non-interactive API that returns
   {clean start, split series, long T/S, short T/S, long and short thresholds}. palsetup's `main` then calls the library,
   and its output files must stay byte-identical.
2. **palvalidator input path.** Today `ValidatorConfigurationFileReader` (`ValidatorConfiguration.cpp`) requires an IR file
   path, a data path and IS/OOS dates from a config file. A new mode would take OHLC data, run palsetup logic, run the search,
   and build `ValidatorConfiguration(security, system, isRange, oosRange)` directly.
3. **Formatting of T/S.** palsetup holds T/S as `decimal<8>` (prints `1.08202000`), while PAL prints `1.08202`. The writer
   "prints exactly as supplied" (§3.9), so a canonical rule is needed (I suggest trimming trailing zeros), and the AST must
   be built from that string.
4. **Threshold precision.** palsetup's threshold is a `decimal<8>` value (72.04542098). The reference computes it in
   `double` from T/S. Use one definition everywhere (I suggest `double`, computed from the T/S values actually used).
5. **Indicator mode (IBS) and intraday** in palsetup: the engine as designed handles OHLC only, so these stay out of scope
   unless the owner says otherwise.

---

## 5. Proposed module / file layout

`libs/patterndiscovery` **already exists**. It is an earlier, separate effort (`PatternTemplate`, `PatternUniverseSerializer`,
…) that is still built and linked by `src/palanalyzer` and `src/pattern_universe_generator`, and its CMake target is named
`patterndiscovery`. (`src/patterndiscovery` reuses the same `LIB_NAME`, links `pasearchalgo`, and is not added to the build.)
DESIGN §5.1's suggested location would collide with it. Proposal: a **new library `libs/palsearch`** (namespace
`mkc_palsearch`), with no dependency on `libs/patterndiscovery` or `libs/pasearchalgo`.

```
libs/palsearch/
  CMakeLists.txt                 static lib palsearch; palsearch_unit_tests (Catch2); added to the `tests` target
  PriceMatrix.h                  F1  contiguous double O/H/L/C + dates; built from OHLCTimeSeries (PALFormatCsvReader)
  TemplateCatalog.h/.cpp         F1,F8  RapidJSON load; (mode, per-mode Index) → points; canonical (global→per-mode) Index; shared-shape map
  SearchConfiguration.h          F1,F4,F5,F9,F10  one struct (§5.7) + palCompatible() preset
  CandidateWindow.h              F10  bars / duration / fraction / occurrenceProbability / full → first bar index
  OutcomeTable.h                 F3  per (side, T, S): outcome[t], exitBar[t]
  PalTradeSimulator.h            F3  delay-aware one-position walk (§5.4) → {trades, wins, maxCL}
  AcceptanceFilter.h             F4  threshold = 100·Pf/(Pf+T/S), minTrades, maxCL, optional min PF
  DelayPolicy.h                  F5  PalCompatible (default), BestWinRate, ZeroOnly, AllPassing
  RankingSignature.h/.cpp        F2  per-template matrix → per-bar ranking key + valid flag → key → bars
  TieExpansion.h                 F2,F9  Skip / Permute handling of tied rankings (§3.5)
  DiscoveredPattern.h            F6  internal record: side, mode, Index, ranking, delay, Index Date, stats, T/S strings
  PatternSearchEngine.h/.cpp     F2–F5,F7  orchestration; executor injected; deterministic merge + sort
  SearchSummary.h                F6c,F7  hypotheses per side/mode/delay, distinct rankings, eligible, candidates, survivors, runtime, settings
  PalExportWriter.h/.cpp         F6a  §3.9 text
  AstBuilder.h/.cpp              F6b  DiscoveredPattern → PriceActionLabPattern / PriceActionLabSystem via AstResourceManager
  test/
    OutcomeTableTest.cpp, PalTradeSimulatorTest.cpp   test 2 (DIA 12,060, UNG 6,240) using the existing parser
    IndexDateTest.cpp                                 test 3
    ParserFixtureTest.cpp                             test 1
    PalExportWriterTest.cpp, AstBuilderTest.cpp       tests 4, 5
    TemplateCatalogTest.cpp, RankingSignatureTest.cpp, DelayPolicyTest.cpp, AcceptanceFilterTest.cpp
    EngineVsReferenceTest.cpp                         test 6 (golden output generated by reference/regen.py --out)
    DeterminismTest.cpp                               tests 8, 9
    BacktesterAgreementTest.cpp                       test 10 / F11 (after the §8.6 decision)
src/palsearch/main.cpp           CLI (step 7): data + T/S + settings → export file and summary
tools/build_catalog.py           F8: keep the Python builder (copy of reference/build_catalog.py), not a C++ port
```

Mapping summary:

| Requirement | Files |
|---|---|
| F1 | PriceMatrix, TemplateCatalog, SearchConfiguration |
| F2 | RankingSignature, TieExpansion, PatternSearchEngine |
| F3 | OutcomeTable, PalTradeSimulator |
| F4 | AcceptanceFilter |
| F5 | DelayPolicy |
| F6 | PalExportWriter, AstBuilder, SearchSummary, DiscoveredPattern |
| F7 | SearchSummary (counted inside the engine); hand-off to `libs/statistics` in step 7 |
| F8 | TemplateCatalog, `tools/build_catalog.py` |
| F9 | `SearchConfiguration::palCompatible()`, TieExpansion |
| F10 | CandidateWindow |
| F11 | BacktesterAgreementTest, plus a `libs/backtesting` change only if the owner picks §8.6 option 1 |

Test fixtures: point the tests at `docs/pal-replacement/fixtures` through a compile definition, so the 7 MB export
is not copied into every build directory. (The existing `DATASET_FILES` copy pattern copies files into each test directory.)

Numeric type in the engine: `double`. Convert from `decimal<8>` exactly: the scaled `int64` divided by `1e8` is correctly
rounded, which gives the same double as Python's `float(str)`. Compute target and stop as `e * (1 + T/100)` in the same
operation order as `pal_ref.py`, so results are bit-identical with the reference.

---

## 6. Risks, open questions, and issues with DESIGN.md

### 6.1 DESIGN.md is stale or inconsistent

1. **Catalog counts.** §3.3, §3.10, §7 and §8.1 say 520 templates from 24 exports, five shared shapes, and Open Close 130 missing.
   The catalog has **521 from 42 exports**, **six** shared shapes (Close 7/40 added), and Open Close 130 recovered.
   CLAUDE.md already says 521.
2. **N2 says "469 templates"** for the DIA benchmark. This matches neither 545 nor 521. Which number is meant?
3. **§5.1 location** collided with the old `libs/patterndiscovery`, which has since been removed (§7.4); the plan uses `libs/palsearch`.

### 6.2 DESIGN.md vs the reference code (CLAUDE.md: raise, don't guess)

4. **No reference for Permute tie mode.** `pal_ref.generate` only implements **Skip**: `ranking_signatures` marks tied bars
   invalid. F9 / §3.5 Permute has no executable spec, and §3.10's recall figures were produced in Skip mode. Proposal:
   test 6 compares in Skip mode with a 500-bar window, and Permute gets its own unit tests (plus an optional extension to
   `pal_ref.py`, if the owner wants a reference).
5. **Output order.** N1 says "(Index Date desc, side, mode, Index, ranking)". The reference sorts by
   `(-IndexDate, family, index, conds)`, where `family` is the field-combination string (e.g. `C:C`, `HL:HL`), **not** the mode.
   Proposal: test 6 compares as **sets** (with full field equality), and the C++ uses the N1 order.
6. **Hypothesis count with shared shapes.** In `generate`, `emitted` only records **passing** rankings. A ranking from a shared
   shape that fails under the lower Index is therefore evaluated again under the higher Index, and `tested` / `eligible` count
   it twice. The DIA figures in §5.8 (834,540 / 149,236) include this double counting. F7 should define the count over
   distinct (ranking, delay) pairs. Then the C++ will differ from the reference by the duplicates, unless it reproduces them
   for test 6. Owner to choose.
7. **Win-% tolerance and rounding.** `verify_export.py` accepts `|w − PL| < 0.02`. The writer must round exactly as Python's
   `f"{x:.2f}"` (round-half-even on the binary double; C `printf("%.2f")` behaves the same). Test 2 in C++ should compare
   the **printed strings**.
8. **Threshold comparison.** The reference uses `w ≥ threshold − 1e-9` with a `double` threshold, while palsetup prints a
   `decimal<8>` value (§4 item 4). This only matters on exact ties, but the definition should be fixed.

### 6.3 Questions for the owner

9. ~~§8.6 backtester decision and the D8 fix~~: decided, see §7.
   ~~palsetup outputs to keep, reward ratios~~: decided, see §7.5–7.7.
10. ~~Multiple-testing scope~~ (decided, §7.8; original text kept below). **Multiple-testing scope (F7 / §5.8).** palvalidator's permutation tests run on the **out-of-sample** range
    (`main.cpp:527` passes `getOosDateRange()`), while the search runs in-sample. For an OOS test of the survivors, the family
    is the survivors, not the IS search space. The IS hypothesis count matters if selection bias is assessed **in-sample**
    (whole-search permutation, as §5.8 suggests). Which one is intended?
    Also, the existing corrections take `m` from the container size (`MultipleTestingCorrection.h:245, 480, 793 …`), with no
    way to inject a count. Masters / Romano-Wolf step-down uses the max statistic over the strategies present, so a count
    alone cannot be plugged in.
11. **palsetup outputs to keep** when it is folded in (data/TRS files for PAL itself?), and whether IBS-indicator and intraday
    modes are in scope for the search.
12. ~~UNG short anomaly~~ (decided, §7.8). **UNG short anomaly** (52 patterns below the palsetup threshold, §3.7): confirm that test 7 should use the observed
    threshold or a per-run override.

### 6.4 Implementation risks

13. **CSV line endings.** The fixtures are CRLF. `PALFormatCsvReader` uses fast-cpp-csv `io::CSVReader`. Step 2 must confirm
    that the reader handles `\r` (the first thing test 2 will reveal).
14. **Parser scale and speed.** The parser has never been run on a 12,060-pattern / 7 MB file in a test, and the lexer prints
    and continues on illegal characters instead of failing. Test 1 should also check that `Parse()` returns 0.
15. **Offsets ≥ 15.** `AstFactory` creates uncached leaves for them (still correct). With `maxDelay` up to 25 (PAL allows it),
    offsets reach 33. This works, but every leaf is a separate allocation.
16. **Large golden files.** Test 6 needs `regen.py --out` outputs (four runs). These are generated files of several MB.
    Either commit them, or generate them during the test run (which makes Python a test dependency).
17. **Fixture license / size in CI** (N4: "golden DIA fixtures run in CI"): the 7.3 MB DIA export is checked in; this is fine
    locally, but check repository size limits.

---

## 7. Decisions recorded (owner, 2026-12-05)

1. **§8.6 delay blocking: option 2.** The backtester keeps its current rule (a signal is taken when the position is flat on
   the signal bar, `SignalBar`). No delay-aware gate will be added. Consequences:
   - `delayBlockingRule` is a search-side setting only. The engine still uses PAL's formation-bar rule by default, so it
     reproduces PAL exports (tests 2, 6, 7).
   - Test 10 / F11 requires exact agreement **only for delay-0 patterns**. For delayed patterns it reports the differences
     (count, and the size of the Trades / win % / CL changes) and does not fail on them. It runs with `sameDayExits = true`,
     max hold 0 and no tick rounding (§2.2 D2, D3, D7). It uses the closed-position count (D5).
2. **D8 fixed.** `ClosedPositionHistory::getNumConsecutiveLosses()` (and `BackTester::getNumConsecutiveLosses()`) now
   return the **maximum** losing streak over the history. A win ends the current streak but no longer resets the
   reported value. The only production callers (`libs/patterndiscovery` `PatternDiscoveryTask.h`, `PatternEvaluationTask.h`,
   `PricePatternFactory.h`) compare it against a "max consecutive losers" limit or store it as CL, so they get the intended
   value now. The tests that encoded the old reset-on-win behaviour were updated, and a new section covers the
   longest-streak and move cases.

3. **palsetup becomes a library.** The parts that compute results (clean start, split, T/S, thresholds) move into a library
   used by both palsetup and palvalidator. palvalidator gets a self-contained mode (data → split → T/S → search →
   validation) in place of the config file + PAL export hand-off. The legacy config-file mode stays available.
4. **Legacy discovery code removed** (owner approved): `libs/patterndiscovery`, `src/pattern_universe_generator`,
   `src/patterndiscovery`, `src/palanalyzer`, and their entries in the top-level `CMakeLists.txt`. Nothing else in the
   tree depended on them. The two suites that were expected to fail (`pattern_generator_unit_tests`,
   `palanalyzer_unit_tests`) went with them. The name `libs/patterndiscovery` is now free, but §5 keeps `libs/palsearch`
   to avoid confusion with the removed code in git history.

5. **`libs/pasearchalgo` removed** as well (owner approved), with its top-level CMake entry and its README section.
   DESIGN.md N5 ("no dependency on `libs/pasearchalgo`") is now satisfied trivially.
6. **One target/stop pair per side.** The search uses only palsetup's computed long and short target/stop
   (the `_1_0_` TRS values written to `Risk_Reward_1_1`). The 0.5× and 2× variants are not searched. "1:1" is a legacy
   name: the computed target and stop are generally **not** equal (DIA long 1.08202 / 1.394308). Code and docs for the
   new engine will call this the **base target/stop**, not "1:1". It is one search per side, with one profitability
   threshold `100·Pf/(Pf + T/S)` per side.
7. **The self-contained mode still writes files:** the PAL-format export, `<SYM>_config.csv` (with `IRPath` pointing to that
   export) and `<SYM>_ALL.txt`. This keeps the legacy config-file mode, re-validation without a new search, and
   `palcodegen` working.

8. **DESIGN.md §8.8 (owner) settles the remaining questions:**
   - **Hypothesis count.** Validation corrects for the strategies tested out-of-sample (the survivors). This is what
     `libs/statistics` already does (`m` = container size), so step 7 needs **no** statistics changes. The search reports
     tested/eligible counts for diagnostics only. The search is never rerun under permutation.
   - **Reference comparison.** Compare as sets, and count shared-shape hypotheses once. `pal_ref.generate` was corrected
     to match. Verified: the old and corrected generators produce byte-identical DIA output on both sides (8,050 long,
     4,788 short). The counts with the current 521-template catalog and a 500-bar window are now **944,358** tested and
     **148,219** eligible per side, **identical for long and short**, as they should be. Before the fix they were
     955,626 / 149,593 long and 955,806 / 149,773 short.
   - **UNG short:** palsetup's threshold is used; the 52 known PAL patterns below it are reported as expected mismatches.
   - **Scope:** IBS-indicator mode is out; intraday is in.

9. **Intraday Index Date: `YYYYMMDDTHHMMSS`** (owner, option 1). For intraday data the export header carries the bar's
   real timestamp in the same ISO form palsetup writes in `<SYM>_config.csv` (e.g. `Index Date:20170215T093000`). Daily
   exports keep the 8-digit `YYYYMMDD` and parse exactly as before. Work for step 3:
   - `lexer.ll`: a timestamp token `[0-9]{8}T[0-9]{6}`, ahead of the integer rule.
   - `grammar.yy`: an alternative for `indexdatedesc` that accepts it.
   - `PatternDescription`: the Index Date becomes 64-bit in storage and getter (today the getter returns `unsigned int`).
     Its `hashCode` input is unchanged for daily data. Keep a way to tell date-only from date-time values.
   - Update callers of `getIndexDate()` if any truncate it.
   - The legacy PAL sequence-number pseudo-dates (`10000001`, …) remain readable as plain integers.

## 8. Unit test baseline

No C++ changed in this step. Baseline `make -j 10 tests` from `build/` (1 m 31 s wall time) built every suite and ran
ctest: **8 of 10 suites passed, 2 failed**. Both failures are in tools that the search engine does not touch:

| Suite | Result |
|---|---|
| timeseries, backtesting, concurrency, statistics (87 s), priceactionlab, patterndiscovery, palvalidator, palholdinganalysis | passed |
| `pattern_generator_unit_tests` | 3 failures in the "Real PAL Data Integration" cases (`CuratedGroupManagerTests.cpp:577`, `OptimizedPatternUniverseGeneratorTests.cpp:624, 658`): `PALAnalysisLoader` loads 0 patterns from `getPALAnalysisDataDir()`. Looks like an external data directory that is missing on this machine |
| `palanalyzer_unit_tests` | 1 failure, `PatternValidationEngineTests.cpp:549`: expected `INVALID_STRUCTURE_MALFORMED` (7), got 0 |

I did not investigate these further, because they are outside this step's scope. The owner confirmed both failures
are expected.

**After the D8 fix and the legacy removal:** a full `make -j 10` succeeds, and `make -j 10 tests` passes all
**7 of 7** remaining suites. After also removing `libs/pasearchalgo`, a full build and all 7 suites still pass.
This is the baseline for step 2.
