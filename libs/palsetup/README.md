# libs/palsetup

palsetup's computing code, as a library (docs/pal-replacement/DESIGN.md §9.1). The `palsetup`
command (`src/palsetup`) is a thin wrapper: it asks its questions (`UserInterface`), prints, and
calls this library. `palsearch` and palvalidator will use it from step 9d.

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
| `SettingsFile.h/.cpp` | `<SYM>_settings.json` (step 9b) |

## Settings file

palsetup writes `<SYM>_settings.json` in the `Validation_Files` directory, next to the details
file. palvalidator still reads `<SYM>_config.csv`; both are written from the same `SplitDates`, so
their dates cannot disagree. Fields (`settingsVersion` 1):

- `program`: name, version, `git describe` at configure time.
- `data`: file (as given), FNV-1a 64 content hash, file type and format name, timeframe (and
  intraday minutes), symbol, security tick, bar count, first and last bar.
- `cleanStart`: bar index and date, tick, tick source.
- `split`: method (`percent` until step 9c), the three percentages, and the **actual** bars, first
  and last bar of in-sample, out-of-sample and reserved (`null` dates when a period is empty). Dates are
  written as in the config CSV: `YYYYMMDD`, or `YYYYMMDDTHHMMSS` for intraday.
- `holdingPeriod`.
- `long`, `short`: target, stop, profit factor and threshold as exact decimal text (the same text as
  the `.TRS` files and the details file); `targetMultiples`, one per `.TRS` file (0.5, 1.0, 2.0 ×
  target) with its threshold; `bootstrap`: block length and master seed (a string, since 64-bit
  integers do not survive JSON readers that use doubles). Both sides use the same seed (a hash of the
  in-sample ROC series); their random streams differ by stage tag.

**Outputs must not change by accident.** `src/palsetup/test/golden_test.sh` (ctest
`palsetup_golden_test`) runs palsetup on `dataset/QQQ.txt` (daily) and `dataset/SSO_Hourly.txt`
(hourly) and checks every output file against SHA-256 manifests made before the extraction, stdout
(dataset path replaced), and the settings file as text (version, git and dataset path replaced). After
an intended, reviewed change, regenerate them with `--update`. `palsetup_unit_tests` checks the
threshold against the fixture values and that the settings file and config CSV hold the same dates.
