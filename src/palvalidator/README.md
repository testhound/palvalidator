# PalValidator

`PalValidator` decides which of a market's price-action patterns are likely to be real rather than
luck. It takes the patterns a search found on the in-sample period (from PAL or `palsearch`) and
puts them through two tests on data the search never saw, the out-of-sample period:

1. **Permutation testing** (Monte Carlo): is a pattern's out-of-sample performance better than
   chance? Each pattern is backtested, then the test is repeated on many random permutations of the
   market's returns; a pattern survives if few permutations do as well (its p-value is below the
   threshold), with a correction for testing many patterns at once.
2. **Bootstrap filtering**: is the survivor's performance large enough to trade? The out-of-sample
   returns are bootstrapped, and a pattern passes only if the lower confidence bound of its
   annualized return clears the trading costs. The passing patterns are then combined into one
   *meta-strategy*, which must also clear a required annual return (risk-free rate plus a risk
   premium, 8% by default).

The patterns that pass are written out for trading, with detailed reports.

This directory holds the program and its own components (policies, filtering stages, reports).
The statistical machinery is in `libs/statistics` (the permutation tests, multiple-testing
corrections and bootstrap), the backtester in `libs/backtesting`, the pattern parser in
`libs/priceactionlab`, and the settings-file types in `libs/palsetup`.

## Building and installing

From the repository's `build/` directory:

```bash
make -j 10 PalValidator           # builds build/src/palvalidator/PalValidator
sudo make install                 # installs PalValidator and permutation_test_policies.json
```

`make install` puts `PalValidator` in `<prefix>/bin` and `permutation_test_policies.json` in
`<prefix>/share/palvalidator`.

## Usage

```
PalValidator [options] CONFIG.csv
PalValidator [options] --settings <SYM>_settings.json [--target-multiple 0.5|1.0|2.0] [--ir FILE]
```

Run it in the `Risk_Reward_*` directory that holds the pattern file (`<SYM>_IR.txt`): the result
directories are created in the working directory.

The two forms load the same nine values (symbol, pattern file, data file and format, in-sample and
out-of-sample dates, timeframe), from different places:

- **Config mode**, `CONFIG.csv`: palsetup's `<SYM>_config.csv`, one row
  `Symbol,IRPath,DataPath,FileFormat,ISDateStart,ISDateEnd,OOSDateStart,OOSDateEnd,TimeFrame`,
  for example `QQQ,./QQQ_IR.txt,./QQQ_ALL.txt,PAL,20210827,20231019,20231020,20241115,Daily`.
- **Settings mode**, `--settings`: the `<SYM>_settings.json` written by palsetup or
  `palsearch --setup` (DESIGN.md §9.2). It finds the files through the settings file's
  `validationFiles` section and checks more: the data file's hash against the one recorded, that
  the profit factor is 2 on both sides, and that every pattern's target and stop match the
  settings. If a search wrote the file, it also shows the exit rules the search used.

| Option | Meaning |
|--------|---------|
| `--settings FILE` | Settings mode (instead of a config CSV). |
| `--target-multiple M` | Settings mode: which `Risk_Reward_*` files to use (0.5, 1.0 or 2.0) when the settings file records no search. Default 1.0. |
| `--ir FILE` | Settings mode: the pattern file (default: the one the settings file records). |
| `--permutation-policy-file FILE` | The policy file (below). The old spelling `--permutation-policies` is accepted with a warning until the end of step 11 of the implementation plan (DESIGN.md §9). |
| `--permutation-policy NAME\|default` | The permutation-test policy, by class name, instead of the prompt; `default` takes the policy file's default without the prompt. It must be enabled in the policy file. The old names of the two renamed policies (`BootStrappedLogProfitFactorPolicy`, now `RegularizedLogProfitFactorPolicy`; `BootStrappedSharpeRatioPolicy`, now `LogReturnSharpeRatioPolicy`) are still accepted, here and in the policy file, with a warning, until the end of step 11 of the implementation plan (DESIGN.md §9). |
| `--null-model N1\|N0\|N2` | The Unadjusted method's synthetic null model: how the permutation test shuffles the price series. Every model splits each bar into a gap (open / previous close) and a day shape (high, low and close / open), keeps the first bar and the total change. **N1** (`N1_MaxDestruction`, the default; Masters' method, as the other methods use) shuffles gaps and day shapes independently. **N0** (`N0_PairedDay`) shuffles whole days, keeping each gap with its day's shape; it was the Unadjusted method's model until December 2026. **N2** (`N2_BlockDays`) shuffles blocks of whole days, keeping volatility regimes. N0 and N2 are for robustness checks. Only with the Unadjusted method; shown in the configuration summary and the detailed surviving-patterns report (`Synthetic Null Model:`). With N0 or N2 the output folder and file names end in `_N0` or `_N2` (`Unadjusted_SameDayExit_True_N0/`); with N1 they are unchanged. |
| `--profile NAME\|FILE` | A validation profile: the answers to the questions, in a file (below). |
| `--no-prompts` | Ask nothing: a setting the run needs that no option or profile gives is an error, listed before the run starts. The policy is then the policy file's default unless given. |
| `--bcastats` | Write BCa bootstrap diagnostics to CSV files. |
| `--help`, `-h` | Print the options and exit. |
| `--version` | Print the version and exit. |

Every other setting is asked interactively, unless its option (below) gives it.

### The questions and their options

In this order (press Enter for the default). A question whose option is given is not asked
(DESIGN.md §9.6). An option the run does not use is an error, for example `--false-discovery-rate`
with Masters or `--bootstrap-samples` in permutation-only mode. Words are matched ignoring case.

| Question | Default | Asked | Option |
|----------|---------|-------|--------|
| Pipeline mode: 1 full (permutation + bootstrap), 2 permutation only, 3 bootstrap only | 1 | always | `--pipeline full\|permutation-only\|bootstrap-only` |
| Survivor file (from an earlier permutation run) | | bootstrap only | `--survivor-file FILE` |
| Number of permutations | 10000 | modes 1, 2 | `--permutations N` |
| p-value threshold | 0.05 | modes 1, 2 | `--p-value-threshold P` (0 < P < 1) |
| Number of bootstrap samples | 15000 | modes 1, 3 | `--bootstrap-samples N` |
| Bootstrapping: 1 bar level, 2 trade level | 2 | modes 1, 3 | `--bootstrap-type bar\|trade` |
| Same-day exits: 1 no, 2 yes | no | always | `--same-day-exits yes\|no` |
| Maximum holding period, long and short (bars; 0 = unlimited) | 8, 8 | always | `--max-hold-long N`, `--max-hold-short N`, or `--max-hold N` for both |
| Validation method: 1 Masters, 2 Romano-Wolf, 3 Benjamini-Hochberg, 4 Unadjusted | 4 | modes 1, 2 | `--method masters\|romano-wolf\|benjamini-hochberg\|unadjusted` |
| False discovery rate | 0.10 | Benjamini-Hochberg | `--false-discovery-rate Q` (alias `--fdr`; 0 < Q < 1) |
| Partitioning: by direction (or none) / by detailed family | 1 | Masters, Romano-Wolf, Benjamini-Hochberg | `--partition-by-family yes\|no` (no: by direction for Masters and Romano-Wolf, none for Benjamini-Hochberg) |
| Permutation-test policy (a numbered menu, in the order of the policy file's `enabled` list) | the policy file's `default` (number 1) | modes 1, 2, if `interactive_mode` is on | `--permutation-policy NAME\|default` |
| Risk-free rate, % | 3 | modes 1, 3 | `--risk-free-rate PCT` |
| Risk premium, % | 5 | modes 1, 3 | `--risk-premium PCT` |

The synthetic null model is never asked: `--null-model` (above), default N1.

Then it prints a configuration summary and runs. The summary gives each setting's source in
parentheses: the option (`--permutations`), `profile`, `prompt`, or `prompt, default` (Enter). Bootstrap-only
mode always uses Unadjusted. The risk-free rate and premium, used only by the bootstrap stage's
meta-strategy, are not asked in permutation-only mode (until December 2026 they were).

**Reproducibility.** Every bootstrap draws from streams seeded from one master seed, shown in bootstrap
modes as `Bootstrap Seed: 0xbeefbeefc0ffee00 (default)` (also in the reports and at the head of the
meta-strategy performance file), so a bootstrap-only run on a given survivor file gives the same files
every time, whatever the thread count. Until December 2026 the meta-strategy's bounds varied slightly
between runs. The permutation test is still seeded from run-time entropy (DESIGN.md §8.9), so a full
run's survivors can differ between runs.

### Validation profiles

A profile is a JSON file of answers (DESIGN.md §9.6). For each setting the option comes first, then
the profile, then the question: a partial profile leaves the rest to be asked.

```json
{
  "profileVersion": 1,
  "description": "Daily runs: same-day exits, Masters",
  "settings": {
    "pipeline": "full",
    "method": "masters",
    "partitionByFamily": false,
    "sameDayExits": true,
    "maxHoldingBarsLong": 8,
    "maxHoldingBarsShort": 8,
    "permutationPolicy": "default"
  }
}
```

The keys are `pipeline`, `survivorFile`, `permutations`, `pValueThreshold`, `bootstrapSamples`,
`bootstrapType`, `sameDayExits`, `maxHoldingBarsLong`, `maxHoldingBarsShort`, `method`,
`falseDiscoveryRate`, `partitionByFamily`, `permutationPolicy`, `nullModel`, `riskFreeRatePercent`
and `riskPremiumPercent`. They take the options' values: words as strings, counts as whole numbers,
`sameDayExits` and `partitionByFamily` as `true`/`false`, percentages as numbers (`3`, not `0.03`).
Keys starting with `_` are comments. An unknown key, a wrong type (`"10000"` for a number) or an
invalid value is an error before anything is asked, even for a setting the run does not use. A
setting the run does not use (the FDR in an Unadjusted run) is otherwise ignored and listed in the
summary; the same setting given as an option is an error.

`--profile FILE` (a path with `/`, or ending in `.json`) uses the file. `--profile NAME` looks for
`NAME.json` in the working directory, then `~/.config/palvalidator/profiles` (or
`$XDG_CONFIG_HOME/palvalidator/profiles`), then the installed `<prefix>/share/palvalidator/profiles`,
then `profiles/` next to the executable. The **`standard`** profile is installed: every question
answered with its default, so `PalValidator --profile standard QQQ_config.csv` asks nothing (except
the survivor file in bootstrap-only mode), and `--profile standard --method masters` runs Masters with
every other default.

The configuration summary, the detailed surviving-patterns report and the bootstrap log record the
profile (`Profile: standard (/usr/local/share/palvalidator/profiles/standard.json, installed; FNV-1a 64
…)`) and each setting with its source.

**Exit rules.** The validation exit rules are chosen here, in both modes; every test, filter and
report trades the patterns with them. palvalidator's defaults (no same-day exits, 8 bars) are how
the generated WealthLab code trades. `palsearch` searches with PAL's rules (same-day exits, no
limit) by default; in settings mode palvalidator shows those for reference. To compare both
same-day-exit settings, run palvalidator twice: the results go to different directories.

### Examples

```bash
# Config mode, in the directory palsetup made
cd QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_1_1
PalValidator QQQ_config.csv

# Settings mode, after palsearch --setup
PalValidator --settings ../QQQ_settings.json

# Options instead of answers. Full pipeline, same-day exits, Unadjusted, the default policy;
# the questions not given (permutations, p-value, bootstrap, holding periods, risk) are asked:
PalValidator --settings ../QQQ_settings.json --pipeline full --same-day-exits yes \
    --method unadjusted --permutation-policy default

# A profile, every question answered; batch runs add --no-prompts:
PalValidator --profile standard --no-prompts --same-day-exits yes QQQ_config.csv

# Answers can still be piped. Full pipeline, defaults, same-day exits yes, Unadjusted, default policy:
printf '1\n\n\n\n\n2\n\n\n4\n\n\n\n' | PalValidator --settings ../QQQ_settings.json
```

Count the lines of a piped run against the question table above: the questions depend on the
answers and on the options given.

**Prices.** The data file is read with its prices exactly as given, never rounded, as palsetup and
palsearch read it (DESIGN.md §5.11); only order prices (targets, stops) are rounded to the
security's tick, by the backtester's broker. A bar whose OHLC order is broken by less than a
hundredth of the tick (adjustment residue in some WealthData files, e.g. EWZ) has its high and
low widened; the `[Prices]` line gives the count. A larger violation is a data error. The symbol
must be in SecurityAttributes, which give the tick and the volume units.

## Validation methods

All four run the same permutation test per pattern; they differ in how they correct for testing
many patterns at once (`ValidationMethod`, `PolicyFactory`):

| Method | Controls | Implementation (`libs/statistics`) |
|--------|----------|------------------------------------|
| Masters | Family-wise error: Timothy Masters' stepwise permutation test | `PALMastersMonteCarloValidation` |
| Romano-Wolf | Family-wise error: the Romano-Wolf stepwise permutation test | `PALRomanoWolfMonteCarloValidation` |
| Benjamini-Hochberg | False discovery rate | `PALMonteCarloValidation` with `AdaptiveBenjaminiHochbergYr2000` |
| Unadjusted | Nothing: each pattern's own p-value | `PALMonteCarloValidation` with `UnadjustedPValueStrategySelection` |

*Partitioning* runs the correction separately per group of patterns: by direction (long, short),
or by detailed family (category, subtype and direction).

### Permutation-test policies

A *policy* is the statistic the permutation test compares: a profit factor, a log profit factor, a
Sharpe ratio, and so on (`libs/statistics`, `mkc_timeseries` namespace). All are registered in
`PolicyRegistration.cpp`; the policy file decides which are offered.

`permutation_test_policies.json` (`PolicyConfiguration`):

```json
{
  "computation_policies": {
    "enabled": ["RobustProfitFactorPolicy", "RegularizedLogProfitFactorPolicy", "..."],
    "default": "RegularizedLogProfitFactorPolicy",
    "groups": { "...": "not used by PalValidator" }
  },
  "policy_settings": { "interactive_mode": true, "...": "..." }
}
```

Only `enabled`, `default` and `policy_settings` are used. With `interactive_mode` off, the default
is used without a prompt. palvalidator finds the file in this order: `--permutation-policy-file`, the
environment variable `PALVALIDATOR_PERMUTATION_POLICIES`, `./permutation_test_policies.json`, the
installed copy in `<prefix>/share/palvalidator`, the copy next to the executable; built-in defaults
if none is found. The old name `policies.json` is no longer read. A named but missing file, or one that does not load, is an error.

## Bootstrap filtering

For each permutation survivor (`filterSurvivingStrategiesByPerformance` in `main.cpp`):

1. `BootstrapRobustnessAnalyzer` runs the filter with 10 different random seeds and keeps a
   pattern only if it passes with every one.
2. Each run is a `FilteringPipeline`, which stops at the first failing stage:
   - **Backtesting** (`BacktestingStage`): backtests the pattern on the out-of-sample period and
     collects its bar returns and trade returns (with slippage on all but limit-order exits);
     fails only if the backtest fails.
   - **Bootstrap** (`BootstrapAnalysisStage`): the lower bound of the annualized return (95%).
   - **Hurdle** (`HurdleAnalysisStage`, `TradingHurdleCalculator`): the annualized trading cost,
     from the number of trades and the out-of-sample bid/ask spread estimate.
   - **Decision** (`ValidationPolicy`): pass if the lower bound is above zero and above the cost.
   - **Supplemental checks** on passing patterns: robustness, L-sensitivity, regime mix, and the
     fragile-edge advisory (`RobustnessStage`, `LSensitivityStage`, `RegimeMixStage`,
     `FragileEdgeStage`).
3. The passing patterns are combined into a meta-strategy (`MetaStrategyAnalyzer`), which is
   bootstrapped the same way and must clear `max(cost hurdle, risk-free rate + risk premium)`
   (`MetaTradingHurdleCalculator`; DESIGN.md §8.15).

## Output

palvalidator writes into `<Method>_SameDayExit_<True|False>/` in the working directory, for example
`Unadjusted_SameDayExit_False/`, created when there is a first file to write (a run in which no
pattern survives the permutation test creates nothing). Every file name ends with the start time, `_<Mon>_<DD>_<YYYY>_<HHMM>`:

| File | Contents |
|------|----------|
| `<SYM>_<dir>_PermutationTestSurvivors_<time>.txt` | The patterns that survived the permutation test, in PAL format: the input of a later bootstrap-only run. |
| `<SYM>_<dir>_Bootstrap_Results_<time>.txt` | The bootstrap stage's log (also printed): every pattern's figures and decision, then the meta-strategy. |
| `<SYM>_<dir>_SurvivingPatterns_<time>.txt` | The patterns that passed everything, in PAL format. |
| `<SYM>_<dir>_Detailed_SurvivingPatterns_<time>.txt` | The same, with each pattern's out-of-sample performance. |
| `<SYM>_<dir>_UnifiedMetaStrategy_Performance_<time>.txt` | The meta-strategy's performance. |

`<dir>` is the directory name, so a file still says which method and exit rule made it.

## Errors

| Message | Cause |
|---------|-------|
| `Error: unknown option ...`, `... needs a value` | A wrong command line; the usage text follows. Exit status 1. |
| `Error: give either a configuration file ... or --settings ..., not both` | Both forms given. |
| `Settings file error: ...` | The settings file is unreadable, of another version, lacks `validationFiles`, or its data file changed (hash), or a pattern's target or stop differs from the settings. |
| `ValidatorConfigurationException ...` | A config value is wrong: a missing file, bad dates (the out-of-sample period must come after the in-sample period), an unknown format. |
| `SecurityAttributesFactoryException ...` | The symbol is unknown to the security attributes. |
| `Validation failed: ...` | An error during the run. |

All of these exit with status 1. A config file that does not exist is asked for again.

## Source layout

| Path | Contents |
|------|----------|
| `main.cpp` | Command line, questions, summary, and the pipeline: `runValidationFor<Method>` → `runValidationWorker` (permutation test, survivors file) → `runBootstrapAnalysis` (filtering, meta-strategy, reports). |
| `SettingsMode.h/.cpp` | Settings mode: reads the settings file, checks it, builds the configuration. |
| `ValidatorConfiguration.h/.cpp` | The config CSV reader and `buildValidatorConfiguration()`, shared by both modes. |
| `permutation_test_policies.json` | The policy file: the source of the build-tree copy and the installed copy. |
| `ExitRulesPrompt.h/.cpp` | The exit-rule questions (shows the search's rules in settings mode). |
| `ValidationInterface.h` | The interface of a validation method. |
| `PolicyFactory`, `PolicyRegistry`, `TemplateRegistry`, `PolicyRegistration`, `PolicyMetadata` | Policies by name: registration with metadata, and creation of a validation object for (method, policy). |
| `PolicyConfiguration`, `PolicySelector`, `PolicyFileLookup` | The policy file: loading, finding it, and the menu. |
| `filtering/` | The bootstrap filtering: `FilteringPipeline` and its `stages/`, `BootstrapRobustnessAnalyzer`, `MetaStrategyAnalyzer`, the hurdle calculators, `ValidationPolicy`, slippage and position sizing. |
| `analysis/` | Divergence, robustness and fragile-edge analyses used by the stages. |
| `reporting/` | `PatternReporter`, `PerformanceReporter`: the detailed reports. |
| `diagnostics/` | Optional BCa bootstrap diagnostics (`--bcastats`). |
| `utils/` | Output file names and the tee stream, timestamps, validation types, `StrategyRunOptions` (the exit rules). |

Everything except `main.cpp` is built as the static library `palvalidator`, which the program and
the unit tests link.

### Adding a permutation-test policy

1. Write the policy class in `libs/statistics` (see the existing policies in
   `MonteCarloTestPolicy.h`).
2. Register it in `PolicyRegistration.cpp` with `registerPolicyWithMetadata<...>(name, display
   name, description, category, ...)`: this makes it available to every validation method.
3. To offer it, add its name to `enabled` in `permutation_test_policies.json` (in this directory)
   **and** to the built-in defaults (`PolicyConfiguration::createDefault()`);
   `PolicyConfigurationSyncTest` checks that the two agree (enabled list, default, groups).

## Tests

```bash
cd build && make -j 10 palvalidator_unit_tests
cd src/palvalidator && ./palvalidator_unit_tests     # run from build/src/palvalidator
```

The tests read data and configuration copied into `build/src/palvalidator`, so run them from there.

| Tests | Cover |
|-------|-------|
| `test/SettingsModeTest`, `ValidatorConfigurationTest` | Both input modes and their errors. |
| `test/ExitRulesPromptTest`, `ExitRulesPropagationTest` | The exit-rule questions, and that the chosen rules reach every method and stage. |
| `test/PolicySelectorTest`, `PolicyFileLookupTest`, `PolicyConfigurationSyncTest`, `PolicyArchitectureTest` | The policy menu, finding the policy file, the file agreeing with the built-in defaults, registration and the factory. |
| `filtering/test/*` | The filtering stages, hurdles, slippage, bootstrap helpers and the robustness analyzer. |

`permutation_test_policies.json` uses CRLF line endings; keep it that way.
