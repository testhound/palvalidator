# libs/palsetup

palsetup's computing code, as a library (docs/pal-replacement/DESIGN.md §9.1). The `palsetup`
command (`src/palsetup`) is a thin wrapper: it asks its questions (`UserInterface`), prints, and
calls this library. `palsearch --setup` uses it too (step 9d). The request
(`SetupConfiguration` with its `SplitSpecification`, percentages or dates) is complete without any
prompt; only `src/palsetup/UserInterface` asks questions.

Everything is in namespace `mkc_palsetup`; the CMake target is `palsetup_lib`.

| File | Contents |
|------|----------|
| `PalSetupTypes.h/.cpp` | `SetupConfiguration`, `CleanStartConfig`/`CleanStartResult`, `SplitTimeSeriesData`, `StatisticsResults`, spread types |
| `TimeSeriesProcessor.h/.cpp` | loading (symbol-aware rounding via `CsvReaderFactory`) and the in-sample / out-of-sample / reserved split |
| `QuantizationAnalyzer.h/.cpp` | the quantization-aware clean start |
| `CleanStartSelection.h/.cpp` | `selectCleanStart()`: tick from the configuration or SecurityAttributes, intraday window, error if none |
| `StatisticsCalculator.h/.cpp` | bootstrapped long and short target/stop (`BootStrapIndicators.h`) |
| `BidAskAnalyzer.h/.cpp` | bid/ask spread estimates on the out-of-sample data |
| `DirectoryManager.h/.cpp` | the `<SYM>_Validation/...` directory tree |
| `FileOperations.h/.cpp` | the original output files: `.TRS` target/stop files, `<SYM>_IS.txt`, out-of-sample and reserved data, `<SYM>_config.csv`, `<SYM>_ALL.txt`, the details file |
| `ProfitabilityThreshold.h/.cpp` | `profitabilityThreshold()`: 100·Pf/(Pf+T/S) in decimal<8>, the value the details file prints |
| `SplitDates.h/.cpp` | `SplitDates`: first/last bar and bar count of each period; `formatSplitDate()` |
| `SplitPlan.h/.cpp` | `planSplit()`: the period boundaries for a percent or date split, its errors and warnings; `parseSplitBound()` |
| `SettingsFile.h/.cpp` | `<SYM>_settings.json` (step 9b); an optional `search` section (step 9d) |
| `SetupPipeline.h/.cpp` | `prepareSetup()` (load, clean start, plan, split) and `computeTargetsAndStops()`: palsetup's computation without prompts, used by palsetup and `palsearch --setup` (step 9d); `defaultTickerForFile()`, `securityTickFor()` |

## Split (step 9c)

Percent split (the default, unchanged): the interactive percentages, of the bars after the clean
start. Date split, on the palsetup command line:

| Option | Meaning |
|--------|---------|
| `--is-end D` | split by date: in-sample ends at the last bar on or before D (a date: the last bar of that day) |
| `--oos-end D` | out-of-sample ends at the last bar on or before D; everything after it is reserved. Needs `--is-end`. Without it palsetup asks only for the reserve percentage (floored, of the bars from the in-sample start, as before) |
| `--is-start D` | in-sample starts at the first bar on or after D (default: the clean start); also with a percent split |
| `--min-is-bars N`, `--min-oos-bars N` | warn (only) below N bars; defaults 1000 and 250, in both modes |

D is `YYYYMMDD`, or `YYYYMMDDTHHMMSS` for intraday data. Errors (before any directory is made): a
bound before the clean-start bar or after the last bar, a date-time on non-intraday data, the in-sample
end before its start, an empty out-of-sample period. For a date split the in-sample/out-of-sample/reserved
percentages printed and written to the details file are the shares the dates gave.

## Settings file

palsetup writes `<SYM>_settings.json` in the `Validation_Files` directory, next to the details
file. palvalidator still reads `<SYM>_config.csv`; both are written from the same `SplitDates`, so
their dates cannot disagree. Fields (`settingsVersion` 1):

- `program`: name, version, `git describe` at configure time.
- `data`: file (as given), FNV-1a 64 content hash, file type and format name, timeframe (and
  intraday minutes), symbol, security tick, bar count, first and last bar.
- `cleanStart`: bar index and date, tick, tick source.
- `split`: what was asked for, then what it gave. `method` is `percent` (with the three percentages)
  or `date` (`inSampleEnd`, `outOfSampleEnd` or `null`, and `reservedPercent` when there is no
  out-of-sample end), as typed; `inSampleStart` (or `null`); `minInSampleBars`, `minOutOfSampleBars`
  and the `warnings` given; then the **actual** bars, first and last bar of in-sample, out-of-sample
  and reserved (`null` dates when a period is empty). Dates are written as in the config CSV:
  `YYYYMMDD`, or `YYYYMMDDTHHMMSS` for intraday.
- `holdingPeriod`.
- `long`, `short`: target, stop, profit factor and threshold as exact decimal text (the same text as
  the `.TRS` files and the details file); `targetMultiples`, one per `.TRS` file (0.5, 1.0, 2.0 ×
  target) with its threshold; `bootstrap`: block length and master seed (a string, since 64-bit
  integers do not survive JSON readers that use doubles). Both sides use the same seed (a hash of the
  in-sample ROC series); their random streams differ by stage tag.

**Outputs must not change by accident.** `src/palsetup/test/golden_test.sh` (ctest
`palsetup_golden_test`) runs palsetup on `dataset/QQQ.txt` (daily) and `dataset/SSO_Hourly.txt`
(hourly), each with a percent and a date split, and checks every output file against SHA-256 manifests made before the extraction, stdout
(dataset path replaced), and the settings file as text (version, git and dataset path replaced). After
an intended, reviewed change, regenerate them with `--update`. `palsetup_unit_tests` checks the
threshold against the fixture values and that the settings file and config CSV hold the same dates.
