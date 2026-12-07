# palsetup

`palsetup` prepares one market's data for pattern search and validation. From a data file it
finds the usable history (the *clean start*), splits it into in-sample, out-of-sample and reserved
periods, bootstraps a profit target and stop for each side from the in-sample returns, and writes:

- the input files Price Action Lab (PAL) needs to search for patterns (`PAL_Files`), and
- the files palvalidator needs to validate the patterns PAL finds (`Validation_Files`).

This directory holds only the program: the questions it asks (`UserInterface`) and what it
prints (`main.cpp`). All the computation is in [`libs/palsetup`](../../libs/palsetup/README.md),
which `palsearch --setup` uses too.

> **palsetup or palsearch?** palsetup is the first step of the workflow that uses PAL itself.
> To search without PAL, use [`palsearch --setup`](../palsearch/README.md): it does the same
> setup, searches the patterns, and writes the same validation files, ready for palvalidator.

## Building and installing

From the repository's `build/` directory:

```bash
make -j 10 palsetup            # builds build/src/palsetup/palsetup
sudo make install              # installs palsetup (with palsearch and PalValidator) in <prefix>/bin
```

## Usage

```
palsetup [options] DATAFILE FILE-TYPE
```

| Argument | Meaning |
|----------|---------|
| `DATAFILE` | The market's price data (OHLC bars), the whole history. |
| `FILE-TYPE` | The file's format: `1` CSI, `2` CSI extended, `3` TradeStation, `4` Pinnacle, `5` PAL, `6` WealthLab. |

| Option | Meaning |
|--------|---------|
| `--is-end D` | Split by date: in-sample ends at the last bar on or before D. |
| `--oos-end D` | Out-of-sample ends at the last bar on or before D; the rest is reserved. Needs `--is-end`. Without it, palsetup asks for the reserve percentage. |
| `--is-start D` | In-sample starts at the first bar on or after D (default: the clean start). Works with either split method. |
| `--min-is-bars N` | Warn if the in-sample period has fewer than N bars (default 1000). Only a warning. |
| `--min-oos-bars N` | Warn if the out-of-sample period has fewer than N bars (default 250). Only a warning. |
| `--stats-only` | Print the statistics only; create no directories and write no files. |
| `--indicator` | Write PAL's input files with an indicator (IBS, Internal Bar Strength) instead of prices. palsetup asks which indicator. |

D is `YYYYMMDD` (meaning the whole day) or, for intraday data, `YYYYMMDDTHHMMSS`. Options that
take a value accept `--opt value` and `--opt=value`. Without a date option the split is by
percentages, which palsetup asks for.

palsetup looks the symbol up in the security attributes to find its tick. An unknown symbol
gets a warning and the default equity tick ($0.01). Prices are always used as given, never
rounded (DESIGN.md §5.11); the tick only sets the clean-start analysis's scale and the OHLC
repair: a bar whose order is broken by less than a hundredth of the tick (adjustment residue)
has its high and low widened. palsetup prints how many (`[Prices]`), and the settings file
records it (`data.ohlcRepairedBars`). The `[Tick]` line and the details file's `TickSource` say
where the tick came from: `SecurityAttributes`, `DefaultEquityTick`, `Configured` or `Inferred`.

### The questions

palsetup first prints the file's date range, then asks (press Enter for the default):

| Question | Default | Asked |
|----------|---------|-------|
| Ticker symbol | The letters at the start of the file name (`QQQ_daily.txt` → `QQQ`) | always |
| Time frame: `D`aily, `W`eekly, `M`onthly, `I`ntraday | `D` | always |
| Minutes per intraday bar (1–1440) | 90 | intraday only |
| Indicator (`I` = IBS) | `I` | with `--indicator` |
| In-sample % | 60 | percent split |
| Out-of-sample % | 40 | percent split |
| Reserved % (the three must add up to 100) | 0 | percent split, and date split without `--oos-end` |
| Holding period (bars) | 1 | always |

The *holding period* is the period, in bars, of the returns (rate of change) the target and stop
are computed from; it is the `Roc<N>` in the output directory. It is not a limit on how long
trades are held.

The percentages are of the bars after the clean start. For a date split palsetup prints the shares
the dates gave instead.

### Examples

Interactive, with the defaults:

```bash
palsetup QQQ.txt 5
```

A date split: in-sample to the end of 2023, out-of-sample through 2024, the rest reserved. Only the
symbol, time frame and holding period are asked:

```bash
palsetup --is-end 20231231 --oos-end 20241231 QQQ.txt 5
```

The answers can be piped, which is how the golden test runs it. Here: default symbol and time
frame, a 60/30/10 split, holding period 1:

```bash
printf '\n\n60\n30\n10\n\n' | palsetup QQQ.txt 5
```

Intraday data (TradeStation format, 60-minute bars, 70/30/0 split, holding period 2):

```bash
printf '\nI\n60\n70\n30\n0\n2\n' | palsetup SSO_Hourly.txt 3
```

Statistics only, to look at the targets and stops before writing anything:

```bash
palsetup --stats-only QQQ.txt 5
```

## Output

palsetup writes into the current directory:

```
QQQ_Validation/
  Daily/                              Daily, Weekly, Monthly or Intraday_<minutes>
    Roc1/                             Roc<holding period>
      PAL_Files/                      PAL's inputs, copied into eight directories so that
        pal_1/ ... pal_8/             several PAL instances can run in parallel:
          QQQ_IS.txt                    the in-sample data, in PAL format
          QQQ_0_5_LONG.TRS ...          the target and stop files (below)
      Validation_Files/               palvalidator's inputs
        Risk_Reward_0_5/              one directory per target multiple (0.5, 1.0, 2.0)
        Risk_Reward_1_1/                QQQ_config.csv: symbol, file names, period dates
        Risk_Reward_2_1/                QQQ_ALL.txt: the whole data series, as loaded
        QQQ_OOS.txt                   the out-of-sample data
        QQQ_reserved.txt              the reserved data (only if there is a reserved period)
        QQQ_Palsetup_Details.txt      everything palsetup computed, for people to read
        QQQ_settings.json             the same as a machine-readable record (below)
```

- **`.TRS` files** hold a target and a stop in percent, one per line (CRLF, as PAL reads them):
  `<SYM>_<multiple>_<LONG|SHORT>.TRS` for the target multiples 0.5, 1.0 and 2.0 of the base
  target, with the same stop.
- **`<SYM>_config.csv`** names the pattern file palvalidator reads (`./<SYM>_IR.txt`, PAL's output,
  which you put in that `Risk_Reward_*` directory), the data file and the in-sample and
  out-of-sample dates.
- **`<SYM>_Palsetup_Details.txt`** lists the clean start, the split, each side's target, stop and
  profitability threshold (the minimum win % a pattern needs), the return statistics, and the
  estimated bid/ask spread of the out-of-sample period.
- **`<SYM>_settings.json`** records the data file and its hash, the clean start, the split as asked
  for and as made, the targets, stops, thresholds and bootstrap settings, and the validation
  directories. `PalValidator --settings` reads it instead of the config CSV.
  [`libs/palsetup/README.md`](../../libs/palsetup/README.md) describes every field.

palsetup also prints a summary: the clean start, the split with its dates, any warnings, and the
long and short statistics, targets and stops.

### Next steps

1. Run PAL on each `PAL_Files/pal_N` directory with the matching `.TRS` file, and save its patterns
   as `<SYM>_IR.txt` in the `Risk_Reward_*` directory of the target multiple used.
2. In that directory, run `PalValidator` (it reads `<SYM>_config.csv`), or
   `PalValidator --settings ../<SYM>_settings.json`.

## Errors

palsetup prints `Error: ...` and exits with status 1, before creating any directory, when:

- the data cannot be read, or contains duplicate timestamps or impossible prices (for example a
  high below the low);
- no clean start is found;
- the split cannot be made: a date before the clean start or after the last bar, a date-time on
  daily data, an in-sample end before its start, or an empty in-sample or out-of-sample period.

A wrong command line prints the usage text. Percentages that do not add up to 100 are asked for
again. A period shorter than `--min-is-bars` or `--min-oos-bars` is only a warning.

## Source and tests

| File | Contents |
|------|----------|
| `main.cpp` | The run: parse and ask (`UserInterface`), then the library's pipeline (`prepareSetup`, `computeTargetsAndStops`, `createOutputDirectories`, `writeValidationOutputs`), PAL's input files, and the printed results. |
| `UserInterface.h/.cpp` | The command line, the questions, and everything printed. |
| `test/golden_test.sh` | The golden test (ctest `palsetup_golden_test`). |

**Outputs must not change by accident.** The golden test runs palsetup on `dataset/QQQ.txt`
(daily) and `dataset/SSO_Hourly.txt` (hourly), each with a percent split and a date split, and
compares every output file (SHA-256), the printed output and the settings file with the files in
`test/golden/`. It then runs `palsearch --setup` on the same cases, whose validation files must be
identical. After an intended and reviewed change, regenerate the golden files:

```bash
cd build && ctest -R palsetup_golden_test --output-on-failure      # run it

# regenerate, from the repository root
src/palsetup/test/golden_test.sh build/src/palsetup/palsetup dataset src/palsetup/test/golden --update \
    --palsearch build/src/palsearch/palsearch docs/pal-replacement/reference/pal_template_catalog.json
```

The library's own unit tests are `palsetup_unit_tests` (see `libs/palsetup/README.md`).
