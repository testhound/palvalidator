# palfilecompare

`palfilecompare` compares two pattern files in Price Action Lab (PAL) format (the files PAL exports
and `palsearch` writes, such as `<SYM>_IR.txt`) and reports how many patterns they have in common.
Use it to see how two searches differ: PAL against `palsearch`, two runs with different settings,
or a pattern file against the survivors palvalidator kept.

It reports counts only. It does not list which patterns differ.

## Building and installing

From the repository's `build/` directory:

```bash
make -j 10 palfilecompare     # builds build/src/palfilecompare/palfilecompare
sudo make install             # installs it, with the other programs, in <prefix>/bin
```

It links only the `priceactionlab` library (the PAL parser and its syntax tree).

## Usage

```
palfilecompare [OPTIONS] FILE1 FILE2
```

| Option | Meaning |
|--------|---------|
| `--version` | Print the version and exit. |
| `-h`, `--help` | Print the usage text and exit. |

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

# Interactively
palfilecompare
```

A real comparison: PAL's DIA export against `palsearch --pal-compatible` on the same in-sample data,
targets and stops (the fixtures in `docs/pal-replacement/fixtures`):

```bash
palsearch --data DIA_IS.txt --long 1.08202,1.394308 --short 1.197429,1.211169 \
          --long-min-profitability 72.04542098 --short-min-profitability 66.91972159 \
          --pal-compatible --out DIA_palsearch.txt
palfilecompare DIA_IR_1_1_Delay5.txt DIA_palsearch.txt
```

It reports 12,060 and 12,838 patterns, 10,164 in common, 81.65% overlap and a Jaccard similarity of
0.6898, in about 15 seconds. palsearch is not expected to reproduce PAL's file exactly: see
`libs/palsearch/README.md` (recall) and DESIGN.md §8.3 (1,288 shorts PAL exported with the long
target and stop).

## Output

Everything goes to the console. First the header and, for each file, the number of patterns parsed
(long and short). Then the report:

```
SUMMARY:
File 1: GOOGL_IR_1_1_Delay5.txt
  Total patterns: 8668
File 2: GOOGL_IR_1_1_Delay5.txt
  Total patterns: 8668
Comparison Results:
  Common patterns (exist in both files): 8668
  Patterns unique to file 1: 0
  Patterns unique to file 2: 0
Detailed Breakdown:           the same three counts, split into long and short
Overlap Analysis:
Pattern overlap: 100.00%
Jaccard similarity: 1.0000
```

For n1 and n2 patterns, with c in common:

- **Pattern overlap** = 2c / (n1 + n2), as a percentage (the Dice coefficient).
- **Jaccard similarity** = c / (n1 + n2 − c).

Only the file names are printed in the report, not their directories.

## When two patterns are the same

Two patterns match when `operator==(PriceActionLabPattern, PriceActionLabPattern)` holds
(`libs/priceactionlab/PalAst.cpp`). It compares, in this order:

1. the direction (long or short);
2. the profit target and the stop (as decimals);
3. the volatility and portfolio filter attributes;
4. the pattern expression, structurally: the same tree of `AND`s and `>` comparisons, with each
   price reference having the same price (open, high, low, close, ...) and the same bar offset.

It does **not** compare the pattern's description: its index, file name, dates, win percentage,
profit factor and trade counts. So the same pattern found by PAL and by `palsearch` matches even
though their statistics lines differ. A delayed pattern has shifted bar offsets, so it matches only
the pattern with the same delay.

The same conditions in a different order do not match: `A AND B` is not `B AND A`.

## Implementation

The whole program is `main.cpp`:

| Function | What it does |
|----------|--------------|
| `main` | Parses the command line, asks the questions, checks and parses both files, and calls the comparison. Maps failures to exit statuses. |
| `validateInputFile` | The path exists, is a regular file and can be opened. |
| `parsePatternFile` | Parses a file with `PalParseDriver` and returns its `PriceActionLabSystem`. |
| `comparePatternSystems` | The comparison and the report. |
| `getUserInput`, `getUserYesNo`, `resolveFilePath`, `trim` | The questions. |

`comparePatternSystems` reads every pattern of each file (`allPatternsBegin()` to
`allPatternsEnd()`, the patterns in the order they were read). For each pattern of file 1 it looks
for an equal pattern in file 2, and the other way around. The search is a nested loop, so the time
grows with the product of the two pattern counts. It's quick when most patterns differ early in
the comparison (different markets have different targets), and slower when the files share most
patterns: comparing an 8,668-pattern file with itself takes about 8 seconds, and the DIA
comparison above about 15.

Patterns are counted per occurrence. A pattern that appears twice in a file counts twice in that
file's total and, if the other file has it, twice in the common count.

## Exit status

| Status | Meaning |
|--------|---------|
| 0 | Success (also `--help` and `--version`). |
| 1 | A file system error: a file does not exist, is not a regular file or cannot be read; or the directory given interactively does not exist. |
| 2 | A file cannot be parsed as a PAL pattern file (the parser's error and location are printed), or another error during the run. |
| 3 | A wrong command line (an unknown option, more than two files) or an empty answer to a question. |

## Tests

There are no automated tests for this program. The pattern equality it relies on is tested in
`libs/priceactionlab/test/PalAstTest.cpp` (the `PriceActionLabPattern operator==` test cases).
