# palsearch — PAL replacement search engine

`libs/palsearch` (namespace `mkc_palsearch`) is a C++ replacement for the pattern search in
Price Action Lab (PAL). Given in-sample OHLC data and a profit target and stop per side, it
searches a catalog of templates for price-action patterns that pass PAL's acceptance rules. It
reports each one with the same statistics PAL would (Trades, PL/PS, CL, Index Date) and writes
them in PAL's export format, so the existing validation pipeline can consume them without running
PAL.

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
| 2 | Simulation core: `OutcomeTable` + delay-aware simulator; acceptance test 2 | done |
| 3 | Outputs: `PalExportWriter` + `AstBuilder` from one `DiscoveredPattern`; acceptance tests 4 and 5 | done |
| 4 | Catalog loader + ranking-signature search, one side at a time; equals the reference generator for Close mode | done |
| 5 | All four modes, both sides, delay policy, filters: exact match with the reference (test 6), PAL recall tracked (test 7) | done |
| 6 | Parallelism and determinism: one task per template, ordered merge (tests 8, 9) | done |
| 7 | `palsearch` command (export + run summary); AST list for palvalidator | **done** |
| 9a–9d | palsetup as a library (`libs/palsetup`); settings file; date split; `palsearch --setup` | **done** |
| 9e | Threshold unification in validation | **done** |
| 10 | Backtester agreement: delay-blocking setting, tick-rounded exits, acceptance test 10 | done |
| 10b | Exit rules: same-day exits, maximum holding period, nominal threshold for time exits, `"exits"` settings section, test 10 as a grid | done |
| 9f | palvalidator's settings-file mode (`palvalidator --settings`) and exit rules in every method (DESIGN.md §9.2) | done |
| 9g | Installed template catalog and policies.json: `--catalog` optional (`PALSEARCH_CATALOG`, `<prefix>/share/palvalidator`, build-tree copy); palvalidator `--permutation-policies` (`permutation_test_policies.json`) with the same lookup (DESIGN.md §9.3) | done |
| 9h | Thin driver `palpipeline` (DESIGN.md §9.4) | design for review |
| 8, 11 | Catalog expansion, window options | not started |

Step 2 built the **simulation core the search uses to score candidates**. Step 3 built the
**outputs**: the PAL-format text export and the AST handed to validation, both produced from the
same `DiscoveredPattern` record. Both came first (DESIGN.md §9) and were checked against PAL's own
exported patterns, which isolated the data loading, every trade rule and the output formats
before any search code existed. Step 4 built **the search** (`PatternSearchEngine`) and checked it
against the Python reference for Close mode. Step 5 checks all four search modes and both sides
against the reference (acceptance test 6, exact) and tracks how many of PAL's own patterns the
search recovers (test 7). Step 6 runs the templates in parallel with identical output for any
thread count (tests 8 and 9). Step 7 adds the `palsearch` command (`src/palsearch`), which writes
the PAL-format export palvalidator reads today, and the run summary.

Step 9d adds `palsearch --setup`: from the whole data file, palsearch does what palsetup does,
through `libs/palsetup` (symbol-aware rounding, clean start, split by percentages or dates,
bootstrapped target/stop and threshold), searches the in-sample bars with their real times (also
intraday) and writes what palvalidator reads, as palsetup + PAL would: under `--output-dir`
(default `.`) palsetup's `<SYM>_Validation/<timeframe>/Roc<N>/Validation_Files` tree with the same
files palsetup writes there (in each `Risk_Reward_*`: `<SYM>_config.csv` and `<SYM>_ALL.txt`; then
`<SYM>_OOS.txt`, `<SYM>_reserved.txt`, `<SYM>_Palsetup_Details.txt`) through the library's writers,
the export of the searched sides as `<SYM>_IR.txt` in the target multiple's `Risk_Reward_*`
directory (the file the config CSV names), and `<SYM>_settings.json` with a `search` section
(catalog and fingerprint, sides, target multiple, search parameters, outputs) and a
`validationFiles` section (step 9f-2, written by palsetup too: each `Risk_Reward_*` directory
relative to the settings file, its config CSV, `<SYM>_ALL.txt` and that file's FNV-1a 64 hash, and
`irFile` in the directory of the export). There are no
`PAL_Files` (PAL's inputs). The run summary goes with them (DESIGN.md §9.5): a relative `--summary`
is resolved against `--output-dir` (an absolute one is used as given); without `--summary` it is
printed and, with `--output-dir`, also written to `<output-dir>/<SYM>_search_summary.txt`. The
settings file (`search.outputs.summary`) and the summary's header (`summary file:`) record the path. Everything comes from the command line; it never prompts. Without
`--setup` the command is unchanged.

```
palsearch --setup --data QQQ.txt --catalog pal_template_catalog.json --split 60,30,10 --out QQQ_IR.txt
palsearch --setup --data QQQ.txt --catalog pal_template_catalog.json \
          --is-start 20211001 --is-end 20231231 --oos-end 20241231 --out QQQ_IR.txt
palsearch --setup --data SSO_Hourly.txt --format tradestation --timeframe Intraday \
          --intraday-minutes 60 --is-end 20120507T150000 --reserve 20 --holding-period 2 --out SSO_IR.txt
```

`--catalog` is optional (step 9g, DESIGN.md §9.3): without it palsearch uses `PALSEARCH_CATALOG`,
else the installed `<prefix>/share/palvalidator/pal_template_catalog.json`, else the copy next to the
binary in the build tree. A named but missing catalog is an error, and the summary prints the file
used, its source and its FNV-1a 64 fingerprint. palvalidator finds
`permutation_test_policies.json` (formerly `policies.json`) the same way: `--permutation-policies`,
`PALVALIDATOR_PERMUTATION_POLICIES`, the working directory, installed, then the build-tree copy. It
uses the built-in defaults if none is found. Until the end of step 11 the old name is read, with a
warning.

`SetupModeTest` checks that the settings file (data, clean start, split, target, stop, threshold,
bootstrap seed) equals palsetup's golden settings file for the same request, that the target
multiples match palsetup's `.TRS` values, that nothing reads standard input, and that the exports
are byte-identical to the classic command given the same target/stop, threshold and period by hand
(daily and intraday). `palsetup_golden_test` runs each palsetup golden case through
`palsearch --setup` too: every validation file must have palsetup's SHA-256, and the settings file
must equal palsetup's apart from `program`, `search`, `exits` and the `irFile` entry of
`validationFiles`.

## How the search works (DESIGN.md §5.2)

For each template (an ordered set of `(field, offset)` price points) in the catalog:

1. **Ranking signatures.** On every bar, rank the template's prices from highest to lowest. Bars
   with tied prices are skipped, since no strict chain can hold on them. Bars with the same ranking
   satisfy exactly the same `P1 > P2 > ... > Pk` pattern, so grouping bars by ranking yields, in
   one pass, every pattern the template can produce together with every bar on which it formed.
2. **Candidates.** A ranking is a candidate if it occurs in the candidate window (PAL's Search
   Depth). Its Index Date is the latest bar in the window on which it occurs.
3. **Scoring.** For each candidate and each delay `d = 0..5`, simulate it with the shared
   `OutcomeTable` for its side, starting from the ranking's formation bars
   (`PalTradeSimulator`). This gives Trades, win % and CL for every delay. Evaluation always uses
   the whole in-sample history, not just the window.
4. **Acceptance.** Apply the filters (profitability threshold, minimum trades, maximum CL) and
   choose the delay (`DelayPolicy`).
5. **Output.** Build an AST for each accepted pattern and write the PAL-format export.

There is no per-pattern scan of the history and no per-bar evaluation of conditions. The
`OutcomeTable` makes each trade an O(1) lookup.

### What exists today

| Component | Role in the search | Step |
|-----------|--------------------|------|
| `PriceMatrix` | The price data every template is ranked on | 2 |
| `OutcomeTable` | Trade outcomes for every bar, computed once per side and shared by all candidates (step 3 above) | 2 |
| `PalTradeSimulator` | Scores one candidate at one delay (step 3 above) | 2 |
| `PalPercent.h` | Win % as PAL rounds it, for the acceptance comparison and the export text | 2 |
| `TemplateCatalog` | The templates, loaded from `pal_template_catalog.json`, in (mode, Index) order | 4 |
| `RankingSignatures` | Step 1 above: one template's rankings and their bars | 4 |
| `PatternSearchEngine` | Steps 2–4 above, one side (`searchSide`) or every configured side (`search`), optionally on an executor; `SearchConfiguration` holds the settings | 4–6 |
| `AcceptanceFilter`, `DelayPolicy` | Step 4 above: PAL's filters and the pluggable delay choice | 4, 5 |
| `DiscoveredPattern` | The record of one accepted pattern, the single source of both outputs (step 5 above) | 3 |
| `PalExportWriter` | The PAL-format text export (step 5 above) | 3 |
| `AstBuilder` | The priceactionlab AST for validation, identical to what the parser builds (step 5 above) | 3 |
| `IndexDate` | Daily (`YYYYMMDD`) and intraday (`YYYYMMDDTHHMMSS`) Index Dates (step 2 above) | 3 |
| `ConditionPattern` | **Verification aid, not part of the search core** (see below) | 2 |

**`ConditionPattern`** reads a pattern from a parsed PAL export (`fromAst()`) and evaluates it
condition by condition. The search never does this, since it works from ranking groups. It exists
so PAL's own patterns can be fed through the search's simulator: the golden tests for acceptance
test 2 (simulation) and test 3 (Index Date), the writer round-trip (test 4, through the test helper
`discoveredFromAst()`), and later the comparison of search output with PAL's export. A "verify
this export" CLI mode or palvalidator could also use it. It is the only class that reads the
priceactionlab AST, and the search core must not depend on it. (`AstBuilder` depends on the AST
too, but only to produce it.)

## Files

| File | Purpose |
|------|---------|
| `PalSearchTypes.h` | Basic value types: `Side` (Long/Short), `PriceField` (Open/High/Low/Close), `PricePoint` (field + bar offset), `GreaterThanCondition` (`lhs > rhs`). |
| `PriceMatrix.h/.cpp` | Read-only OHLC data as four contiguous `double` arrays plus timestamps. `fromTimeSeries()` builds one from an `OHLCTimeSeries`. It also looks up bars by timestamp or date. |
| `OutcomeTable.h/.cpp` | For one (side, target %, stop %), the outcome (Win / Loss / Unresolved) and exit bar of a trade signalled on every bar. It is computed once and shared by every pattern with those settings. DESIGN.md §3.6 rules 1–5, plus the exit rules (`ExitRules`): exit kind (stop, target, time) and nominal profit units per signal. Two constructors: PAL's unrounded prices, or prices rounded as the backtester rounds them (`ExitPriceRounding`). |
| `PalTradeSimulator.h` | One-position-at-a-time simulation from a pattern's formation bars and delay, producing `TradeStatistics` (trades, wins, max consecutive losses). DESIGN.md §3.6 rules 6–7. |
| `ConditionPattern.h/.cpp` | *Verification aid.* A pattern as a list of `GreaterThanCondition`s plus side, target and stop. `fromAst()` reads a parsed `PriceActionLabPattern` from `libs/priceactionlab`. It also provides the delay, firing bars and formation bars, and `withoutDelay()`. |
| `PalPercent.h` | PAL's win-percentage rounding and formatting, using exact integer arithmetic. |
| `IndexDate.h/.cpp` | An Index Date as the 64-bit integer the AST stores: `YYYYMMDD` (daily) or `YYYYMMDDHHMMSS` (intraday, written `YYYYMMDDTHHMMSS`). Encodes from a bar's date or timestamp, validates, formats. |
| `DiscoveredPattern.h/.cpp` | One accepted pattern: file name, template Index, Index Date, side, exact target and stop (`num::DefaultNumber`), the chain conditions with the delay applied, Trades, traded-side win % (hundredths) and CL. The search's provenance is derived from the conditions: `delay()`, `points()`, `searchMode()` and `fieldFamily()`. `validate()` rejects anything that could not be written and parsed back. |
| `PalExportFormat.h/.cpp` | The export's text conventions, shared by the writer and `AstBuilder`: separator, field names, exact target/stop text, PL/PS text, and the check that a file name is readable by the parser. |
| `PalExportWriter.h/.cpp` | Writes the PAL "Code For Selected Patterns" export (DESIGN.md §3.9), in the order given. |
| `TemplateCatalog.h/.cpp` | `SearchMode`, `Template` and the catalog: loads `pal_template_catalog.json` (RapidJSON), validates it (2–16 points, no repeated point, smallest offset 0, unique (mode, Index)) and orders it by (mode, Index). `classifySearchMode()` recognises a mode from a set of points. |
| `RankingSignature.h/.cpp` | `RankingSignatures`: for one template, every bar's strict ranking of the points (4 bits per position in a `RankingKey`), bars with ties skipped, grouped by ranking. `chainConditions()` turns a ranking into conditions with a delay. |
| `AcceptanceFilter.h` | Minimum (nominal) win %, minimum trades, maximum consecutive losers, optional minimum profit factor (nominal, `wins·T / (losses·S)` without time exits; off by default, and it cannot bind at or below Pf = 2); `profitabilityThreshold()` is palsetup's `100·Pf/(Pf + T/S)`. |
| `DelayPolicy.h` | `DelayPolicy` interface; `PalCompatibleDelayPolicy` (DESIGN.md §3.8, the default) and `FirstPassingDelayPolicy` (an alternative). |
| `SearchConfiguration.h` | The search settings (DESIGN.md §5.7): file name, per-side target/stop/minimum profitability, candidate window, maximum delay, delay-blocking rule, exit-price rounding symbol, same-day exits, maximum holding period per side (`exitRules(side)`; library default palvalidator's, the palsearch command sets PAL's; `usePalTradingRules()` sets all of PAL's), minimum trades, maximum consecutive losers, search modes. |
| `DelayBlockingRule.h` | `SignalBar` (default) / `PalFormationBar` (DESIGN.md §8.6). |
| `ExitRules.h` | Same-day exits and maximum holding period (library default, palvalidator's: no, 8 bars; `ExitRules::pal()`: yes, none, the palsearch command's default). |
| `ExitPriceRounding.h/.cpp` | Targets and stops as the backtester's broker computes and rounds them: the same `ProfitTarget`/`StopLoss` classes, and the execution tick from `computeExecutionTick` (`PriceTickPolicies.h`) with the policy choices `BacktesterStrategy` exposes (`BrokerTickRules`). It names no tick policy itself (DESIGN.md §8.12). |
| `PatternSearchEngine.h/.cpp` | The search. `searchSide()` produces a `SideSearchResult` (patterns in PAL's export order; rankings, tested and eligible counts in total, per search mode and per delay); `search()` runs every configured side into a `SearchResult` with totals. Both take an optional `IParallelExecutor*` (nullptr = the calling thread). `palExportOrder()` is the output order. |
| `AstBuilder.h/.cpp` | Builds `PriceActionLabPattern`s and a `PriceActionLabSystem` from `DiscoveredPattern`s exactly as `PalParseDriver` would from the export text. |
| `SearchSummary.h/.cpp` | The run summary (DESIGN.md F6c, F7): settings, and per side the rankings, tested and eligible hypotheses and patterns, in total, per mode and per delay, plus the runtime, then every pattern with trades, win %, nominal profit factor, CL and time exits. In-sample diagnostics only (DESIGN.md §8.8). |
| `SearchCommandLine.h/.cpp` | The `palsearch` command: `parseSearchCommandLine()` (throws `CommandLineError`), `searchUsage()`, `loadPrices()` (any format `libs/timeseries` reads, optional in-sample period, optional palsetup rounding by symbol) and `runSearchCommand()`. In the library so the tests can run the whole command; `src/palsearch/main.cpp` only maps errors to exit codes. |
| `CMakeLists.txt` | Static library `palsearch`, linking `priceactionlab`, `timeseries` and `concurrency`, and the `palsearch_unit_tests` target. The executable is `src/palsearch` (target `palsearch_cli`, output `palsearch`). |
| `test/TestPriceData.h` | Helpers for small synthetic price series (`makePrices`, `flat`). |
| `test/PalTestSupport.h` | Parsing PAL text or files with the existing parser, `discoveredFromAst()` (parsed pattern → `DiscoveredPattern`), and `astDifference()` (compares two ASTs including the description, which `operator==` ignores). |
| `test/OutcomeTableTest.cpp` | Entry, target, stop, same-bar conflict, unresolved and short-side rules. |
| `test/PalTradeSimulatorTest.cpp` | Position blocking, delay blocking under both rules (formation bar, signal bar), unresolved trades under both rules, max consecutive losses. |
| `test/ExitRulesTest.cpp` | Same-day exits, time exits (win, loss, exactly flat, last active bar, no exit bar), the first order's tick without same-day exits, time exits in the statistics, the nominal threshold and profit factor, and bit-for-bit equality with PAL's measures without time exits. |
| `test/ExitPriceRoundingTest.cpp` | Execution ticks by date, the broker's target/stop and rounding, the DIA trade rounding turns into a loss, and the tick of an order that fills on a later bar. |
| `test/BacktesterAgreementTest.cpp` | Acceptance test 10: every pattern of the production search (SignalBar, tick-rounded exits), DIA and UNG, both sides, for each exit configuration of a grid (same-day exits yes/no × max hold none, 8/8, 5/12), backtested with `PalStrategy` configured the same way: Trades, win % and CL equal. The default run covers PAL's exit rules and the production defaults (about 1.5 minutes); the other four combinations are hidden under `[test10grid]`. Run the full grid, `palsearch_unit_tests "[test10]"` (about 4.5 minutes), before committing any change to the exit or simulation code. `PALSEARCH_TEST10_VERBOSE=1` prints a line per case; a hidden `[test10debug]` case prints one pattern's trades from both. |
| `test/ConditionPatternTest.cpp` | Strict `>` evaluation, delay handling, reading parsed long and short patterns. |
| `test/PalPercentTest.cpp` | Half-up rounding and formatting. |
| `test/PalExportFixtureTest.cpp` | Golden acceptance tests 2 and 3: PAL's exported DIA and UNG patterns, simulated by the search's simulation core. |
| `test/IndexDateTest.cpp` | Daily and intraday encoding, formatting and validation. |
| `test/PalExportWriterTest.cpp` | Exact long and short blocks, PL/PS text, target/stop text, intraday Index Date, whole-file layout, rejected patterns. |
| `test/AstBuilderTest.cpp` | Built AST equals the parse of the writer's text; left-nested AND; description values; `astDifference()` catches description-only differences. |
| `test/PalExportRoundTripTest.cpp` | Golden acceptance tests 4 and 5 on the DIA and UNG exports. |
| `test/TemplateCatalogTest.cpp` | Loading the real catalog (521 templates, per-mode counts, order, mode classification) and rejecting invalid catalogs. |
| `test/RankingSignatureTest.cpp` | Rankings and groups on synthetic data, ties skipped, groups cross-checked with `ConditionPattern`. |
| `test/DelayPolicyTest.cpp` | Profitability threshold, acceptance filter and profit factor, both delay policies. |
| `test/PatternSearchEngineTest.cpp` | Shared shapes evaluated once under the lower Index, the candidate window, configured values, intraday Index Dates, field family, both sides, profit factor. |
| `test/ThresholdAgreementTest.cpp` | palsetup's printed thresholds and the recomputed ones accept the same win percentages (up to 2,000 trades). |
| `test/ReferenceGeneratorTest.cpp` | Golden step 4 test: Close-mode search vs the reference generator's output (as a set, plus tested/eligible counts and the whole export text). |
| `test/SearchCommandLineTest.cpp` | Step 7: option parsing and every error; the command's exports equal the reference outputs (both thread modes) and the summary's counts; the AST list built from the search equals the parse of the export (12,838 patterns); intraday source data (`dataset/SSO_Hourly.txt`) with an in-sample period; `loadPrices`. |
| `test/DeterminismTest.cpp` | Step 6. Also checks that the per-mode and per-delay counts add up. Acceptance test 8: identical counts and export text for DIA and UNG on the calling thread, pools of 1, 2, 3, 8 and all hardware threads, `std::async` and repeated runs; the both-sides search equals the golden outputs. Errors in a task reach the caller. Acceptance test 9: DIA runtime, single-threaded vs all threads, printed, with identical output. |
| `test/FullCatalogTest.cpp` | Step 5. Acceptance test 6: all modes, both sides, DIA and UNG, 500-bar window, exactly equal to the reference (gzipped golden files, read with zlib). Acceptance test 7: recall of PAL's patterns, which must not fall below the reference's figures (DESIGN.md §3.10), with identical statistics wherever ranking and delay agree; prints a summary line per case. |

## Rules maintainers must preserve

These rules were measured against PAL and are checked by the golden tests. Do not "simplify"
them.

### Trade simulation (DESIGN.md §3.6)

- **Entry** is at the open of the bar after the signal bar: `entry = Open[t+1]`.
- **Long:** target = `entry * (1 + T/100)`, stop = `entry * (1 - S/100)`.
  **Short** is mirrored: target = `entry * (1 - T/100)`, stop = `entry * (1 + S/100)`.
- **Exit prices** (DESIGN.md §8.6). In production each trade's target and stop are computed and
  rounded exactly as the backtester's broker does it (`ExitPriceRounding`): in `decimal<8>` from the
  entry, then rounded to the security's execution tick (DIA: 1/8 before 1997-06-01, 1/16 before
  2001-04-09, then cents). The order that can fill on the entry bar is rounded with the entry bar's
  tick; one that fills on a later bar k, with bar k-1's (the bar it is placed on). With
  `--pal-compatible` (and in the reference comparisons) the prices are PAL's: unrounded, in double.
- **Exits are checked** with each bar's High and Low, from the entry bar itself with **same-day
  exits** (PAL's rule and palsearch's default), otherwise from the bar after it (`--same-day-exits
  no`, as palvalidator's default and the generated WealthLab 8 code; `ExitRules`, DESIGN.md §3.6,
  §8.6). Touching a level counts: for a long, `Low <= stop` or `High >= target`.
- **Maximum holding period** N per side (palsearch's default 0 = none, as PAL; palvalidator's
  default 8/8): the stop and target are
  active up to bar `t+1+N`; a trade still open then exits at `Open[t+2+N]` (a *time exit*, the
  backtester's market-on-open exit), a win if its return is positive (exactly the entry price is a
  loss), unresolved if that bar is past the data. Each trade also has its profit in nominal units
  (`OutcomeTable::profitUnits`: +1 target, -1 stop, a time exit's return / T or / S).
- **Stop is checked first.** If target and stop are both hit on the same bar, the trade is a
  loss.
- A trade with no exit by the last bar is **unresolved** and is not counted.
- **One position at a time, with delay** (`DelayBlockingRule`, DESIGN.md §8.6). A pattern with
  delay `d` (its smallest bar offset) fires on signal bar `t` when its undelayed ranking held on the
  formation bar `f = t - d`. After a trade that exited on bar `e`:
  - **SignalBar** (production default): the signal is taken if `t >= e`, i.e. flat on the signal
    bar. An unresolved trade stays open to the end of the data and blocks every later signal. This
    is how `libs/backtesting` and the generated strategy code trade a pattern; with production exit
    prices the search's Trades, win % and CL equal the backtester's (acceptance test 10).
  - **PalFormationBar** (`--pal-compatible`): PAL's rule, `f >= e`; an unresolved trade does not
    block (PAL's rule 5 as the reference implements it). Used only to compare with PAL's exports and
    the reference; the backtester does not implement it.
  - For `d = 0` the rules are the same, and a signal on the exit bar itself is allowed.
  (This replaces the earlier decision, SURVEY.md §7, to keep the search and the backtester on
  different rules.)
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

### The search (DESIGN.md §3.4, §5.2)

- **Candidates come from the window, evaluation from the whole history.** A ranking is a
  candidate only if it occurs in the last `candidateWindowBars` bars (0 = the whole in-sample
  history). Its Index Date is its latest occurrence. Its statistics always use every bar.
- **Ties:** a bar where two of the template's prices are equal is skipped (the production tie mode;
  the PAL-compatible "permute ties" mode of DESIGN.md §3.5 is not implemented yet). The reference
  generator does the same.
- **One evaluation per ranking.** A chain produced by two templates (a shape shared by two Indexes,
  e.g. Close 5 and 24) is reported under the lower (mode, Index) and counted once in
  `tested`/`eligible`. Only templates whose shape another selected template has can collide, so
  only their candidates go through the de-duplication in the merge.
- **Parallelism and determinism (DESIGN.md §5.9, N1).** One task per template (chunks of 2
  templates), both sides in the same task from one ranking pass; the two `OutcomeTable`s are built
  once and shared. Tasks write only their own result slot. The merge walks the templates in
  (mode, Index) order, so the result never depends on which task finished first; each side is then
  sorted into `palExportOrder`. Without an executor the search runs on the calling thread, which is
  the mode for an outer parallel loop (e.g. one market per task); never nest the two. An exception
  in a task is stored and rethrown after every task has finished.
- **Counts:** `tested` = (ranking, delay) pairs simulated; `eligible` = those with at least
  `minTrades` signal bars inside the data.
- **Tolerances:** the filter accepts `win% >= threshold - 1e-9`, and the delay policy replaces a
  delay only if `win% > best + 1e-9` (both on the nominal win %). Both match the reference exactly; don't change one without the
  other.
- **Time exits and the threshold** (owner decision, DESIGN.md §3.7): the minimum profitability is
  compared with the *nominal* win % `100·G/(G+L)` (`TradeStatistics::nominalWinPercent`): G counts
  target exits plus time-exit gains / T, L stop exits plus time-exit losses / S, so passing means a
  nominal profit factor `G·T/(L·S) >= Pf`. Without time exits it is PAL's win % test, bit for bit
  (`ExitRulesTest` checks every win/trade count up to 200). The reported win % stays the
  backtester's (return > 0). The delay policy ranks by the nominal win % (identical without time
  exits).
- **Threshold:** in production palsetup supplies the minimum profitability. Its printed values
  differ from `profitabilityThreshold()` by up to 5e-8. Both use the same target and stop (palsetup's
  are `decimal<8>` and printed exactly); palsetup computes `100·2/(2 + T/S)` in `decimal<8>`, rounding
  T/S and each step to 8 decimals (half up), while `profitabilityThreshold()` uses `double`. That
  reproduces all four fixture values exactly. The golden tests use the `double` value, as
  the reference does. `ThresholdAgreementTest` proves by enumeration that, for both fixtures and
  sides, no win % achievable with up to 2,000 trades is accepted by one value and rejected by the
  other.
- **Output order** (`palExportOrder`): Index Date newest first, then field family, then Index, then
  conditions. This is the reference's order, so the golden test can compare whole files.

### Export text and ASTs (DESIGN.md §3.9, §5.6)

- **One source for both outputs.** The writer and `AstBuilder` take the same `DiscoveredPattern`
  and get every printed value from `PalExportFormat`. Don't compute a value separately in either
  one.
- **Layout:** title line, 130-dash separator, a line holding one space, then per pattern: the
  description line, an empty line, the conditions, the three entry/target/stop lines, the
  separator and the one-space line. Line endings are `\n` (`writeFile()` opens the file in binary
  mode so this holds on Windows too).
- Conditions always say `BARS AGO`. PAL sometimes writes `DAYS AGO`, and the parser accepts both.
- **PL/PS:** see the rounding rule above. The traded side has two decimals and the other side is
  trimmed (`PL:76.00%  PS:24%`).
- **Target and stop** are printed exactly from the decimal value, with trailing zeros removed
  (`1.08202`, `2.5`, `3`). Never format them through `double`. The Python reference prints them
  the same way (`_fmt_pct_value`).
- **AST shape:** AND chains nest to the left (`And(And(c1, c2), c3)`), nodes come from an
  `AstResourceManager`, and a decimal written without a point goes through
  `getDecimalNumber(int)`, as the grammar does. The system uses `SmallestVolatilityTieBreaker`
  with the tie-breaker off, as `PalParseDriver` does.
- **File names:** after `File:` the parser's lexer reads any run of characters other than space,
  tab, CR and LF as the file name (`BRK-B_IS.txt`, `^GSPC_IS.txt` and `1QQQ_IS.txt` are all
  fine). `validate()` rejects an empty name or one containing whitespace, since it couldn't be
  read back.
- **Index Date:** the AST stores `YYYYMMDD` for daily data and `YYYYMMDDHHMMSS` for intraday data,
  as a 64-bit integer (`PatternDescription::getIndexDate()` returns `unsigned long long`). The
  export writes intraday dates as `YYYYMMDDTHHMMSS`, which the lexer reads as one token.

### Numerics (DESIGN.md N3)

- Prices are stored as `double`. The conversion from `num::DefaultNumber`
  (`dec::decimal<8>`) gives the double nearest to the decimal value, the same as Python's
  `float()`, so comparisons agree with the reference.
- Never round prices before comparing them.
- The target/stop arithmetic in `OutcomeTable.cpp` mirrors `pal_ref.py` operation for operation,
  so the computed levels are bit-identical to the reference. Keep that order if you touch it.

## The `palsearch` command

```bash
build/src/palsearch/palsearch --data DIA_IS.txt --catalog docs/pal-replacement/reference/pal_template_catalog.json \
    --long 1.08202,1.394308 --short 1.197429,1.211169 \
    --long-min-profitability 72.04542098 --short-min-profitability 66.91972159 \
    --out DIA_patterns.txt --summary DIA_summary.txt
```

- Targets, stops and minimum profitabilities come from palsetup. Without `--*-min-profitability`
  the threshold is computed from T and S, which differs from palsetup's printed value by up to 5e-8
  (see the search rules above).
- The default candidate window is the whole in-sample history; `--pal-compatible` sets PAL's 500
  bars. PAL's tie handling is not implemented yet: ties are always skipped.
- Production statistics are the backtester's: `--delay-blocking SignalBar` and `--exit-prices tick`
  (rounded to the tick of `--symbol`, or of the file name's leading letters; a symbol without
  security attributes is an error unless `--exit-prices unrounded`). The exit rules default to
  PAL's, `--same-day-exits yes` and `--max-hold 0` (`--max-hold-long`/`--max-hold-short` for one
  side; 0 = none): patterns are searched with PAL's exit rules, and the validation exit rules are
  chosen when palvalidator runs (DESIGN.md §8.6, §9.2 decision 2). `--pal-compatible` switches to
  `PalFormationBar`, unrounded prices and the 500-bar window; each can still be given explicitly.
  The summary records all of them and lists every pattern with its trades, win %, nominal profit
  factor, CL and time exits. With `--setup` the settings file gets a top-level `"exits"` section
  (`sameDayExits`, `maxHoldingBarsLong`, `maxHoldingBarsShort`), the search's exit rules;
  `palvalidator --settings` shows them for reference when it asks for the validation exit rules.
  Its `"holdingPeriod"` is palsetup's ROC period, not a time limit.
- `--out` writes both sides in one file (one header, long blocks then short blocks);
  `--out-long`/`--out-short` write one side each. palvalidator reads any of them through its
  config file's `IRPath`, unchanged.
- Data: palsetup's `<SYM>_IS.txt` (PAL format, the default) holds exactly the prices PAL searched.
  palsetup's intraday `<SYM>_IS.txt` numbers its bars instead of giving times, so for intraday data
  read the source file (`--format tradestation --timeframe Intraday`) and give the in-sample period
  with `--from`/`--to`; `--symbol` applies palsetup's rounding for that symbol.
- Runs on all hardware threads; `--single-threaded` for an outer parallel loop.
- Exit codes: 0 success, 1 error, 2 bad command line (with the usage text).
- **palvalidator integration.** palvalidator consumes a `PriceActionLabSystem`. The search's
  patterns give one directly with `AstBuilder().buildSystem(result.allPatterns())`, identical to
  parsing the export (tested on 12,838 patterns). palvalidator itself is unchanged in this step.

## Thread safety

`PriceMatrix`, `OutcomeTable`, `TemplateCatalog` and the delay policies are immutable after
construction and can be shared freely between threads. `PalTradeSimulator` is stateless. The
search takes an injected executor from `libs/concurrency` and creates no threads of its own. It
passes an explicit chunk size to `parallel_for_chunked`, whose automatic size is at least 512 and
would put all ~520 templates in one task. See SURVEY.md §3 for the other hazards (the
`BoostRunnerExecutor` singleton).

Runtime of the full DIA search, both sides, all modes (test 9, 32 hardware threads under WSL2):

| Window | Patterns | Hypotheses | Single-threaded | 32 threads |
|--------|----------|------------|-----------------|------------|
| 500 bars | 12,838 | 1,888,716 | 0.30 s | 0.034 s |
| Whole history | 16,214 | 9,772,224 | 0.35 s | 0.042 s |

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

  | Fixture | Patterns | Test 2: simulation exact | Test 3: holds on Index Date | Test 4: blocks written exactly | Test 5: ASTs equal |
  |---------|----------|--------------------------|-----------------------------|--------------------------------|--------------------|
  | DIA (`DIA_IR_1_1_Delay5.txt`) | 12,060 | 12,060 | 11,817 | 12,060 (and the whole file) | 12,060 |
  | UNG (`UNG_Patterns_1_1_Delay5.txt`) | 6,240 | 6,240 | 5,750 | 6,240 (and the whole file) | 6,240 |

  Test 4 compares against PAL's file with `DAYS AGO` replaced by `BARS AGO`. Test 5 compares the
  built AST both with the parse of PAL's file and with the parse of the writer's own output.
- **Reference generator outputs** (step 4 Close mode as text; step 5 all modes as `.txt.gz`) are in
  `docs/pal-replacement/fixtures/reference_output/`, made by `regenerate.sh` there. Rerun it after
  changing the catalog or the reference generator, and update the counts in
  `ReferenceGeneratorTest.cpp` and `FullCatalogTest.cpp`. `regenerate.sh` also records a fingerprint of
  `pal_template_catalog.json` (`catalog_fingerprint.txt`); the test fails, naming `regenerate.sh`, if
  the catalog has changed since.

  | Case | Window | Patterns | Tested | Eligible |
  |------|--------|----------|--------|----------|
  | DIA long | 500 | 1,278 | 92,334 | 21,773 |
  | DIA short | 500 | 786 | 92,334 | 21,773 |
  | DIA long | whole history | 1,657 | 365,046 | 26,285 |
  | DIA short | whole history | 1,003 | 365,046 | 26,285 |
  | UNG long (min trades 10) | 500 | 527 | 70,128 | 11,779 |
  | UNG short (min trades 10) | 500 | 820 | 70,128 | 11,779 |
  | UNG long (min trades 10) | whole history | 574 | 253,698 | 12,469 |
  | UNG short (min trades 10) | whole history | 897 | 253,698 | 12,469 |

  All modes, 500-bar window (test 6), and recall of PAL's patterns (test 7):

  | Case | Patterns | Tested | Eligible | PAL rankings recovered | Same ranking and delay | Not in PAL |
  |------|----------|--------|----------|------------------------|------------------------|------------|
  | DIA long | 8,050 | 944,358 | 148,219 | 6,208 / 6,243 (99.4%) | 5,809 (93.0%) | 1,842 |
  | DIA short | 4,788 | 944,358 | 148,219 | 4,506 / 4,529 (99.5%) | 4,355 (96.2%) | 282 |
  | UNG long | 3,523 | 683,250 | 83,171 | 1,828 / 1,853 (98.7%) | 1,645 (88.8%) | 1,695 |
  | UNG short | 5,321 | 683,250 | 83,171 | 4,266 / 4,387 (97.2%) | 3,775 (86.0%) | 1,055 |

  UNG short includes the 52 PAL patterns below palsetup's threshold (expected mismatches; 48 of
  them are not recovered).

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
  `AstResourceManager` are in `mkc_palast`. Only `ConditionPattern.cpp` reads the AST and only
  `AstBuilder.cpp` produces it. Keep the search core independent of both.
- Public functions throw `std::invalid_argument` on invalid input (non-positive target or stop,
  empty pattern, unsupported AST nodes).
- Do not use, extend or copy code from the removed legacy pattern-discovery libraries
  (`libs/pasearchalgo`, `libs/patterndiscovery`).
- "1:1" is a legacy name. The search uses one *base target/stop* per side, and the two are
  usually not equal.

## Planned files (later steps)

SURVEY.md §5 proposes the rest of the layout:

- `CandidateWindow` (the window forms of DESIGN.md §5.10) and `TieExpansion` (PAL-compatible tie
  mode).
- palvalidator's self-contained mode (data → palsetup → search → validation), after palsetup becomes
  a library (DESIGN.md §9 step 9; SURVEY.md §7 decisions 3 and 7).

Update this README as each step lands.
