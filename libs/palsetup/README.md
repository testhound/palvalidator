# palsetup library: A Roadmap

This document is a roadmap to the C++ code in `libs/palsetup`: what each part does, how the parts
work together, and what must not change by accident. It is written for developers who need to
change or extend palsetup, `palsearch --setup`, or palvalidator's settings-file mode.

The full design is in [`docs/pal-replacement/DESIGN.md`](../../docs/pal-replacement/DESIGN.md),
mainly §9.1 (palsetup as a library), §9.2 (the settings file and palvalidator's settings mode) and
§9.3 (finding installed data files).

## Introduction

palsetup prepares a market's data for pattern search and validation. From one data file it:

1. loads the prices as given (not rounded), repairing only bars whose OHLC order is broken by
   less than a hundredth of the tick;
2. finds a *clean start*, the first bar from which the prices are on a realistic tick grid;
3. splits the bars after the clean start into in-sample, out-of-sample and reserved periods
   (by percentages or by dates);
4. bootstraps a profit target and stop for each side from the in-sample returns, and the
   profitability threshold they imply;
5. writes the files that PAL (the pattern search) and palvalidator (the validation) read.

The library holds all of that computation. It never asks questions. Everything comes from a
`SetupConfiguration`, so three programs can use it:

| Program | What it uses |
|---------|--------------|
| `palsetup` (`src/palsetup`) | Everything. `UserInterface` asks the questions and builds the `SetupConfiguration`; `main.cpp` calls the pipeline and also writes PAL's input files (`PAL_Files`). |
| `palsearch --setup` (`libs/palsearch/SearchCommandLine.cpp`) | The pipeline, then the search of the in-sample bars, then palsetup's validation files plus the pattern file. No `PAL_Files`. |
| `palvalidator` (`src/palvalidator`) | `TradeExitSettings` (the settings file's `exits` section) in settings-file mode, and `ResourceLocator` to find `permutation_test_policies.json`. |

Everything is in namespace `mkc_palsetup`. The CMake target is `palsetup_lib` (the name `palsetup`
belongs to the executable). It links `backtesting`, `statistics` and `timeseries`.

## Core components

### The request

* **`SetupConfiguration` (`PalSetupTypes.h`)**:
    * **Responsibilities**: The complete request: data file and format, symbol, timeframe (and
      intraday minutes), ROC holding period, the split (`SplitSpecification`), an optional tick
      and the clean-start settings. It is complete without any prompt.
    * **`SplitSpecification`**: a percent split (three percentages adding up to 100) or a date
      split (`inSampleEnd`, optional `outOfSampleEnd`, otherwise a reserve percentage), an optional
      in-sample start, and the minimum bar counts that only warn. `byDate()` tells them apart;
      `validate()` rejects an inconsistent request before any data is read.
    * **Interaction**: Built by `src/palsetup/UserInterface` from answers and command-line options,
      or by palsearch from its command line (`setupConfiguration()` in `SearchCommandLine.cpp`).
      Read by every stage of the pipeline.

* **Result types (`PalSetupTypes.h`)**: `CleanStartResult`, `SplitTimeSeriesData` (the three
  periods as `OHLCTimeSeries`), `DirectoryPaths`, `StatisticsResults`,
  `LongStatisticsResults`/`ShortStatisticsResults`/`CombinedStatisticsResults` (target, stop and
  the bootstrap settings used, `BootstrapRecord`), and the bid/ask spread types.

### The pipeline

* **`SetupPipeline` (`SetupPipeline.h`)**:
    * **Responsibilities**: The single entry point for palsetup's computation. Both commands call
      these functions in the same order:
        * `prepareSetup(config, log)` → `PreparedSetup`: load, clean start, plan the split, make
          the split, describe its dates. Everything except the bootstrap.
        * `computeTargetsAndStops(prepared)` → `CombinedStatisticsResults`: the bootstrapped long
          and short target and stop of the in-sample period.
        * `createOutputDirectories(prepared, root, palFiles)`: the directory tree, with or without
          `PAL_Files`.
        * `writeValidationOutputs(...)`: the validation files, the details file and the settings
          file. palsearch passes its own `search` section, its exit rules and the path of the
          pattern file it wrote.
        * `defaultTickerForFile()` (the leading letters of the file name: `QQQ_daily.txt` → `QQQ`)
          and `securityTickFor()` (the tick `SecurityAttributes` knows for a symbol).
    * **Interaction**: Calls the classes below. Progress and diagnostics go to the `log` stream,
      not to standard output, so palsearch can keep its own output clean.

### Loading and the clean start

* **`TimeSeriesProcessor` (`TimeSeriesProcessor.h`)**: Loads the data file through
  `CsvReaderFactory::loadOhlcTimeSeriesAsGiven`: prices exactly as in the file, as palsearch and
  palvalidator load them (DESIGN.md §5.11). A bar whose OHLC order is broken by less than a
  hundredth of the tick (adjustment residue) has its high and low widened to cover its open and
  close; the count is printed (`[Prices]`) and recorded in the settings file
  (`data.ohlcRepairedBars`). A larger violation is an error. It also validates the series and
  splits it into the three periods.
* **`CleanStartSelection` (`CleanStartSelection.h`)**: `selectCleanStart()` takes the known tick
  from the configuration or else from `SecurityAttributes` (without one, the analyzer estimates
  it from the data), adjusts the analysis window to the timeframe, and runs the quantization
  analysis. It throws if no clean start window is found.
* **`QuantizationAnalyzer` (`QuantizationAnalyzer.h`)**: The quantization-aware clean start.
  It skips the early bars whose prices are too coarse for the tick or whose trading is too thin,
  judged on windows of bars by five measures: tick relative to the median price, the share of
  moves below one tick, the number of distinct price levels, the share of zero-range bars
  (High = Low), and the share of low-volume bars. The measures count how often a problem occurs,
  so an isolated quiet day does not move the start. The measures use the tick as their tolerance,
  so the floating-point residue of adjusted prices is not counted as a price level.

### The split

* **`SplitPlan` (`SplitPlan.h`)**: `planSplit()` turns the request into bar indices for the three
  periods, `[first, end)` into the whole series, with its warnings. A date that cannot be used
  (outside the data, a start after its end, an empty period) throws `SplitError`, before any
  directory is made. `parseSplitBound()` reads `YYYYMMDD` or `YYYYMMDDTHHMMSS`;
  `describeSplitMethod()` gives the one-line description printed in summaries.
* **`SplitDates` (`SplitDates.h`)**: The first bar, last bar and bar count of each period, and
  `formatSplitDate()`, the date text the config CSV and the settings file share.

### Targets, stops and the threshold

* **`StatisticsCalculator` (`StatisticsCalculator.h`)**: The bootstrapped target and stop for each
  side, from the in-sample ROC series (`BootStrapIndicators.h` in `libs/statistics`). Both sides use
  one master seed, a hash of the in-sample ROC series; their random streams differ by a stage tag.
  The results are reproducible for the same data and split.
* **`ProfitabilityThreshold` (`ProfitabilityThreshold.h`)**: `profitabilityThreshold()` is
  `100·Pf/(Pf + T/S)` in `decimal<8>` with Pf = 2, the minimum win % at which a pattern with
  target T and stop S reaches profit factor Pf. This is the value the details file and the
  settings file hold; `libs/palsearch/test/ThresholdAgreementTest.cpp` proves that palsearch's
  `double` version accepts the same win percentages.

Targets and stops are **percentages** (1.77 means 1.77%), as PAL reads them.

### Outputs

* **`DirectoryManager` (`DirectoryManager.h`)**: The output tree (below).
  `riskRewardDirectoryName()` maps a target multiple ("0.5", "1.0", "2.0") to its
  `Risk_Reward_*` directory.
* **`FileOperations` (`FileOperations.h`)**: The original writers: the `.TRS` target/stop files,
  PAL's `<SYM>_IS.txt`, the validation data files, `<SYM>_config.csv` and the details file.
* **`BidAskAnalyzer` (`BidAskAnalyzer.h`)**: Bid/ask spread estimates on the out-of-sample
  period, for the details file.
* **`SettingsFile` (`SettingsFile.h`)**: `<SYM>_settings.json` (below), built from a
  `SetupRunRecord`. Also `fileContentHash()` (FNV-1a 64, used for the data file, the catalog and
  the validation files) and `decimalText()` (a decimal as palsetup prints it).
* **`TradeExitSettings` (`TradeExitSettings.h`)**: The settings file's `exits` section: same-day
  exits and the maximum holding period per side. palsearch writes the exit rules it searched with;
  palvalidator reads them back and shows them when it asks for the validation exit rules.
  (`holdingPeriod` elsewhere in the file is the ROC period, not a time limit on trades.)

### Shared utility

* **`ResourceLocator` (`ResourceLocator.h`)**: Finds a data file in a fixed order: command-line
  option, environment variable, then a list of conventional places the caller gives (for example
  the working directory, the installed `<prefix>/share/palvalidator`, the build tree). `executableDirectory()` and
  `installedDataDirectory()` give the places; and the result records where the file came from.
  palsearch uses it for the
  template catalog, palvalidator for `permutation_test_policies.json` (DESIGN.md §9.3). It lives
  here because both programs already link this library.

## Workflow

A palsetup run (`src/palsetup/main.cpp`):

1. **Request**: `UserInterface` asks for the file, format, symbol, timeframe, split and holding
   period (date-split options come from the command line) and builds a `SetupConfiguration`.
2. **Prepare**: `prepareSetup()` loads the data as given, selects the clean start, plans and
   makes the split. Errors in the split are reported here, before anything is written.
3. **Directories**: `createOutputDirectories(prepared, ".", true)`.
4. **Bootstrap**: `computeTargetsAndStops()`.
5. **PAL's inputs**: `FileOperations` writes the long and short `.TRS` files and `<SYM>_IS.txt`
   into each `PAL_Files/pal_N` directory.
6. **Validation files**: `writeValidationOutputs()`.

`palsearch --setup` does steps 2 and 4, searches the in-sample bars, then does step 3 without
`PAL_Files` (under `--output-dir`), writes the pattern file `<SYM>_IR.txt` into the target
multiple's `Risk_Reward_*` directory, and calls `writeValidationOutputs()` with its `search`
section, its exit rules and the pattern file's path.

## Output tree

```
<SYM>_Validation/
  <timeframe>/                     Daily, Weekly, Monthly, or Intraday_<minutes>
    Roc<holding period>/
      PAL_Files/                   palsetup only: PAL's inputs
        pal_1/ ... pal_8/          <SYM>_IS.txt and <SYM>_{0_5,1_0,2_0}_{LONG,SHORT}.TRS
      Validation_Files/
        Risk_Reward_0_5/           target × 0.5
        Risk_Reward_1_1/           target × 1.0
        Risk_Reward_2_1/           target × 2.0
                                   each: <SYM>_config.csv, <SYM>_ALL.txt (and <SYM>_IR.txt from palsearch)
        <SYM>_OOS.txt
        <SYM>_reserved.txt         if there is a reserved period
        <SYM>_Palsetup_Details.txt
        <SYM>_settings.json
```

palvalidator reads either the config CSV (legacy mode, run in a `Risk_Reward_*` directory) or the
settings file (`palvalidator --settings`).

## The split

The percent split is the default: the three percentages, of the bars after the clean start. The
date split comes from the palsetup (or palsearch) command line:

| Option | Meaning |
|--------|---------|
| `--is-end D` | Split by date: in-sample ends at the last bar on or before D (for a date, the last bar of that day). |
| `--oos-end D` | Out-of-sample ends at the last bar on or before D; everything after it is reserved. Needs `--is-end`. Without it, palsetup asks only for the reserve percentage (floored, of the bars from the in-sample start). |
| `--is-start D` | In-sample starts at the first bar on or after D (default: the clean start); also with a percent split. |
| `--min-is-bars N`, `--min-oos-bars N` | Warn (only) below N bars; defaults 1000 and 250, in both modes. |

D is `YYYYMMDD`, or `YYYYMMDDTHHMMSS` for intraday data. Errors, all raised before any directory is
made: a bound before the clean-start bar or after the last bar, a date-time on non-intraday data,
an in-sample end before its start, an empty out-of-sample period. For a date split, the
percentages printed and written to the details file are the shares the dates gave.

## The settings file

`<SYM>_settings.json` sits in `Validation_Files`, next to the details file. It is the one record of
the run: palvalidator's settings mode reads it instead of the config CSV. Both are written from the
same `SplitDates`, so their dates cannot disagree. Fields (`settingsVersion` 1; adding a field does
not change the version, changing or removing one does):

- `program`: name, version, `git describe` at configure time.
- `data`: the file (as given), its FNV-1a 64 content hash, file type and format name, timeframe
  (and intraday minutes), symbol, security tick, bar count, first and last bar.
- `cleanStart`: bar index and date, tick, where the tick came from.
- `split`: what was asked for, then what it gave. `method` is `percent` (with the three
  percentages) or `date` (`inSampleEnd`, `outOfSampleEnd` or `null`, and `reservedPercent` when
  there is no out-of-sample end), as typed; `inSampleStart` (or `null`); `minInSampleBars`,
  `minOutOfSampleBars` and the warnings given; then the actual bar count, first and last bar of
  the in-sample, out-of-sample and reserved periods (`null` dates for an empty period). Dates are
  written as in the config CSV.
- `holdingPeriod`: the ROC period of the bootstrap.
- `long`, `short`: target, stop, profit factor and threshold as exact decimal text (the same text
  as the `.TRS` files and the details file); `targetMultiples`, one per `.TRS` file, with its
  threshold; `bootstrap`: block length and master seed (a string, since 64-bit integers do not
  survive JSON readers that use doubles).
- `validationFiles`: each `Risk_Reward_*` directory relative to the settings file, its config CSV,
  `<SYM>_ALL.txt` and that file's hash, and `irFile` in the directory that holds the pattern file.
- `search` (palsearch only): the catalog and its hash, the sides, target multiple, search
  parameters and output paths.
- `exits` (palsearch only): `sameDayExits`, `maxHoldingBarsLong`, `maxHoldingBarsShort`, the
  search's exit rules.

## Testing

From `build/`:

```bash
make -j 10 palsetup_unit_tests && ./libs/palsetup/palsetup_unit_tests
ctest -R palsetup_golden_test --output-on-failure
```

* **`palsetup_unit_tests`**: the settings file (the same dates as the config CSV, the `exits`
  and `validationFiles` sections, the content hash), the threshold against palsetup's printed
  values, the split planner and its errors, that a date split gives the bootstrap exactly the
  in-sample bars, and the resource locator.
  The test files are listed by name in `CMakeLists.txt`; add a new one there.
* **`palsetup_golden_test`** (`src/palsetup/test/golden_test.sh`): **outputs must not change by
  accident.** It runs palsetup on `dataset/QQQ.txt` (daily) and `dataset/SSO_Hourly.txt` (hourly),
  each with a percent and a date split, and checks every output file against SHA-256 manifests,
  standard output (dataset path replaced), and the settings file as text (version, git and dataset
  path replaced). It then runs each case through `palsearch --setup`: every validation file must
  have palsetup's hash, and the settings file must equal palsetup's apart from `program`,
  `search`, `exits` and the `irFile` entry. After an intended, reviewed change, regenerate the
  golden files with `golden_test.sh --update`.
* `libs/palsearch/test/SetupModeTest.cpp` checks `palsearch --setup` against palsetup's golden
  settings files and `.TRS` values.

## Rules to preserve

* **No prompts in the library.** Questions belong in `src/palsetup/UserInterface`. Anything new
  must be expressible in `SetupConfiguration`, or palsearch cannot use it.
* **One computation, two programs.** palsetup and `palsearch --setup` must produce byte-identical
  validation files for the same request. Change the shared functions, never a copy in one program.
* **Exact decimal text.** Targets, stops and thresholds are `decimal<8>` and are written with
  `decimalText()`. Never format them through `double`.
* **Errors before writing.** Split problems must be detected in `prepareSetup()`, before any
  directory or file exists.
* **Diagnostics go to `log`.** Library code does not write to standard output directly.
