# palsearch

`palsearch` searches a market's price history for price-action patterns, the way Price Action Lab
(PAL) does, and writes them in PAL's export format so palvalidator can validate them. It replaces
running PAL.

With `--setup` it does the whole preparation as well: from one data file it finds the usable
history, splits it into in-sample, out-of-sample and reserved periods, computes each side's
profit target, stop and profitability threshold (as palsetup does), searches the in-sample period,
and writes everything palvalidator needs. palsearch never asks questions; everything comes from
the command line.

This directory holds only `main.cpp`, which maps errors to exit codes. The command itself is in
[`libs/palsearch`](../../libs/palsearch/README.md) (`SearchCommandLine`), and the setup in
[`libs/palsetup`](../../libs/palsetup/README.md).

## Building and installing

From the repository's `build/` directory:

```bash
make -j 10 palsearch_cli       # builds build/src/palsearch/palsearch
sudo make install              # installs palsearch, palsearch_helper.sh and the template catalog
```

`make install` puts `palsearch` and `palsearch_helper.sh` in `<prefix>/bin` and the template
catalog in `<prefix>/share/palvalidator/pal_template_catalog.json`.

## The usual workflow

```bash
# 1. Setup and search: in-sample to the end of 2023, out-of-sample through 2024, the rest reserved
palsearch --setup --data QQQ.txt --is-end 20231231 --oos-end 20241231 --output-dir QQQ_Search

# 2. Validate: in the directory of the pattern file, with the settings file palsearch wrote
cd QQQ_Search/QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_1_1
PalValidator --settings ../QQQ_settings.json
```

palvalidator asks for the validation exit rules (and shows the ones the search used). To
validate with both same-day-exit settings, run it twice, answering "no" and then "yes"; the
results go to separate directories.

`palsearch_helper.sh [--force] [--profile NAME|FILE] DATAFILE [-- palsearch options]` does step 1
interactively: it asks for the symbol, format and split dates, runs palsearch into a new
`<SYM>_Search_<Mon>_<DD>_<YYYY>_<HHMM>` directory, and prints the two validation commands, one per
same-day-exits setting. Anything after `--` is passed to palsearch. It ends like this:

```
Done. To validate, run both (same-day exits no, then yes):

  cd QQQ_Search_Dec_08_2026_1645/QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_1_1
  PalValidator --settings ../QQQ_settings.json --profile standard --same-day-exits no
  PalValidator --settings ../QQQ_settings.json --profile standard --same-day-exits yes

The results go to separate <Method>_SameDayExit_False/ and <Method>_SameDayExit_True/ directories; the profile answers every other question, and --same-day-exits overrides its value.
```

`--profile` sets the validation profile in those commands (default `standard`, the installed profile
with today's defaults). `--profile none` leaves it out, and PalValidator asks its other questions. A
profile file (a value containing `/` or ending in `.json`) must exist when the script starts and is
printed as an absolute path; a name is looked up by PalValidator. The script does not run
PalValidator. `palsearch_helper.sh --help` prints the full usage.

## Usage

```
palsearch --setup --data FILE [split and setup options] [search options] [output options]
palsearch --data FILE (--long T,S | --short T,S | both) [search options] [output options]
```

The first form (*setup mode*) is the normal one. The second (*classic mode*) searches a file that
is already the in-sample period, with the target, stop and threshold given by hand, for example
palsetup's `<SYM>_IS.txt` with the values from its details file.

`palsearch --help` lists every option and is the authority; the tables below cover the common
ones. Percentages are plain numbers: `--long 1.08,1.39` means a 1.08% target and a 1.39% stop.

### Data

| Option | Meaning |
|--------|---------|
| `--data FILE` | The price data. With `--setup`, the whole history; otherwise the in-sample period. |
| `--format NAME` | `pal` (default), `tradestation`, `csi`, `csi-extended`, `pinnacle`, `wealth-lab`. |
| `--timeframe NAME` | `Daily` (default) or `Intraday`. |
| `--intraday-minutes N` | Bar length in minutes; required for intraday data with `--setup`. |
| `--symbol SYM` | The security, for its attributes only: the tick of `--exit-prices tick` and of the OHLC repair. Default: the letters at the start of the file name (`QQQ_daily.txt` → `QQQ`); a symbol not in SecurityAttributes uses the 0.01 equity tick. Prices are always used as given; a bar whose OHLC order is broken by less than a hundredth of the tick is repaired (its high and low widened), and the summary reports how many. |

### Setup mode (`--setup`)

| Option | Meaning |
|--------|---------|
| `--split IS,OOS,RES` | Percent split of the bars after the clean start (default `60,40,0`). |
| `--is-end D` | Split by date: in-sample ends at the last bar on or before D. |
| `--oos-end D` | Out-of-sample ends at the last bar on or before D; the rest is reserved. |
| `--reserve P` | Date split without `--oos-end`: reserve the last P% (default 0). |
| `--is-start D` | In-sample starts at the first bar on or after D (default: the clean start). |
| `--min-is-bars N`, `--min-oos-bars N` | Warn below N bars (defaults 1000 and 250). |
| `--holding-period N` | Period of the returns the target and stop are computed from (default 1). Not a limit on trades. |
| `--side long\|short\|both` | Sides to search (default both). |
| `--target-multiple M` | Search with 0.5, 1.0 (default) or 2.0 times the base target. |
| `--output-dir DIR` | Where to write the output tree (default `.`). |
| `--settings FILE` | Settings file name (default `<SYM>_settings.json` in `Validation_Files`). |

D is `YYYYMMDD` (the whole day) or, for intraday data, `YYYYMMDDTHHMMSS`.

### Classic mode

| Option | Meaning |
|--------|---------|
| `--long T,S`, `--short T,S` | Target and stop of a side, in percent. At least one side. |
| `--long-min-profitability P`, `--short-min-profitability P` | The minimum win %, as palsetup prints it. Default: `100·2/(2 + T/S)` computed from T and S. |
| `--from WHEN`, `--to WHEN` | Search only this period of the file (inclusive). |
| `--name NAME` | The `File:` name written in the export (default: the data file's name). |

### Search settings

| Option | Default | Meaning |
|--------|---------|---------|
| `--catalog FILE` | see below | The template catalog. |
| `--modes LIST` | all | Template families: `Close,HighLow,Mixed,OpenClose`. |
| `--window N` | 0 | Report only patterns that occurred in the last N bars; 0 = anywhere in the in-sample period. |
| `--max-delay N` | 5 | Try each pattern shifted back by 0 .. N bars. |
| `--min-trades N` | 9 | Minimum number of trades. |
| `--max-consecutive-losers N` | 4 | Maximum run of losing trades. |
| `--min-profit-factor X` | 0 (off) | Minimum profit factor. |
| `--same-day-exits yes\|no` | yes | May the stop or target fill on the entry bar (PAL's rule). |
| `--max-hold N` | 0 (none) | Exit a trade still open N bars after its entry bar at the next open. `--max-hold-long` / `--max-hold-short` for one side. |
| `--exit-prices tick\|unrounded` | tick | Round each trade's target and stop to the security's tick, as the backtester does. |
| `--delay-blocking SignalBar\|PalFormationBar` | SignalBar | When a delayed pattern's next signal may be taken after a trade; SignalBar is how the backtester trades. |
| `--pal-compatible` | | PAL's own settings: `--window 500`, `PalFormationBar`, unrounded exit prices. For comparisons with PAL. |
| `--single-threaded` | | Run on one thread (default: all hardware threads). |

The exit rules default to PAL's (same-day exits, no holding limit): patterns are searched as PAL
would, and the validation exit rules are chosen when palvalidator runs.

### Output

| Option | Meaning |
|--------|---------|
| `--out FILE` | Write both sides to one export file, long patterns first. |
| `--out-long FILE`, `--out-short FILE` | One side per file. |
| `--summary FILE` | Write the run summary to FILE instead of printing it. A relative FILE is under `--output-dir` when that is given. |

### The template catalog

The search uses a fixed catalog of PAL's templates. palsearch finds it in this order:

1. `--catalog FILE`;
2. the environment variable `PALSEARCH_CATALOG`;
3. the installed copy, `<prefix>/share/palvalidator/pal_template_catalog.json` (next to the `bin`
   directory palsearch is in);
4. the copy next to the executable in the build tree.

A catalog named by `--catalog` or `PALSEARCH_CATALOG` must exist. The summary prints which file
was used and its fingerprint.

## Examples

Setup mode with a percent split, writing into the current directory:

```bash
palsearch --setup --data QQQ.txt --split 60,30,10
```

Intraday data (TradeStation format, 60-minute bars), split by date, 20% reserved, holding period 2:

```bash
palsearch --setup --data SSO_Hourly.txt --format tradestation --timeframe Intraday \
          --intraday-minutes 60 --is-end 20120507T150000 --reserve 20 --holding-period 2
```

Long side only, with twice the base target:

```bash
palsearch --setup --data QQQ.txt --split 60,30,10 --side long --target-multiple 2.0 --output-dir out
```

Classic mode on palsetup's in-sample file, with the targets, stops and thresholds from its details
file:

```bash
palsearch --data DIA_IS.txt --long 1.08202,1.394308 --short 1.197429,1.211169 \
          --long-min-profitability 72.04542098 --short-min-profitability 66.91972159 \
          --out DIA_patterns.txt --summary DIA_summary.txt
```

## What it writes

In setup mode, under `--output-dir`:

```
QQQ_Validation/Daily/Roc1/Validation_Files/
  Risk_Reward_0_5/   QQQ_config.csv  QQQ_ALL.txt
  Risk_Reward_1_1/   QQQ_config.csv  QQQ_ALL.txt  QQQ_IR.txt    <- the patterns (target multiple 1.0)
  Risk_Reward_2_1/   QQQ_config.csv  QQQ_ALL.txt
  QQQ_OOS.txt  QQQ_reserved.txt  QQQ_Palsetup_Details.txt  QQQ_settings.json
QQQ_search_summary.txt                                        <- only when --output-dir is given
```

- **`<SYM>_IR.txt`**: the patterns in PAL's export format, in the `Risk_Reward_*` directory of the
  target multiple searched, where the config CSV expects it.
- **The other validation files** are the ones palsetup writes, byte for byte (see
  [`src/palsetup/README.md`](../palsetup/README.md)); there is no `PAL_Files` directory.
- **`<SYM>_settings.json`** also records the search (catalog, settings, output paths) and its exit
  rules; `PalValidator --settings` reads it.
- **The run summary**: the settings, the setup (clean start, split, targets and stops), counts of
  what was searched, per search mode and per delay, the runtime, and every pattern with its trades,
  win %, profit factor and longest losing run. The counts describe the in-sample search only.

In classic mode palsearch writes only the files named by `--out`, `--out-long`, `--out-short` and
`--summary`, and prints the summary otherwise.

## Exit status

| Status | Meaning |
|--------|---------|
| 0 | Success (also `--help`). |
| 1 | An error while running: the data or catalog cannot be read, the split cannot be made, a file cannot be written. The message starts with `palsearch:`. |
| 2 | A wrong command line: the message, then the usage text. |

## Tests

The command is tested through the library, which runs it in-process: `SearchCommandLineTest`,
`SetupModeTest` and `CatalogLookupTest` in `libs/palsearch/test` (tag `[cli]`). ctest also runs
`palsearch_catalog_lookup_test`, which checks that the built binary finds the build-tree catalog,
and `palsetup_golden_test`, which checks that `palsearch --setup` writes palsetup's validation files
exactly.
