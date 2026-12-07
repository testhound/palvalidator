# PalValidator

A C++ framework for finding, validating and trading price-action patterns in the style of Price
Action Lab (PAL). It prepares a market's data, searches the in-sample period for patterns, tests on
out-of-sample data whether those patterns are real rather than luck, and generates trading code for
the ones that pass.

## The workflow

```
          data file (OHLC bars, the whole history)
                │
                ▼
   palsearch --setup ──────────── or ────────── palsetup → PAL (the commercial program)
   (setup + pattern search)                      (setup)     (pattern search)
                │                                                │
                └──────────────► <SYM>_IR.txt, <SYM>_settings.json, <SYM>_config.csv
                                               │
                                               ▼
                                         PalValidator   (permutation tests, bootstrap filtering)
                                               │
                                               ▼
                                    surviving patterns ──► palcodegen (WealthLab 8 or TradeStation code)
```

```bash
# 1. Prepare the data and search for patterns
palsearch --setup --data QQQ.txt --is-end 20231231 --oos-end 20241231 --output-dir QQQ_Search

# 2. Validate the patterns found (asks its questions interactively)
cd QQQ_Search/QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_1_1
PalValidator --settings ../QQQ_settings.json

# 3. Generate trading code for the surviving patterns
palcodegen Unadjusted_SameDayExit_False/QQQ_Unadjusted_SameDayExit_False_SurvivingPatterns_<time>.txt QQQ
```

`palsearch` replaces PAL: it searches the same templates PAL does and writes PAL's export format.
`palsetup` is the setup step of the older workflow, in which PAL itself does the search. Both write
the same validation files.

Each program's README has its usage, options, output and errors:

- [`src/palsearch/README.md`](src/palsearch/README.md): setup and pattern search.
- [`src/palsetup/README.md`](src/palsetup/README.md): setup for searching with PAL.
- [`src/palvalidator/README.md`](src/palvalidator/README.md): validation.

The pattern search's design, decisions and measurements are in
[`docs/pal-replacement/DESIGN.md`](docs/pal-replacement/DESIGN.md).
[`docs/pal-replacement/reference/`](docs/pal-replacement/reference/) holds the Python reference
implementation and the template catalog.

## Libraries (`libs/`)

| Library | Responsibility |
|---------|----------------|
| [`timeseries`](libs/timeseries/README.md) | OHLC time series, data file readers and writers for several formats, time frames, indicators, security attributes (tick sizes). |
| [`backtesting`](libs/backtesting/README.md) | The backtester: the bar loop, orders (market, limit, stop), positions, portfolios, trade history and performance figures. |
| [`priceactionlab`](libs/priceactionlab/README.md) | PAL's pattern language: the parser (Bison and Flex), the abstract syntax tree, and code generators for WealthLab, TradeStation (EasyLanguage), TradingBlox and QuantConnect. |
| [`statistics`](libs/statistics/README.md) | Monte Carlo permutation tests and multiple-testing corrections (Masters, Romano-Wolf, Benjamini-Hochberg), the permutation-test policies, bootstrap methods. |
| [`concurrency`](libs/concurrency/README.md) | Thread pools and parallel executors. |
| [`palsetup`](libs/palsetup/README.md) | The setup: clean start, the in-sample / out-of-sample / reserved split, profit targets and stops, the validation files and the settings file. Used by `palsetup` and `palsearch --setup`. |
| [`palsearch`](libs/palsearch/README.md) | The pattern search engine and the `palsearch` command. |
| `testinfra` | Shared helpers for the unit tests. |

## Programs (`src/`)

| Program | Purpose |
|---------|---------|
| `palsearch` | Setup and pattern search; replaces PAL. Installed with `palsearch_helper.sh`, which asks for the split and runs `palsearch --setup`. |
| `palsetup` | Setup for searching with PAL. |
| `PalValidator` (`src/palvalidator`) | Validation: permutation tests, then bootstrap filtering. |
| `palcodegen` | Trading code from a pattern file, for WealthLab 8 (default) or TradeStation. |
| `palfilecompare` | Compares two PAL pattern files: patterns in common, recall each way, and optionally the unmatched patterns and the statistics of matched ones ([README](src/palfilecompare/README.md)). |
| `paldatafilecompare` | Compares two OHLC data files. |
| `paltradehistory` | A CSV of the trades of a set of patterns, optionally compared with another platform's trades. |
| `palholdinganalysis` | Studies a pattern set's holding period: trade trajectories, decay, and a recommended maximum holding period checked out of sample. |
| `holding_period_comparison` (`src/palholdingcomparison`) | Python script: compares two PalValidator logs (baseline and candidate holding period) and recommends whether to adopt the change. |
| `bcastats` | Summarizes the BCa bootstrap diagnostics PalValidator writes with `--bcastats`. |

`dataset/` holds sample data (for example QQQ, SSO, MSFT, AMZN, GILD), used by the unit tests;
it is copied into the build tree. `example/` holds older example configuration files.

## Dependencies

- A C++17 compiler (GCC or Clang). The build uses `-march=native`, so binaries are for the machine
  that built them.
- CMake 3.5 or later, and pkg-config.
- Boost: filesystem, date_time, chrono, system, program_options, regex, thread, container.
- RapidJSON.
- libcurl.
- Bison and Flex (the PAL parser).
- Catch2 version 3 (the unit tests; required to configure).
- zlib (the palsearch unit tests).
- Doxygen, and Graphviz for its diagrams (required to configure).

### Ubuntu / Debian

```bash
sudo apt-get update
sudo apt-get install build-essential cmake pkg-config libboost-all-dev rapidjson-dev \
    libcurl4-openssl-dev bison flex catch2 zlib1g-dev doxygen graphviz
```

### macOS (Homebrew)

```bash
brew install cmake pkg-config boost rapidjson curl bison flex catch2 zlib doxygen graphviz
```

If RapidJSON is somewhere CMake does not look, give its include directory to CMake:
`cmake -DRAPIDJSON_DIR=/path/to/include ..`.

## Building

```bash
mkdir build && cd build
cmake -DCMAKE_BUILD_TYPE=RelWithDebInfo ..
make -j 10
sudo make install
```

For debugging, use a separate directory (`build-debug`) with `-DCMAKE_BUILD_TYPE=Debug`.

`make install` puts the programs in `<prefix>/bin` (default `/usr/local/bin`) and their data files
in `<prefix>/share/palvalidator`: the template catalog `pal_template_catalog.json` (palsearch) and
`permutation_test_policies.json` (PalValidator). The programs find these there, so they can run
from any directory. In the build tree the programs are in `build/src/<program>/` (`bcastats` in
`build/`), and palsearch and PalValidator have their own copies of the data files next to them.

## Tests

```bash
cd build
make -j 10 tests      # builds every unit test and runs them all (ctest)
ctest -R palsearch    # run only the tests whose names match
```

Each library has a Catch2 executable, `build/libs/<lib>/<lib>_unit_tests`; PalValidator's is
`build/src/palvalidator/palvalidator_unit_tests` (run it from that directory) and palfilecompare's
`build/src/palfilecompare/palfilecompare_unit_tests`. To run some of the tests:

```bash
./libs/palsearch/palsearch_unit_tests --list-tests
./libs/palsearch/palsearch_unit_tests "[cli]"            # by tag
./libs/palsearch/palsearch_unit_tests "test name"        # by name
```

Besides the unit tests, ctest runs `palsetup_golden_test` (palsetup's and `palsearch --setup`'s
output files must not change) and `palsearch_catalog_lookup_test`.

The default run covers only two of the six exit configurations of palsearch's acceptance test 10.
Run the full grid, `./libs/palsearch/palsearch_unit_tests "[test10]"` (about 4.5 minutes), before
committing a change to the search's exit or simulation code.

## Documentation

```bash
cd build
make doc                    # Doxygen, into build/html
xdg-open html/index.html    # macOS: open html/index.html
```
