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
| `FileOperations.h/.cpp` | every output file: `.TRS` target/stop files, `<SYM>_IS.txt`, out-of-sample and reserved data, `<SYM>_config.csv`, `<SYM>_ALL.txt`, the details file |

**Outputs must not change by accident.** `src/palsetup/test/golden_test.sh` (ctest
`palsetup_golden_test`) runs palsetup on `dataset/QQQ.txt` (daily) and `dataset/SSO_Hourly.txt`
(hourly) and checks every output file against SHA-256 manifests made before the extraction. After an
intended, reviewed change, regenerate them with `--update`.
