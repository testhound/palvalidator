# palfilecompare

`palfilecompare` compares two pattern files in Price Action Lab (PAL) format (the files PAL exports
and `palsearch` writes, such as `<SYM>_IR.txt`). It reports how many patterns they have in common,
and can explain the differences: it can write the patterns without a match to files, and compare
the statistics (Trades, win %, CL) of the patterns that match.

Use it to see how two searches differ: PAL against `palsearch --pal-compatible`, two runs with
different settings, or a pattern file against the survivors palvalidator kept.

## Building and installing

From the repository's `build/` directory:

```bash
make -j 10 palfilecompare     # builds build/src/palfilecompare/palfilecompare
sudo make install             # installs it, with the other programs, in <prefix>/bin
```

## Usage

```
palfilecompare [OPTIONS] FILE1 FILE2
```

| Option | Meaning |
|--------|---------|
| `--unmatched-dir DIR` | Write the patterns without a match to DIR (created if needed): `<FILE1 stem>_file1_only.txt` and `<FILE2 stem>_file2_only.txt`. |
| `--compare-stats` | Compare Trades, win % and CL of the matched patterns. With `--unmatched-dir`, also write the disagreeing pairs to `DIR/stats_differences.txt`. |
| `--win-tolerance P` | With `--compare-stats`: win % may differ by up to P percentage points. Default 0, an exact comparison of the printed values. |
| `--stats-out FILE` | With `--compare-stats`: write the disagreeing pairs to FILE (instead of `DIR/stats_differences.txt`). |
| `--version` | Print the version and exit. |
| `-h`, `--help` | Print the usage text and exit. |

Options that take a value accept `--opt VALUE` and `--opt=VALUE`. `--win-tolerance` and
`--stats-out` without `--compare-stats` are errors.

With both files on the command line it runs without questions. Without them it asks:

1. *Are both PAL IR files in the same directory?* (Enter means yes.)
2. If yes, the directory, then each file name in it. If no, each file's full path.

With only FILE1 on the command line, FILE1 is used as given, and it asks whether the second file
is in the same directory as FILE1. If yes, it asks for the second file's name; if no, for its full
path.

### Examples

```bash
# PAL's patterns against palsearch's, for the same market and settings
palfilecompare PAL/QQQ_IR.txt QQQ_Search/QQQ_Validation/Daily/Roc1/Validation_Files/Risk_Reward_1_1/QQQ_IR.txt

# The same, explaining the differences
palfilecompare --unmatched-dir QQQ_diff --compare-stats PAL/QQQ_IR.txt QQQ_IR.txt

# Interactively
palfilecompare
```

A real comparison: PAL's DIA export against `palsearch --pal-compatible` on the same in-sample data,
targets and stops (the fixtures in `docs/pal-replacement/fixtures`):

```bash
palsearch --data DIA_IS.txt --long 1.08202,1.394308 --short 1.197429,1.211169 \
          --long-min-profitability 72.04542098 --short-min-profitability 66.91972159 \
          --pal-compatible --out DIA_palsearch.txt
palfilecompare --unmatched-dir DIA_diff --compare-stats DIA_IR_1_1_Delay5.txt DIA_palsearch.txt
```

It runs in about a second and reports:

- 12,060 and 12,838 patterns, no duplicates, 10,164 in common;
- palsearch's file contains 84.28% of PAL's patterns (long 93.05%, short 74.87%), and PAL's file
  79.17% of palsearch's (long 72.16%, short 90.96%);
- 81.65% overlap and a Jaccard similarity of 0.6898;
- all 10,164 matched pairs agree exactly on Trades, win % and CL;
- 1,896 PAL patterns in `DIA_diff/DIA_IR_1_1_Delay5_file1_only.txt` and 2,674 palsearch patterns in
  `DIA_diff/DIA_palsearch_file2_only.txt`.

palsearch is not expected to reproduce PAL's file exactly. A match requires the search to find the
same ranking *and* choose the same delay as PAL. And PAL's DIA export includes 1,288 mirrored short
patterns exported with the long target and stop (DESIGN.md §8.3), which no search with the short
target and stop can match; they explain much of the low short recall. Excluding them, 10,164 of
PAL's 10,772 patterns match (94.4%): the same figure as acceptance test 7 (DESIGN.md §3.10: DIA
93.0% long, 96.2% short).

## Output

Everything goes to the console. First the header and, for each file, the number of patterns parsed
(long and short). Then the report:

```
SUMMARY:
File 1: DIA_IR_1_1_Delay5.txt
  Total patterns: 12060
  Distinct patterns: 12060 (duplicates: 0)
File 2: DIA_palsearch.txt
  Total patterns: 12838
  Distinct patterns: 12838 (duplicates: 0)
Comparison Results:
  Common patterns (exist in both files): 10164
  Patterns unique to file 1: 1896
  Patterns unique to file 2: 2674
  File 2 contains 84.28% of file 1's patterns (long 93.05%, short 74.87%)
  File 1 contains 79.17% of file 2's patterns (long 72.16%, short 90.96%)
Detailed Breakdown:           the common and unique counts, split into long and short
Overlap Analysis:
Pattern overlap: 81.65%
Jaccard similarity: 0.6898
```

With n1 and n2 patterns, c1 of file 1's patterns with a match in file 2 (the common count) and c2
of file 2's patterns with a match in file 1:

- **Distinct patterns**: the number of different patterns; **duplicates** = total − distinct.
- **File 2 contains** = c1 / n1; **File 1 contains** = c2 / n2, each also for long and short
  patterns alone ("n/a" for a side a file has none of). Without duplicates, c1 = c2.
- **Pattern overlap** = 2 c1 / (n1 + n2), as a percentage (the Dice coefficient).
- **Jaccard similarity** = c1 / (n1 + n2 − c1).

Only the file names are printed in the report, not their directories.

### With `--compare-stats`

```
Statistics of matched patterns (Trades, win %, CL):
Pairs compared: 10164 (long 5809, short 4355)
Win % tolerance: 0 percentage points (exact)
Agree on all three: 10164 (long 5809, short 4355)
Disagree: 0 (long 0, short 0)
  Trades differ: 0
  Win % differs: 0
  CL differs: 0
```

Each distinct matched pattern is compared once: its first copy in file 1 with its first copy in
file 2. Trades and CL must be equal; win % within the tolerance. Win % is the traded side's
figure from the description: PL for a long pattern, PS for a short one.

A PAL export has no profit factor (the description line is
`{File:...  Index:...  Index Date:...  PL:...%  PS:...%  Trades:...  CL:...}`), so there is none to
compare.

`stats_differences.txt` (or the `--stats-out` file) is tab-separated, with a header line and one
line per disagreeing pair:

| Column | Contents |
|--------|----------|
| `Side` | Long or Short |
| `Trades1`, `Win%1`, `CL1` | File 1's statistics |
| `Trades2`, `Win%2`, `CL2` | File 2's statistics |
| `Differs` | The fields that differ, e.g. `Trades,Win%` |
| `Index1`, `IndexDate1`, `Index2`, `IndexDate2` | Each file's Index and Index Date |
| `Target`, `Stop` | The pattern's target and stop, in percent |
| `Conditions` | The conditions, e.g. `C2>C3 AND C3>H4` (O, H, L, C and the bar offset) |

### With `--unmatched-dir`

The two files list, in file order, every pattern without a match (duplicates included), in PAL's
export format with their original descriptions. They can be read again by palfilecompare,
palvalidator or any program that reads PAL exports. The console shows how many patterns each file
received.

A pattern is written exactly as `palsearch` writes it (`AstReader` and `PalExportWriter` in
`libs/palsearch`); a pattern read from a PAL export comes out exactly as PAL wrote it, except that
PAL's occasional `DAYS AGO` becomes `BARS AGO`. A pattern that format cannot hold (conditions that
do not form a chain, a reference other than OPEN, HIGH, LOW or CLOSE, PL and PS not adding up to
100, a volatility or portfolio attribute) is written in `LogPalPattern`'s format (the one
palvalidator uses for its survivor files), which the parser also reads, and a warning gives the
number of such patterns. That format does not write volatility or portfolio attributes.

A file with no patterns holds only the export header; the PAL parser rejects a file with no
patterns, so palfilecompare cannot read it back.

## When two patterns are the same

Two patterns match when `operator==(PriceActionLabPattern, PriceActionLabPattern)` holds
(`libs/priceactionlab/PalAst.cpp`). It compares, in this order:

1. the direction (long or short);
2. the profit target and the stop (as decimals);
3. the volatility and portfolio filter attributes;
4. the pattern expression, structurally: the same tree of `AND`s and `>` comparisons, with each
   price reference having the same price (open, high, low, close, ...) and the same bar offset.

It does **not** compare the pattern's description: its index, file name, dates, PL and PS, trades
and CL. So the same pattern found by PAL and by `palsearch` matches even though their description
lines differ (`--compare-stats` compares them). A delayed pattern has shifted bar offsets, so it
matches only the pattern with the same delay.

The same conditions in a different order do not match: `A AND B` is not `B AND A`. In practice
this never hides a match between PAL and palsearch. Every pattern either writes is a *chain*, in
which each condition's right side is the next condition's left side (`C3 > C4`, `C4 > C5`, ...),
and a chain can be written in only one order. All 44,445 patterns in the PAL exports under
`docs/pal-replacement` are chains.

## Implementation

| File | Contents |
|------|----------|
| `main.cpp` | The command line, the questions, checking and parsing both files, and the output files. Maps failures to exit statuses. |
| `PatternComparison.h/.cpp` | Library `palfilecompare_lib`: the matching (`comparePatterns`), the report, the statistics comparison and the pattern-file writer. |
| `test/PatternComparisonTest.cpp` | The unit tests. |

`comparePatterns` reads every pattern of each file in the order read. It groups each file's
patterns by `matchKey()`, a text key built from what `operator==` compares (side, target, stop,
attributes, and the condition tree with its shape and order), then confirms each candidate match
with `operator==` itself. The result is the same as comparing every pair, but the time grows with
the number of patterns instead of their product: the DIA comparison above takes about a second,
where the nested loop palfilecompare used before took 15.

Patterns are counted per occurrence: a pattern that appears twice in a file counts twice in that
file's total and, if the other file has it, twice in the common count. The distinct and duplicate
counts show how much of a total is repetition.

## Exit status

| Status | Meaning |
|--------|---------|
| 0 | Success (also `--help` and `--version`). |
| 1 | A file system error: a file does not exist, is not a regular file or cannot be read; the directory given interactively does not exist; or an output file or `--unmatched-dir` cannot be written. |
| 2 | A file cannot be parsed as a PAL pattern file (the parser's error and location are printed), or another error during the run. |
| 3 | A wrong command line (an unknown option, a missing or invalid option value, `--win-tolerance` or `--stats-out` without `--compare-stats`, more than two files) or an empty answer to a question. |

## Tests

`palfilecompare_unit_tests` (built and run by `make -j 10 tests`, or
`build/src/palfilecompare/palfilecompare_unit_tests`) covers:

- matching: equal patterns with different descriptions match; different targets, sides or
  condition orders do not;
- the counts by side, recall in both directions (including "n/a"), and the report's lines;
- duplicates: per-occurrence counts, distinct and duplicate counts, and the first-copy pairs;
- that the hashed matching gives the same counts as comparing every pair, on random files;
- writing unmatched patterns: byte-identical to palsearch's writer, parsed back to the same
  patterns, the `LogPalPattern` fallback for a non-chain pattern, and an unwritable path;
- the statistics comparison: Trades, CL and win %, the tolerance (0, 0.01, 0.009), a negative
  tolerance, the report and the differences file.

`AstReader` (parsed pattern → `DiscoveredPattern`) is tested in `libs/palsearch/test`:
`AstReaderTest.cpp`, and the round trip over PAL's DIA and UNG exports in
`PalExportRoundTripTest.cpp` (acceptance test 4). Pattern equality itself is tested in
`libs/priceactionlab/test/PalAstTest.cpp`.
