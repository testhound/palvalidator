# Price Action Lab Replacement — Requirements and Design

Status: draft for implementation with Claude Code  
Owner: Michael Collison  
Scope: `palvalidator` repository

---

## 1. Purpose

Replace the legacy Windows program **Price Action Lab (PAL)** with a pattern-discovery engine inside
`palvalidator`, so that one Linux program both **discovers** and **validates** price-action strategies.

PAL is closed source, slow, Windows-only and no longer maintained. Its behaviour has been
reverse-engineered from its exports and **verified against real data** (Section 3). The new engine must:

1. Reproduce PAL's search closely enough that its output can be checked against PAL exports
   (same pattern grammar, same trade simulation, same acceptance filters).
2. Produce **PAL's text export format**, so the existing `palvalidator` workflow and tests keep working.
3. For production, also produce the **in-memory intermediate representation** that `palvalidator`
   already consumes: the list of pattern ASTs produced today by the `libs/priceactionlab` parser,
   one entry per strategy.
4. Be fast, deterministic and parallel.
5. Report the number of hypotheses tested in-sample (tested and eligible), as diagnostics in the run
   summary. *(Superseded: this item first asked for the count to feed the multiple-testing
   corrections in `libs/statistics`. Section 8.8 decided otherwise: validation tests the survivors
   out-of-sample, so its corrections count the strategies tested out-of-sample.)*

`libs/pasearchalgo` is legacy code from an earlier attempt and must be ignored.

---

## 2. Background: current workflow

```
OHLC csv ──► palsetup ──► (long T/S, short T/S)
   │                              │
   └────────► Price Action Lab ◄──┘   (Windows; several instances run in parallel;
                    │                  long and short searched separately)
                    ▼
           PAL text export (thousands of patterns)
                    ▼
        palvalidator: parse → AST list → backtest → statistical validation → survivors
                    ▼
        palcodegen: survivors → EasyLanguage / QuantConnect / TradingBlox / WealthLab
```

`palsetup` computes the profit target and stop loss for each side with
`ComputeBootStrappedLongStopAndTarget()` / `ComputeBootStrappedShortStopAndTarget()`
(`libs/timeseries/BootStrapIndicators.h`). These values are **inputs** to the search: together they set
the minimum profitability a pattern must reach (Section 3.7). As of the
`fix/palsetup-bootstrap-reproducibility` branch they are deterministic for a given input file.

Target state:

```
OHLC csv ──► palsetup ──► T/S ──► discovery engine ──┬──► PAL text export (testing / comparison)
                                                     └──► AST list ──► palvalidator (production)
```

---

## 3. Verified PAL behaviour (normative)

Everything in this section was measured on two fixtures (Section 7) and checked against the PAL
manual's workspace documentation:

- **DIA**: 4,303 daily bars (2000-01-10 to 2017-02-15), PAL export of **12,060 patterns**.
- **UNG**: 2,761 daily bars (2007-05-16 to 2018-05-02), PAL export of **6,240 patterns**.

The Python reference implementation in `reference/` encodes these rules. Where a rule is a
hypothesis rather than an exact match, the match rate is stated.

### 3.1 Input data

Plain text, no header, one bar per line: `YYYYMMDD,open,high,low,close`. PAL file names such as
`DIA_IS.txt` are CSV despite the `.txt` extension. Prices are used exactly as given; do not round
or clean them, because strict `>` comparisons are sensitive to equal values (Section 3.5). This
holds for every price series the project loads, not only PAL's files: palsetup, palsearch and
palvalidator read prices as given, and round only order prices (Section 5.11). The one exception
is a bar whose OHLC order adjustment residue breaks by less than a hundredth of a tick, whose high
and low are widened so the bar is valid.

### 3.2 Pattern grammar

A pattern is a **single strict total order (a chain)** over a set of price points:

```
IF  P1 > P2
AND P2 > P3
...
AND Pk-1 > Pk
THEN BUY|SELL NEXT BAR ON THE OPEN WITH <target> AND <stop>
```

- A **price point** is `(field, offset)` with field ∈ {OPEN, HIGH, LOW, CLOSE} and offset = bars ago
  (0 = the signal bar).
- The right-hand side of every condition is the left-hand side of the next one (verified on all
  12,060 patterns). A pattern with k points has k−1 conditions.
- Observed point counts are 4–10. Observed offsets are 0–13 (template offsets 0–8 plus delay 0–5).
  The PAL manual describes the Deep search as "2–9 bar patterns".
- No point appears twice in a pattern.

Implied relations within a bar (H ≥ O, C ≥ L) are never violated by an exported chain, because
every chain was read from real data (Section 3.4).

### 3.3 Templates, search modes and the Index

A **template** is the set of `(field, offset)` points of a pattern with the delay removed, so its
smallest offset is 0. The ordering of the points is not part of the template.

PAL has a fixed **catalog** of templates ("index groups" in the PAL manual). The catalog used in
practice is PAL's **Deep** search (gold add-on), the union of four **search modes**. PAL writes the
header field `Index` in one of **two numberings**, depending on how the search was run:

| Mode | Groups (PAL manual) | Per-mode Index | Global Index | Pattern content | Recovered (42 exports) |
|---|---|---|---|---|---|
| Mixed | 172 | 1–172 | 1–172 | mixtures of O, H, L, C | 157 |
| High Low | 153 | 1–153 | 173–325 | H and L of each bar | **153 (complete)** |
| Open Close | 153 | 1–153 | 326–478 | O and C of each bar | **153 (complete)** |
| Close | 67 | 1–67 | 479–545 | closes only | 58 |
| **Deep (total)** | **545** | | | | **521** |

The counts in this section were first measured on 24 exports (520 templates); the catalog has since
grown to 42 exports and 521 templates (Open Close 130, from GOOGL and TQQQ). Figures not re-measured
on all 42 are marked "(24 exports)".

Most exports (DIA, UNG and 20 others of the first 24) use per-mode numbering. GDX and TSM use the global numbering,
one sequence over all 545 templates in the order Mixed, High Low, Open Close, Close. Verified: each of
the 277 global Indexes above its mode's per-mode range has exactly the shape of (global Index − mode
offset), with no exception. The catalog therefore stores the **per-mode Index**, and readers must accept
both numberings (`build_catalog.canonical_index`). The engine's PAL-compatible writer emits per-mode
numbering.

Verified properties:
- Within a mode, **each per-mode Index maps to exactly one shape**, across 42 exports and about
  335,000 patterns: **0 conflicts**.
- The mode of a pattern can be recognised from its fields: closes only → Close; H and L of every bar
  → High Low; O and C of every bar → Open Close; anything else → Mixed.
- **Six shapes are shared by two Indexes** (Close 5/24, 6/29, 7/40, 8/31, 16/17; Mixed 31/169; Close
  7/40 appeared with the later exports). PAL reports the lower Index in 224 of 239 such patterns (24
  exports, five shared shapes). The generator must not emit the same ranking twice;
  report the lowest Index.
- The still-missing Indexes are the same across all 42 exports (Mixed 110–119 and 156–160; Close 1,
  9, 10, 14, 15, 20–23). They are most likely templates with few points (e.g. Close 1 is
  presumably the 3-point C0,C1,C2) that fire too often to ever reach the profitability threshold, so
  they may never appear in any export. Their exact shapes are unknown.

The recovered catalog is `reference/pal_template_catalog.json` (keyed by mode and Index), built by
`reference/build_catalog.py`, which merges any number of exports and reports conflicts.

### 3.4 Pattern generation

PAL generates candidates from the data itself:

1. **Index Date window (PAL "Search Depth").** Only the most recent **500 bars** are used as Index
   Dates (DIA: exactly the last 500 trading days; UNG: 490 distinct dates within the last 500). The PAL
   manual describes Search Depth (default 500, minimum 250 recommended) as the number of recent bars in
   which each reported pattern "must have at least one trade". The data shows the actual rule is an
   **occurrence** of the ranking in the window, not a counted trade: 48 exported DIA long patterns have
   no counted trade in the window. Search Depth must be configurable; the production default is the
   entire in-sample history (Section 5.10), with 500 bars as the PAL-compatible setting.
2. For each template and each bar `t` in the window, read the **ranking** of the template's points
   on bar `t` (highest to lowest). That ranking is a candidate pattern. Every candidate therefore
   occurred at least once.
3. Evaluate the candidate over the **entire** history (not just the window) at each delay
   d = 0..5 (Section 3.6); choose one delay (Section 3.8); keep it if it passes the filters
   (Section 3.7).
4. **One pattern per ranking.** No ranking appears twice in the export, and no ranking appears
   with more than one delay (verified: 12,060 distinct rankings).
5. **Index Date** in the export is the bar the ranking was read from. With the delay removed, the
   ranking holds on its Index Date for 11,817 of 12,060 patterns; the other 243 involve equal
   prices (Section 3.5). In the reference regeneration the Index Date equals the **latest**
   occurrence of the ranking in the window for 98.7% / 98.3% (DIA long / short) and 93.1% / 94.1%
   (UNG) of matched patterns.

**Delay.** The delay is a pure backward shift: every offset is increased by d. Evaluating a delayed
pattern at bar t is the same as evaluating the undelayed ranking at bar t − d. In an exported
pattern, **d = smallest offset**. (Source: Harris, *Profitability and Systematic Trading*, ch. 7,
confirmed by the data.)

### 3.5 Ties (equal prices)

DIA: 243 of 12,060 exported patterns, UNG: 490 of 6,240 (UNG prices are lower and coarser, so ties
are more common) contain two points whose prices were **exactly equal** on the Index Date
(e.g. C6 = C1 = 198.75 on 2017-01-13), yet PAL wrote them with `>`. PAL breaks ties in an order that
could not be determined (both older-first and newer-first occur). Pattern **evaluation** uses strict
`>`, so these patterns do not fire on their own Index Date.

Requirements:
- Evaluation: **strict `>`** always (verified: `>=` reproduces only 22% of patterns).
- Generation, PAL-compatible mode: for a ranking containing ties, emit a candidate for **each**
  ordering of the tied group(s) (2^k candidates for k tied pairs, rarely more than 1–2 pairs). The
  result is a superset of PAL's choice.
- Generation, default production mode: skip tie-containing rankings at that bar (the same ranking
  is still generated from any tie-free occurrence in the window).

### 3.6 Trade simulation (verified DIA 12,060 / 12,060 and UNG 6,240 / 6,240)

For a signal on bar t (the full delayed pattern holds at t):

1. **Entry** at `Open[t+1]`.
2. Long: target = entry × (1 + T/100), stop = entry × (1 − S/100).
   Short: target = entry × (1 − T/100), stop = entry × (1 + S/100).
3. **Exits are checked from the entry bar onward**, using each bar's High and Low.
   Long: stop hit if `Low ≤ stop`, target hit if `High ≥ target`; short mirrored.
4. **Both hit on the same bar → loss.**
5. A trade that has not exited by the last bar is **not counted**.
6. **One position at a time, delay-aware.** A signal at bar t is taken only if the *undelayed*
   formation bar `t − d` is **≥ the previous trade's exit bar**. For d = 0 a signal on the exit bar
   itself is allowed (entry on the next open). This rule is essential: ordinary "skip signals while
   in a position" logic reproduces only 89% of patterns, and the mismatch grows with delay.
7. Statistics: `Trades` = counted trades; `PL` = % winners for a long pattern, `PS` = % winners for a
   short pattern, the other field is printed as 100 minus it; `CL` = maximum consecutive losers.

Gap handling at the open, strict vs non-strict exit comparisons, and float32 arithmetic were all
tested and make no difference on DIA.

These are PAL's rules (`--pal-compatible`). The palsearch command searches with PAL's exit rules
by default too: same-day exits and no holding period (Section 8.6); the validation exit rules are
chosen when palvalidator runs. Either rule can be changed, as palvalidator's backtester does
(`ExitRules.h`): without same-day exits, step 3 starts at the bar after the entry bar, and a
**maximum holding period** N (0 = none, the default; palvalidator's default is 8 bars per side) adds
a time exit: a trade not closed by bar t+1+N exits at `Open[t+2+N]`, a win if that return is
positive (an exit at exactly the entry price is a loss), unresolved if bar t+2+N is past the data.
In production, targets and stops are rounded to the execution tick and step 6 uses the signal bar
(Section 8.6).

Implementation note: the outcome of a signal at bar t (win/loss, exit bar) depends only on
(side, T, S, exit rules, t). Precompute it once per side as an `OutcomeTable` and reuse it for every
pattern.

### 3.7 Acceptance filters (PAL search parameters)

PAL's workspace asks for these per search line; the observed exports agree with them:

| Parameter | PAL behaviour | Source of the value | Evidence |
|---|---|---|---|
| Minimum profitability (long, short) | `win% ≥ threshold` per side | **palsetup**: `Pf / (Pf + T/S)` with Pf = 2, e.g. DIA long 72.04542098%, short 66.91972159%; UNG long 69.43621842%, short 69.94339072% | DIA long/short and UNG long: minimum exported win% sits just above the palsetup value. UNG short: 52 patterns are below it (minimum 69.23%), unexplained; the owner may have entered a different value |
| Minimum profit factor | separate PAL setting | user setting, about 1.90–1.95 | With fixed exits PF = P/(1−P) × T/S, so the profitability threshold already implies PF ≥ 2; a PF setting below 2 does not bind |
| Minimum trades | `Trades ≥ N` | user setting (8–10; PAL default 20) | Minimum observed: DIA 9, UNG 10 |
| Maximum consecutive losers | `CL ≤ N` (PAL shows "< N+1") | user setting (4; PAL default 3) | Maximum observed: 4 in both |
| Delay | on/off; range 1–N, N ≤ 25 (default 5) | user setting (5) | Delays 0–5 observed: delay 0 is always a candidate |
| Search Depth | 500 bars | user setting | Section 3.4 |
| Search type | Deep = Close + Mixed + High Low + Open Close | user setting | Section 3.3 |
| Trade input | next bar's Open (Close entry also exists in PAL) | user setting | All exports use Open |

All of these must be configurable. Harris's own worked example (T = 2%, S = 4%, "minimum profitability
80% (min Profit factor = 2)") matches the profitability rule exactly.

**Time exits (owner decision, step 10b).** The threshold is the win % at which wins of +T and losses
of −S give profit factor Pf. A trade closed by the maximum holding period ends at neither, so the
threshold is compared with the **nominal win %** `100 · G / (G + L)`, where G counts one unit per
target exit plus each time-exit gain divided by T, and L one unit per stop exit plus each time-exit
loss divided by S. Passing it means a nominal profit factor `G·T / (L·S) ≥ Pf`. Without time exits
G and L are the win and loss counts and the test is PAL's, bit for bit. The reported win % (export,
CL, test 10) stays the backtester's: a trade with a positive return is a win. The run summary lists
each pattern's nominal profit factor next to its win % (and its number of time exits);
`minProfitFactor` uses the same nominal profit factor, and the delay policy ranks delays by the
nominal win % (Section 3.8).

**palsetup integration.** The owner intends to fold palsetup into palvalidator, so that the target,
stop and minimum profitability per side are computed by the existing `libs/timeseries` code
(`ComputeBootStrappedLongStopAndTarget` / `ComputeBootStrappedShortStopAndTarget`, then
`Pf / (Pf + T/S)`) and passed straight into the search configuration (Section 5.7). palsetup's output
also includes the in-sample / out-of-sample split, which defines the data the search runs on.

### 3.8 Delay selection (hypothesis)

The PAL manual says that with delay on, "PAL will determine the best value for the delay to apply in
each pattern discovered". Of the delays that pass the filters, PAL keeps one. The best rule found:

> The **maximum win % among the passing delays, ties to the smallest delay.**

Equivalently: scan d = 0, 1, …, N, keep the first delay that passes, and replace it only with a later
delay whose win % is strictly higher. That is how the reference (`choose_delay`) and
`PalCompatibleDelayPolicy` implement it; a unit test checks the two descriptions agree. With a
maximum holding period, `PalCompatibleDelayPolicy` ranks by the nominal win % the threshold tests
(Section 3.7); without time exits it is the win %, bit for bit, so `--pal-compatible` is unaffected.

Two measures:

- **Rule accuracy given PAL's ranking.** Apply the rule to PAL's own ranking for every exported DIA
  pattern (excluding the 1,288 mirrored shorts, Section 8.3), whether or not the search recovers that
  ranking: the chosen rule picks PAL's delay for **10,221 of 10,772** (about 95%). The rule
  **maximum win %, ties broken by fewer consecutive losses, then the later delay** picks it for only
  **8,624 of 10,772**; "the smallest passing delay" also does worse.
- **End to end (acceptance test 7).** The search finds the same ranking *and* the same delay, as a
  share of all exported patterns (excluding mirrored): DIA 93.0% long / 96.2% short (10,164 of
  10,772), UNG 88.8% long / 86.0% short. The 57 DIA patterns between 10,221 and 10,164 are rankings
  the search does not recover.

Cases exist where delay 0 passes and a later delay is clearly better, yet PAL kept delay 0, and vice
versa, so no rule based only on the full-history statistics of each delay can be exact. Make the delay
rule a pluggable policy.

### 3.9 Export format

```
Code For Selected Patterns
----------------------------------------------------------------------------------------------------------------------------------
 
{File:DIA_IS.txt  Index:5  Index Date:20170215  PL:76.19%  PS:23.81%  Trades:42  CL:4}

IF CLOSE OF 3 BARS AGO > CLOSE OF 4 DAYS AGO
AND CLOSE OF 4 BARS AGO > CLOSE OF 5 BARS AGO
...
THEN BUY NEXT BAR ON THE OPEN WITH
PROFIT TARGET AT ENTRY PRICE + 1.08202 %
AND STOP LOSS AT ENTRY PRICE - 1.394308 %
----------------------------------------------------------------------------------------------------------------------------------
 
```

- The traded side's percentage is printed with 2 decimals; the other side is 100 minus it with
  trailing zeros trimmed (`PL:76.00%  PS:24%`, `PL:20%  PS:80.00%`).
- PAL sometimes writes `DAYS AGO` instead of `BARS AGO`, even mid-chain. **Readers must accept both;
  the writer should always emit `BARS AGO`.**
- Short: `THEN SELL NEXT BAR ON THE OPEN WITH`, `PROFIT TARGET AT ENTRY PRICE - T %`,
  `AND STOP LOSS AT ENTRY PRICE + S %`.
- Target and stop are printed exactly as supplied.
- Within each run's block of patterns, patterns are ordered by Index Date, newest first.
- `reference/pal_ref.py:format_pattern` reproduces all 12,060 DIA blocks exactly (whitespace and
  BARS/DAYS normalised).

### 3.10 Evidence summary

| Check | DIA | UNG |
|---|---|---|
| All patterns are single chains | 12,060 / 12,060 | 6,240 / 6,240 |
| Trade simulation (Trades, win %, CL) | **12,060 / 12,060** | **6,240 / 6,240** |
| Ranking holds on Index Date | 11,817 / 12,060 (rest are ties) | 5,750 / 6,240 (rest are ties) |
| Export writer round-trip | 12,060 / 12,060 | – |
| Catalog conflicts (mode, Index → shape) | 0 | 0 (also 0 across all 42 exports) |
| Generator recovers PAL rankings — long | 6,208 / 6,243 (99.4%) | 1,828 / 1,853 (98.7%) |
| — short | 4,506 / 4,529 (99.5%) | 4,266 / 4,387 (97.2%) |
| Same ranking and same delay, of all exported patterns (excluding mirrored) — long / short | 93.0% / 96.2% | 88.8% / 86.0% |
| Generated but **not** in PAL export — long / short (share of generated) | 22.9% / 5.9% | 48.1% / 19.8% |
| Hypotheses evaluated per side (500-bar window) | 944,358 | 683,250 |
| Generator runtime per side (Python, 520-template catalog) | ~7 s | ~5 s |
| C++ search, both sides (500-bar window; 1 thread / 32 threads) | 0.30 s / 0.034 s | – |

UNG generator runs use minimum trades 10 (the observed minimum); DIA uses 9. The recall rows were
measured with the 520-template catalog and are unchanged with 521 (acceptance test 7). The hypothesis
counts are with the 521-template catalog and a shape shared by two templates counted once (Section 8.8);
the first measurements (834,540 and 631,218) predate both.

---

## 4. Requirements

### 4.1 Functional

- **F1 Inputs:** OHLC file (PAL format and the formats `libs/timeseries` already reads), template
  catalog (JSON), per-side target/stop percentages (from palsetup or configuration), search
  settings (Section 5.7).
- **F2 Generation:** implement Section 3.4 for every catalog template, for long and short, in one run.
- **F3 Simulation:** implement Section 3.6 exactly.
- **F4 Filters:** implement Section 3.7 with configurable thresholds.
- **F5 Delay policy:** implement Section 3.8 as the default `PalCompatible` policy; allow other
  policies (e.g. `BestWinRate`, `ZeroOnly`, `AllPassing` for research).
- **F6 Outputs:**
  - (a) PAL text export (Section 3.9), loadable by the existing parser.
  - (b) The in-memory AST list `palvalidator` consumes, built with the existing
    `libs/priceactionlab` AST classes — the same structure the parser yields for the same text.
  - (c) A run summary: hypotheses tested per side, per search mode and per delay; candidates; survivors;
    runtime; seed/settings.
- **F7 Hypothesis counts:** report in the run summary the number of (ranking, delay) hypotheses
  evaluated, the number of distinct rankings, and the number of **eligible** hypotheses (those with at
  least `minTrades` occurrences, i.e. ones that could possibly pass), per side, mode and delay
  (Section 5.10). *(Superseded: F7 first asked to expose these to `libs/statistics` for the
  multiple-testing corrections; Section 8.8 decided they are in-sample diagnostics only.)*
- **F8 Catalog tooling:** load the catalog from JSON; provide the catalog builder that merges any
  number of PAL exports and reports conflicts (port of `reference/build_catalog.py`, or keep the
  Python script as a tool).
- **F9 Compatibility mode:** a `--pal-compatible` switch enabling the tie-permutation behaviour of
  Section 3.5, the PAL delay policy and the 500-bar candidate window, intended for regression against
  PAL exports. *(Not implemented: tie permutation. The search skips tie-containing rankings in every
  mode, `--pal-compatible` included; the summary reports `ties: skipped`.)*
- **F10 Candidate window:** configurable as bars, calendar duration, fraction of the in-sample period,
  occurrence probability, or the entire in-sample history (Section 5.10).
- **F11 Backtester agreement:** the existing `libs/backtesting` backtester must reproduce the search's
  Trades, win % and CL for every discovered pattern on the same data (Section 6, test 10), subject to the
  delay-blocking decision in Section 8.6.

### 4.2 Non-functional

- **N1 Determinism:** identical inputs and settings give byte-identical outputs regardless of thread
  count. Order output by (Index Date desc, side, mode, Index, ranking) or another total order.
- **N2 Performance:** a full two-sided DIA search (the whole catalog, currently 521 templates; 4,303 bars) should complete in well
  under one second of CPU per side in C++ (measured, test 9: 0.30 s single-threaded and 0.034 s on 32
  threads with the 500-bar window, 0.35 s and 0.042 s with the whole history); scale linearly with templates and bars; parallel over
  templates via `libs/concurrency`.
- **N3 Numerical fidelity:** compare raw input prices; no rounding before comparisons, in the search
  and in validation alike (Section 5.11: the data is never rounded at load; only order prices are
  rounded to the tick). Use the project's `Decimal` type or `double` consistently; DIA showed no
  difference between float32 and float64 for exits, but strict comparisons must use unmodified
  input values.
- **N4 Testability:** every rule in Section 3 has a unit test; the golden DIA fixtures run in CI.
- **N5 No dependency on `libs/pasearchalgo`.**

---

## 5. Design

### 5.1 Placement in the repository

As built (the file-by-file table is in `libs/palsearch/README.md`):

```
libs/palsearch/      the search library, namespace mkc_palsearch: catalog, ranking signatures,
                     OutcomeTable, exit rules, simulator, delay policy, filters, engine,
                     export writer, AstBuilder, run summary, command line; test/ holds the
                     unit and golden tests (acceptance tests 2-10)
src/palsearch/       the palsearch command (a thin main around SearchCommandLine)
libs/palsetup/       palsetup's computing code as a library (step 9), used by palsetup and
                     palsearch --setup
docs/pal-replacement/reference/
                     the Python reference, including build_catalog.py (kept as the catalog tool)
```

*(Superseded: the first draft suggested `libs/patterndiscovery` and `src/paldiscovery`. That name
belonged to legacy discovery code, since removed (SURVEY.md §7 decision 4); `libs/palsearch` avoids
confusion with it in the git history.)*

Before implementing, read `libs/priceactionlab` (parser, AST node types, how a pattern's
description fields — file, index, index date, PL, PS, trades, CL — are stored) and
`src/palvalidator` (how the parsed list is consumed), and build ASTs that are indistinguishable
from parsed ones.

### 5.2 Core algorithm: ranking signatures

For one template with k points:

1. Build an n × k matrix M with `M[t][j] = price(field_j, t − offset_j)`.
2. For each bar, compute the **ranking** of the k values (argsort, highest first) and a **valid**
   flag (t ≥ max offset and all k values distinct). Encode the ranking as a compact key
   (k ≤ 10, so a permutation index fits in 22 bits, or pack 4 bits per position into a `uint64_t`).
3. Group valid bars by key: `key → sorted vector of bars`. This single O(n·k log k) pass yields,
   **for every pattern the template can produce, every bar on which it fires.** Two bars with the
   same key satisfy exactly the same chain; a bar with ties satisfies no strict chain.
4. Candidate keys = keys occurring on a valid bar in the Index Date window; Index Date = latest such
   bar.
5. For each candidate key and delay d: firing bars = group bars + d; simulate with the
   `OutcomeTable`; apply filters; choose a delay with the `DelayPolicy`.

Cost: one signature pass per template plus, per candidate, a walk over its firing bars (typically
10–80). The `OutcomeTable` makes each trade O(1). No per-pattern scan of the full history and no
per-bar AST evaluation is needed.

### 5.3 OutcomeTable

Per (side, T, S): arrays `outcome[t] ∈ {win, loss, unresolved}` and `exitBar[t]` for a signal at bar t
(entry `Open[t+1]`), using the rules in 3.6 steps 1–5. Build cost O(n · average holding period). Shared
read-only across threads.

### 5.4 Simulation (3.6 step 6)

```
busy = −∞
for t in firing bars (ascending):
    if t − d < busy or outcome[t] == unresolved: continue
    record outcome[t]; busy = exitBar[t]
```

### 5.5 Delay policy and filters

`AcceptanceFilter::passes(trades, winPct, maxCL)` with `threshold = 100·Pf/(Pf + T/S)`.
`PalCompatibleDelayPolicy`: the maximum win % among passing delays, ties to the smallest delay (scan
d = 0..maxDelay, keep the first passing, replace only on a strictly higher win %).

### 5.6 Outputs

- `PalExportWriter` writes Section 3.9 exactly.
- `AstBuilder` converts (template, ranking, delay, side, T, S, stats) into the existing AST types: a
  chain of greater-than comparisons joined by AND, entry on next open, percent target and stop, and
  the description fields (file name, Index, Index Date, PL, PS, Trades, CL).
- Both outputs come from the same internal `DiscoveredPattern` record, so they cannot disagree.
  A test parses the text output with the existing parser and checks it equals the built AST list.

### 5.7 Configuration

| Setting | Default | Notes |
|---|---|---|
| `candidateWindow` | entire in-sample (production); 500 bars (PAL-compatible) | Section 5.10 |
| `delayEnabled`, `maxDelay` | true, 5 | PAL allows 1–25 |
| `minProfitabilityLong`, `minProfitabilityShort` | from palsetup | `Pf/(Pf+T/S)`, Pf = 2 |
| `targetLong`, `stopLong`, `targetShort`, `stopShort` | from palsetup | percent of entry |
| `minProfitFactor` | 0 (off) | PAL setting; non-binding when ≤ 2 |
| `minTrades` | 9 | owner uses 8–10 |
| `maxConsecutiveLosers` | 4 | |
| `searchModes` | Close, Mixed, HighLow, OpenClose | PAL Deep search |
| `delayPolicy` | PalCompatible | |
| `exitPrices` | rounded to the security's execution tick (production); unrounded (PAL-compatible) | Section 8.6 |
| `tieMode` | Skip (production) / Permute (PAL-compatible) | 3.5 |
| `catalog` | path to JSON | |
| `threads` | hardware | output must not depend on it; 1 when called inside an outer parallel loop (5.9) |
| `delayBlockingRule` | SignalBar (production); PalFormationBar (PAL-compatible) | Section 8.6 |
| `sameDayExits` | yes (the palsearch command, production and PAL-compatible) | Sections 3.6, 8.6; palvalidator's "same day exits" |
| `maxHoldingPeriodLong`, `maxHoldingPeriodShort` | 0 = none (the palsearch command, production and PAL-compatible) | Sections 3.6, 3.7, 8.6; palvalidator's "max holding period" |

The search configuration should be one struct, filled by the palsetup code in production and from a
config file or command line in testing. (The struct's own exit defaults, `SearchConfiguration` and
`ExitRules`, stay palvalidator's: no same-day exits, 8 / 8. The palsearch command sets PAL's.)

### 5.8 Multiple-testing integration

**Decided (Section 8.8): nothing is passed to `libs/statistics`.** The search selects on in-sample
data; validation tests the survivors on out-of-sample data the search never saw, and its corrections
count the strategies tested out-of-sample (`m` = container size, as `libs/statistics` already does).
The search is never rerun under permutation. The engine reports, per side, mode and delay, the
(ranking, delay) hypotheses tested, the distinct rankings and the eligible hypotheses, in the run
summary only, as diagnostics. DIA, 500-bar window, 521 templates: 944,358 tested per side (157,393
rankings × 6 delays), 148,219 eligible (≥ 9 occurrences).

*History (superseded):* the first draft proposed passing the eligible count to the multiple-testing
procedures instead of the survivor count, and rerunning the whole search on each permuted series in
the Masters and Romano-Wolf tests.

### 5.9 Concurrency

**Unit of work: one template.** The templates (521 of PAL's 545 in the catalog) are independent: each needs one ranking-signature pass
over the data followed by evaluation of its candidates. Search modes are **not** the unit of
parallelism: they are badly unbalanced (Close 67 templates, Mixed 172), so one thread per mode would
leave cores idle and cap parallelism at four.

- Submit templates to the `libs/concurrency` thread pool in small chunks (dynamic scheduling), so uneven
  template costs balance out.
- **Both sides inside one task.** The signature pass is independent of side; compute it once per template
  and evaluate long and short from the same grouping. The two `OutcomeTable`s (one per side) are built
  once before the search and shared read-only.
- **Determinism.** Each task returns its own result list. Results are merged after all tasks finish and
  sorted into the total order of N1. Cross-template de-duplication (templates sharing a shape, Section 3.3)
  happens during the merge in (mode, Index) order, so the lowest Index wins regardless of which thread
  finished first.
- **Search modes** remain a configuration option (`searchModes`, default all four) for PAL comparison,
  research and debugging; they only filter the template list.

**Two levels, never nested.** A single search of DIA or UNG should take well under a second in C++, so
parallelism inside one search matters little. The search runs on **in-sample data only** and is never
repeated under permutation: Monte Carlo permutation testing in `libs/statistics` runs on
**out-of-sample data only**, on the strategies the search produced (see Section 8.8). The engine must
support both:
1. **Inner parallelism** (threads over templates) for a single search.
2. **Single-threaded mode** for use inside an **outer** parallel loop, for example searching many markets
   at once (one market per task). This gives near-linear scaling without nested thread pools.

### 5.10 Candidate window (Search Depth)

The window decides **which rankings become candidates**: a ranking is a candidate only if it occurs in
the window. It has **no effect on evaluation**, which always uses the entire in-sample history.

PAL's 500-bar default has no stated rationale and is daily-bar specific (about two years). The owner is
sceptical of it: a two-year bull market, for example, may hide short-side setups. Measured on DIA
(`palsearch --pal-compatible --window N`, 521 templates; tested and eligible are the same for both
sides):

| Window | Hypotheses per side | Eligible (≥ 9 occurrences) | Passing long | Passing short |
|---|---|---|---|---|
| 500 bars (PAL) | 944,358 | 148,219 | 8,050 | 4,788 |
| 1,000 bars | 1,583,478 | 169,309 | 9,745 | 5,747 |
| 2,000 bars | 2,726,682 | 174,277 | 10,151 | 6,028 |
| Entire in-sample (4,303) | 4,886,112 | 174,511 | **10,170** | **6,044** |

(The first measurements, with the Python reference, the 520-template catalog and shared shapes counted
twice, differed by a few patterns and up to 17% in the counts; the findings are unchanged.)

Findings:
- The 500-bar window drops about **21% of patterns that pass**, on both sides (DIA's last 500 bars were a
  mostly rising market, yet the short side lost the same share).
- Raw hypotheses grow 5.2× from 500 bars to the whole history, but **eligible** hypotheses grow only 18%:
  most extra candidates are rare rankings that cannot reach the minimum trade count, so a full-history
  search costs little in runtime and adds few testable candidates. (The first draft also argued from
  multiple-testing corrections on the eligible count; Section 8.8 superseded that.)

Configuration options (F10):

| Form | Meaning |
|---|---|
| `bars: N` | last N bars (PAL: 500) |
| `duration: 2y` | calendar duration converted to bars for the data's time frame (≈ 104 weekly, ≈ 3,250 hourly bars for 2 years) |
| `fraction: 0.12` | last fraction of the in-sample period (500 bars = 11.6% of DIA, 18% of UNG) |
| `occurrenceProbability: p` | `W = −N·ln(1 − p) / minTrades`: the window in which a pattern firing exactly `minTrades` times in N in-sample bars occurs at least once with probability p. 500 bars on DIA corresponds to p ≈ 0.65; the same p gives ≈ 290 bars for UNG. Works across time frames |
| `full` | entire in-sample history |

Defaults: **`full`** in production; **`bars: 500`** in PAL-compatible mode (acceptance tests 6 and 7).

**Follow-on study (Section 8.7):** choose the production setting empirically by out-of-sample survival.

### 5.11 Price loading and order rounding (owner decision, December 2026)

Two different things were once both called rounding; they are now separate:

- **Series loading.** palsetup (and `palsearch --setup`), palsearch and palvalidator read every
  price **exactly as given**, whatever the symbol (`CsvReaderFactory::loadOhlcTimeSeriesAsGiven`).
  `--symbol` only selects the security's attributes. Near-equal prices are **not** merged. The one
  repair: a bar whose OHLC order is broken by less than **a hundredth of the security's tick**
  (`ohlcRepairTolerance`, 1e-4 for equities) has its high and low widened to cover its open and
  close; open and close are kept. A larger violation (a tick or more) is a data error
  (`TimeSeriesEntryException`) in every format: PAL, WealthLab, CSI, CSI extended, TradeStation
  and Pinnacle. (Without the repair, the error-checking CSI, TradeStation daily and Pinnacle
  readers skip such a bar with a message, as before; palsetup, palsearch and palvalidator always
  load with the repair.) The count is printed (`[Prices]`), written in the run summary
  (`prices:`) and in the settings file (`data.ohlcRepairedBars`).
- **Order rounding**, unchanged: targets and stops are rounded to the security's execution tick
  (`--exit-prices tick`, `ExitPriceRounding`, the backtester's broker; Sections 8.6 and 8.12),
  because real orders fill at real ticks.

**History.** From 2026-05-12 to this decision, palsetup and palvalidator (and palsearch with
`--symbol` or `--setup`) rounded the series at load by the symbol's attributes
(`SplitAdjustedEquityRounding`: equities to 1/8 before 1997-06-01, 1/16 to 2001-04-08, then
cents; futures to their tick). It was added because adjusted WealthData files can break the OHLC
order by a few millionths, which the readers reject, and because the clean-start analysis was
written for prices on a tick grid. But adjusted prices are not on the exchange grid (their grid is
the tick times the adjustment factor), so rounding them merges prices that really differ.
Setups made in that period hold rounded `<SYM>_IS.txt`/`<SYM>_ALL.txt` files until rerun.

**Measurements behind the decision** (WealthData files, 2000–2026):

| Measure | SPY | QQQ | DIA |
|---|---|---|---|
| OHLC order violations | 0 | 0 | 0 |
| Price pairs within 10 bars closer than 1e-5 (noise) | 0 | 0 | 1 |
| ... 1e-5 to 1e-3 (float32 or adjustment residue) | 13 | 37 | 4 |
| Exact ties in the same pairs | 1,890 | 2,709 | 2,313 |
| Clean start, rounded / as given | bar 5 / 5 | 5 / 5 | 5 / 5 |

Real one-cent differences start around 0.008 (a cent times the adjustment factor). Of the 80
WealthData/WealthLab files, only EWZ breaks the OHLC order: 261 of 6,460 bars, by at most 4.98e-5;
260 need the repair at the project's 8 decimals (one is in order once read; `OhlcRepairTest`).

On SPY's in-sample period of 2000-01-10 to 2017-02-13 (4,301 bars), rounding at load changed 902
of 3.35 million price comparisons in 10-bar windows (717 in the 1/16 period), 900 of them into
ties. The search of 2000-01-10 to 2020-12-31 (5,279 bars) with the same settings, rounded against
as given: 21,363 patterns in common, of which 1,166 differ in Trades, win % or CL (win % by 3.8
points on average, at most 12.6); 865 found only rounded, 819 only as given. Validation of the same 22,228 patterns (Unadjusted, same-day exits):
rounded against as given differed no more than two rounded runs differ from each other (200 of
the 203–204 permutation survivors shared either way, p-values within 0.008, none crossing 0.05;
the same 13 final survivors with equal Trades, win % and CL; the meta-strategy's profit factor
equal to 4 decimals). Setup targets and stops move slightly (SPY long stop 1.4400% → 1.4376%).

---

## 6. Verification and acceptance

Tests in order of dependency. Fixtures in Section 7.

1. **Parser compatibility:** the existing `priceactionlab` parser reads every block of the DIA export
   (including `DAYS AGO`).
2. **Simulator (exact):** for every pattern in both exports, the C++ simulator reproduces Trades,
   win % and CL — **DIA 12,060 / 12,060 and UNG 6,240 / 6,240 required.** This is the most important
   test.
3. **Index Date check:** with the delay removed, each ranking holds on its Index Date for all patterns
   except those with ties (expected DIA 11,817 / 12,060, UNG 5,750 / 6,240).
4. **Writer round-trip:** writing each parsed pattern reproduces its export block (12,060 / 12,060,
   BARS/DAYS normalised).
5. **AST equivalence:** text → parser → AST list equals `AstBuilder` output for the same patterns.
6. **Generator vs reference:** for DIA, both sides, the C++ engine produces **exactly** the same
   patterns as `reference/regen.py` (same rankings, delays, Index Dates, stats). Cross-implementation
   equality is required even where PAL itself differs.
7. **Generator vs PAL (tracked, not exact):** report recall of PAL rankings and same-delay rate on both
   fixtures (reference values in Section 3.10). Recall must stay at or above the reference values
   (DIA ≥ 99.4% / 99.5%, UNG ≥ 98.7% / 97.2%), with identical Trades, win % and CL for every recovered
   ranking. Extra patterns are expected (Section 8.2).
8. **Determinism:** identical output across runs and thread counts.
9. **Performance:** benchmark the full DIA search; record runtime. Verify single-threaded mode and
   inner-parallel mode give identical output.
10. **Backtester agreement:** run every discovered pattern through the existing `libs/backtesting`
    backtester on the same in-sample data and T/S (no commissions or slippage). Trades, win % and CL must
    equal the search's values for all patterns, exactly, with the production settings (SignalBar,
    tick-rounded exits; Section 8.6), for each exit configuration of a grid configured the same way
    in both: same-day exits yes/no × maximum holding period none, 8/8, 5/12 (long/short). The
    backtester trades one position at a time.

---

## 7. Fixtures and reference material

| File | Purpose |
|---|---|
| `fixtures/DIA_IS.txt` | DIA in-sample daily OHLC, 4,303 bars, 2000-01-10 → 2017-02-15 |
| `fixtures/DIA_IR_1_1_Delay5.txt` | PAL export, 12,060 patterns (long T/S 1.08202/1.394308; short T/S 1.197429/1.211169; plus 1,288 short patterns exported by mistake with the long T/S, Section 8.3) |
| `fixtures/DIA_palsetup.txt` | palsetup output for DIA (profitability thresholds, T/S) |
| `fixtures/UNG_IS.txt` | UNG in-sample daily OHLC, 2,761 bars, 2007-05-16 → 2018-05-02 |
| `fixtures/UNG_Patterns_1_1_Delay5.txt` | PAL export, 6,240 patterns (long T/S 2.9257312/3.323406; short T/S 2.9244484/3.4026765) |
| `fixtures/UNG_palsetup.txt` | palsetup output for UNG |
| `reference/pal_ref.py` | Reference implementation: loader, parser, writer, simulator, `OutcomeTable`, signature generator, delay policy, filters |
| `reference/verify_export.py` | `python3 verify_export.py DATA EXPORT` → checks 2 and 3 of Section 6 |
| `reference/regen.py` | `python3 regen.py DATA EXPORT CATALOG SIDE T S [--min-trades N --max-cl N --pf X --window N --max-delay N --out FILE]` → runs the reference generator and compares with PAL |
| `reference/build_catalog.py` | `python3 build_catalog.py CATALOG.json NEW_EXPORT_OR_DIR...` → **additive** (a directory means every `*.txt` in it; non-export files are skipped): merges new exports into an existing catalog, skips exports already included, converts global Index numbers to per-mode, reports per-mode coverage; on any conflict it writes nothing and exits 1. `--rebuild` starts from scratch |
| `reference/pal_template_catalog.json` | Catalog recovered from 42 exports (521 of 545 templates, 0 conflicts), per-mode Index numbering |

The reference code is the executable specification. Where this document and the reference code
disagree, the reference code reflects what was measured; raise the discrepancy rather than guessing.

---

## 8. Open questions and known gaps

### 8.1 Catalog completeness
521 of PAL's 545 Deep templates are recovered from 42 exports (Section 3.3; 520 from the first 24). Run `build_catalog.py` over all available
exports (dozens of ETFs, stocks and commodity ETFs) to fill gaps. Some missing Indexes may never appear
in any export (Section 3.3); if a complete catalog matters, it would have to come from PAL itself (for
example, a PAL run with very loose filters on one market so that every template produces output).

### 8.2 Patterns PAL did not export, and delay mismatches
The reference generator recovers 97–99.5% of PAL's rankings with identical statistics, but also finds
patterns that satisfy every known rule and are not in the export: DIA 22.9% / 5.9% (long / short),
UNG 48.1% / 19.8%. This is not related to which side has more patterns. Ruled out by testing:
- run splitting across PAL instances (owner runs one instance per side with all four modes);
- requiring a counted trade, rather than an occurrence, in the last 500 bars;
- a profit-factor filter on actual fills (including gap-through exits);
- duplicate trade sets (exported and unexported patterns do not share trade sets);
- Index Date age, delay, template or mode (extras are spread evenly).

Separately, 4–14% of delay choices differ from the Section 3.8 rule, and some of PAL's choices contradict
every rule based on full-history statistics. Both point to search behaviour inside PAL that is not
visible in the exports (for example, a search order with early termination or a secondary criterion).

**Recommended stance:** treat the new engine as a **superset** of PAL. Acceptance requires that it
recovers PAL's rankings with identical statistics (Section 6, test 7); the extra patterns are legitimate
candidates that palvalidator's statistical validation will filter, and the engine reports the number
of hypotheses tested (as diagnostics, Section 8.8). A controlled PAL run (one search mode, delay off, all settings recorded, loose
filters) would be the best way to investigate further if exact reproduction ever becomes necessary.

### 8.3 Anomalous short run
1,288 short patterns use the **long** T/S (1.08202 / 1.394308) and have a minimum win rate of 60%,
below any threshold in Section 3.7. They come from an export mistake (long-side settings applied to a
short search). They still pass the simulator check and are valid evidence for the catalog, but must be
excluded from filter and generator comparisons.

### 8.4 Tie order
PAL's order for equal prices on the Index Date is unknown (Section 3.5). Permute mode makes the
generator a superset.

### 8.5 Other pattern types
Harris's earlier book describes matched, proportional, split, overlay and inter-market patterns. None
appear in the exports. Out of scope unless current PAL is found to produce them.

### 8.6 Delay-blocking rule and exit rules (decided)
**Decision (owner, step 10).** The backtester is unchanged. `delayBlockingRule` is a search setting
only: **`SignalBar`** in production (flat on the signal bar, `t >= exit bar`), which is what the
backtester and the generated strategy code do (WealthLab 8; TradeStation with pyramiding off;
TradeStation's template defaults, pyramiding 5 and reversal on, follow neither rule), and
`PalFormationBar` for `--pal-compatible`, used only against PAL's exports and the reference. Under
SignalBar a trade still open at the end of the data blocks later signals, as in the backtester (a
backtester cannot apply PAL's rule 5, which needs to know the trade never closes). Test 10 also
found that the backtester rounds every target and stop to the security's execution tick (DIA: 1/16
before 2001, then cents), which alone changed the win % of about 2% of DIA patterns; the owner chose
to make the production search **round exactly as the backtester does** (`ExitPriceRounding`, the
backtester's own target/stop classes and tick policies), since real orders fill at real ticks.
`--pal-compatible` keeps PAL's unrounded prices. With both, test 10 agrees exactly: 21,619 patterns
(DIA and UNG, both sides), none differ.

**Exit rules (owner decision, step 10b).** The search applies palvalidator's two other exit
settings exactly as the backtester does (`ExitRules.h`): **same-day exits** (stop and target
active on the entry bar) and a **maximum holding period** per side (a market exit at the open after
N bars; Section 3.6). The profitability threshold counts time exits by their nominal profit
(Section 3.7, option C). palsearch writes the exit settings it used to the settings file as a
top-level `"exits"` section (`sameDayExits`, `maxHoldingBarsLong`, `maxHoldingBarsShort`; named
apart from `holdingPeriod`, palsetup's ROC period).

**Search and validation exit rules are chosen separately (owner decision, revised).** The palsearch
command's defaults were first palvalidator's own, no same-day exits and 8 / 8 bars (how the
generated WealthLab 8 code trades), and palvalidator took the file's exits with no prompt (Section
9.2, decision 2). They are now **PAL's: same-day exits and no holding period**, with or without
`--pal-compatible`, and palvalidator asks for the validation exit rules in settings mode as in the
legacy mode, showing the search's rules from the file for reference. The owner's reason: patterns
are searched with PAL's exit rules and the validation exit rules are chosen at validation time,
deliberately. The search's statistics then describe the patterns under PAL's rules, not necessarily
under the rules they are validated with; validation measures the patterns again with its own rules.
Delay blocking (`SignalBar`), tick-rounded exits and the full-history window stay the production
defaults; `--pal-compatible` is unchanged. Test 10 is a grid: same-day exits yes/no × holding period none, 8/8, 5/12, for
DIA and UNG, long and short: all 24 agree exactly (from 3,022 to 8,954 patterns each, with up to
22,529 time exits). The default unit-test run checks PAL's exit rules and the production defaults;
the other four combinations are tagged `[test10grid]` and run with `"[test10]"` (about 4.5 minutes in
all), which is required before committing any change to the search's exit or simulation code. `PalMetaStrategy` (several patterns in one strategy) is not covered.

*History: the question as first posed (superseded by the decisions above).*

PAL decides whether a delayed signal may be taken from the **formation bar** (`t − d ≥ previous exit
bar`, Section 3.6 step 6). A conventional "skip signals while in a position" rule, which the existing
backtester was expected to use (step 10 confirmed it: `SignalBar`), matched only 89% of DIA patterns, and the mismatch grows with the delay.
Options considered:
1. **Add PAL's rule to the backtester**, selected by a setting (`delayBlockingRule = PalFormationBar |
   SignalBar`). In-sample backtests then agree exactly with the search, so a pattern selected for passing
   the profitability threshold cannot fall below it in validation.
2. **Keep the backtester's current rule** and accept small differences for delayed patterns; arguably
   closer to how the pattern would be traded live.

The recommendation was option 1, as a setting defaulting to `PalFormationBar`. The owner chose
option 2 (above).

### 8.7 Candidate-window study
Run the search with the window as `bars: 500` and as `full` (and optionally an occurrence-probability
setting) on many markets and time frames; validate with palvalidator; compare out-of-sample survival
rate and out-of-sample profit factor of the validated patterns. If recently-occurring patterns do not
hold up better, drop the window from production use. This was impractical with PAL (6–8 hours per run).

---

### 8.8 Decisions from the step 1 review (owner)

- **Permutation testing and the hypothesis count.** Monte Carlo permutation testing runs on
  out-of-sample data only, never in-sample, and the search is never rerun on permuted data. The search
  selects candidates on in-sample data; validation tests the survivors on out-of-sample data the search
  never saw. The number of hypotheses for any multiple-testing correction in validation is therefore the
  number of strategies tested **out-of-sample** (the survivors), not the number the search evaluated
  in-sample. The search still reports its in-sample counts (tested, eligible) for diagnostics.
- **Comparison with the Python reference (steps 5–6).** Compare generated patterns **as sets** (same
  rankings, delays and statistics); order is irrelevant to the comparison, though N1 still requires a
  deterministic output order. A hypothesis whose shape is shared by two templates is counted **once**.
  The reference generator has been corrected to do the same (it previously re-tested a shared shape
  under its second Index when the first did not pass, which inflated `tested` and `eligible` but did not
  change the patterns).
- **UNG short threshold.** Use palsetup's value (69.94339072%), as for every other side and market. The
  52 exported UNG short patterns below it are a known, unexplained PAL difference (Section 3, filters
  table): list them separately in the comparison as expected mismatches; do not lower the threshold to
  absorb them.
- **Scope.** palsetup's IBS-indicator mode is **out of scope** for the search. **Intraday data is in
  scope**: the search must work on intraday bars (timestamps, not just dates, in the loader, Index Date
  and export writer), and the candidate window must be expressible for intraday data (Section 5.10).

### 8.9 palvalidator results are not reproducible between runs
Two palvalidator runs on the same inputs give different permutation survivors and p-values (for
example 8 vs 10 survivors on QQQ, p-values differing in the second digit). The random generators are
seeded from run-time entropy (`randutils` auto seeding, a permutation stream keyed on the thread id),
and the work is split across a thread pool sized from the machine, so the draws also depend on
thread count and scheduling. With a fixed seed and one thread the runs are byte-identical (used for
the before/after evidence of the decimal-format fix and step 9e; that patch is not committed). The
Unadjusted method's permutation test is now seeded: see "Seeded permutation test" below.

One exception, seen in the step 9f-1 evidence runs: even with a fixed seed and one thread, Masters'
step-down log prints its inherited-strategy list ("(Inherited)" lines) in an order that changes
between runs. `StrategyDataPreparer` builds the strategies on the shared Boost runner pool, which the
one-thread patch does not cover, and appends them in completion order; the step-down then ranks them
with `std::sort` by baseline statistic, which leaves strategies with equal statistics in arbitrary
order. The output files were identical in those runs. In the step 9f-3 runs (QQQ, 120 patterns,
1,000 permutations) the same order also reached Masters' output files: two of four identical legacy
runs wrote the same three survivors, and the same bootstrap results, in a different order in the
survivors file and the bootstrap results file (identical once sorted). In principle the order of tied
strategies can also matter beyond the order: if tied strategies have different exceedance counts, the step-down stops
at whichever comes first.

A second exception, seen in step P-2's SPY verification (Section 9.6): the **meta-strategy's
bootstrap is not covered by the fixed-seed patch**. Two runs of the same fixed-seed, single-thread
build (Bootstrap Analysis Only on the same 215 SPY survivors, same answers) gave the same 13 final
survivors, a byte-identical detailed surviving-patterns report and surviving-patterns file, and the
same required return (8%), but the meta-strategy's bootstrap bounds differed slightly (annualized
GeoMean lower bound 11.50% vs 11.51%, and similar in the second decimal for the other levels), in
the UnifiedMetaStrategy performance file and the bootstrap log. Comparisons of those two files between
builds therefore need tolerance; the other output files compare byte for byte. **Fixed** on the branch
`fix/meta-bootstrap-seeding`: see "Seeded bootstraps" below.

Intended fix (future work, **low priority**: the owner uses only the Unadjusted method): in Masters
and Romano-Wolf, strategies with tied baseline statistics receive the **same step-down decision**:
they are one step of the step-down, all passing or all failing together, not ordered among
themselves. A deterministic order (for example by pattern hash) would make runs repeatable but would
still decide tied strategies differently by an arbitrary key, so it is not the fix. It changes
validation behavior and is not made without approval.

Proposed future work (**not implemented**):
- Report Monte Carlo error for permutation p-values (about sqrt(p(1-p)/N)), and flag strategies whose
  p-value is within that error of the cutoff, so a pass/fail that could flip between runs is visible.

#### Seeded permutation test (built on `validation/seeded-permutation-test`)

The Unadjusted method's permutation test is seeded (the method the owner uses; Masters, Romano-Wolf
and Benjamini-Hochberg keep their entropy-seeded draws).

- **Streams.** Permutation *i* of a strategy is drawn from the key (master seed, `kPermutationDomain`
  "PERMUTAT", the strategy's `deterministicHashCode()`, *i*): for a PalStrategy, its pattern's hash.
  The worker's generator is reseeded from that key before each permutation
  (`DefaultPermuteMarketChangesPolicy`, given the seed through `MonteCarloPermuteMarketChanges` and
  `PALMonteCarloValidation`). A strategy therefore sees the same permutations however many threads
  run, in any order, and in any run with the same seed and pattern (common random numbers across
  runs). Exact for daily data: the EOD synthetic series is drawn afresh from the original factors on
  every permutation. Intraday series are shuffled in place, so their permutations still depend on the
  thread's history. Without a seed (other callers, the tests' defaults) nothing changes.
- **Order.** Each strategy's result is kept at its pattern's position and given to the selection
  policy in the pattern file's order after the parallel loop, so survivors with equal p-values keep
  that order (they were in completion order). The survivor order matters downstream: the level-0
  meta-strategy takes the first pattern that fires.
- **Option.** `--permutation-seed N` (decimal or 0x hexadecimal), profile key `permutationSeed` (a
  JSON whole number), default `kDefaultCrnMasterSeed` (0xbeefbeefc0ffee00, the bootstraps' master
  seed). Used only by the Unadjusted method's permutation test (an error elsewhere, like
  `--null-model`), never a missing setting under `--no-prompts`. Reported after the null model:
  `Permutation Seed: 0xbeefbeefc0ffee00 (default)`, in the run's settings summary and the
  bootstrap log's settings block.

Verification (SPY 2017-2026, the 13,453 patterns of the IR file, `--profile standard --no-prompts
--same-day-exits no --pipeline permutation-only`, RegularizedLogProfitFactorPolicy, 10,000
permutations):

| Run | Survivors |
|---|---|
| The survivor file used for the earlier SPY measurements (an older build) | 560 |
| Master (unseeded), today | 629 |
| Seeded, default seed, two runs | 633, 633 |
| Seeded, `--permutation-seed 1` | 629 |

- The two default-seed runs wrote byte-identical survivor files; their logs differ only in the
  interleaved progress lines, the file-name timestamp and the elapsed time.
- One thread against all 32 (a scratch build with one worker in the Unadjusted pool; 1,000
  permutations): 545 survivors each, byte-identical survivor files and identical p-values
  (2,359 s against 132 s).
- Against today's unseeded run, the default-seed survivors keep all 629 and add 4; seed 1 shares 628
  with it (one each way). The earlier file's 560 is not explained by the seeding: today's unseeded
  build gives 629 on the same inputs (that file was written by an earlier build; not investigated).
- Runtime: 7:28 to 8:46 per seeded run against 7:32 unseeded (the reseeding is negligible).
- Tests: `SeededPermutationTest` (statistics: the same p-values on two pooled runs, on one thread and
  on 2, 3 and all hardware threads, and other p-values with another seed; the same survivors in the same order; the
  policy alone gives the same p-value on a single-thread and a pooled executor; unseeded runs still
  work; a seed is refused by a policy that takes none), `ValidationProfileTest` (the option's values
  and errors, the profile key without loss, where it applies, never missing, the report line).

#### Seeded bootstraps (decided; built on `fix/meta-bootstrap-seeding`)

The per-strategy bootstrap was already reproducible: `TradingBootstrapFactory` builds every engine
from a `CRNKey` (the master seed `palvalidator::config::kDefaultCrnMasterSeed`, the strategy's
pattern hash, the stage, the method, the block length, the fold) with one engine per replicate
(`CRNEngineProvider`), so its draws do not depend on the thread count or on scheduling. The
meta-strategy analysis and the per-strategy regime-mix stage did not use it: every draw came from an
auto-seeded generator, one per worker thread. The permutation test was not changed by this fix; it
is seeded separately ("Seeded permutation test", above).

Decisions (owner):
1. Reuse `kDefaultCrnMasterSeed`; print it in the configuration summary and the reports. The
   `--bootstrap-seed` option is the next step, not part of this fix (below).
2. Seed the per-strategy regime-mix stage too, so that a Bootstrap Analysis Only run on a given
   survivor file is fully reproducible.

Keys. Each stream's key is the master seed, a domain tag, an identity, the place, then what tells
calls at that place apart (`src/palvalidator/filtering/BootstrapSeeding.h`):
- Meta-strategy: domain `kMetaStrategyDomain`; identity `setIdentity` of the survivors' pattern
  hashes, **sorted**, so the survivors' order (which Masters and Romano-Wolf change between runs) does
  not matter; place `MetaSite::*`:

  | Place | Code | Then |
  |---|---|---|
  | `BOOTSTRAP_GEO`, `BOOTSTRAP_MEAN` | `performBootstrapAnalysis` (also block-length sensitivity) | bar level and L, or trade level |
  | `SLICE_GEO` | `bootstrapReturnSlices` (multi-split gate) | trade or bar level, K, L, slice |
  | `FUTURE_RETURNS` | `BoundFutureReturns` | L, then the quantile |
  | `DRAWDOWN` | `BoundedDrawdowns::bcaBoundsForDrawdownFractile` | trade or bar level (and L) |
  | `LOSING_STREAK` | `MetaLosingStreakBootstrapBound` | - |
  | `SELECTION` | `MetaSelectionBootstrap` | - |
  | `REGIME_MIX_STATIONARY`, `REGIME_MIX_FIXED` | `RegimeMixStressRunner` | the mix's position |

  The pyramid levels share these streams (common random numbers across levels, as the factory does
  across a strategy's methods).
- Per-strategy regime-mix stage: domain `kRegimeMixDomain`, the strategy's pattern hash, the runner
  (stationary or fixed blocks), the mix's position. The master seed comes from the pipeline's
  `TradingBootstrapFactory` (`masterSeed()`).

How each component takes its stream:
- `BCaBootStrap` sites take a `CRNEngineProvider` (one engine per replicate); the regime-mix runner
  now requires a key.
- `MetaSelectionBootstrap` (sequential) and `MetaLosingStreakBootstrapBound` (draws one seed per
  replicate from its generator, in order) get one engine made from the key.
- `BoundFutureReturns` and `BoundedDrawdowns::bcaBoundsForDrawdownFractile` take an optional key;
  without one they behave as before (other callers and their tests are unchanged).
- `BoundedDrawdowns`' statistic is itself a Monte-Carlo run, called on the data, on each resample
  and on each jackknife sample, from whichever thread runs it. Seeded, each run's draws come from
  the key's inner stream and a hash of the sample it is given, with one `std::mt19937_64` per
  repetition, so no draw depends on the thread or the order of calls.

Reports. `Bootstrap Seed: 0xbeefbeefc0ffee00 (default)` in the settings block in bootstrap modes
(the configuration summary, the detailed surviving-patterns report and the bootstrap log), and
`Bootstrap Seed: 0xbeefbeefc0ffee00` in the meta-strategy performance report's head.

Effect. The meta-strategy's bounds move once, because the streams are new, by about as much as they
varied between runs before; after that they repeat exactly. On SPY (below) every return bound landed inside the range
of master's two runs or within 0.02 points of it; the drawdown bound landed up to 0.32 points outside
that range, where master's two runs themselves differed by up to 0.68 points. No gate changed. The per-strategy results are
unchanged: their engines were already seeded, and the regime-mix stage is one of the advisory
stages, which `FilteringPipeline` does not run today (`runAdvisoryStages = false`), so its seeding
has no effect on output until those stages are turned on.

Verification (SPY, the 215 Unadjusted permutation survivors of Section 8.17, Bootstrap Analysis
Only, `--profile standard --no-prompts --same-day-exits yes`, no fixed-seed patch):
- Two runs of the patched build: every output file byte-identical (the bootstrap log, the detailed
  and plain surviving-patterns files, the meta-strategy performance file); stdout differs only in
  the run directory, file-name timestamps and elapsed time. Two runs of master differ in the
  meta-strategy section of the bootstrap log and in the meta-strategy performance file.
- One thread against all threads (a scratch build with one worker per `ThreadPoolExecutor`): the
  same files, apart from the profile's path; 10:19 against 2:32.
- Master against patched: the same 17 strategies pass at least one of the 10 robustness rounds,
  with the same pass rates, and the same 13 are accepted; the per-strategy part of the bootstrap log
  is identical apart from the seed line. The meta-strategy's bounds, per pyramid level (annualized,
  %; master's two runs, then patched):

  | Level | GeoMean LB | Mean LB | Selection-aware LB | Drawdown UB | Result |
  |---|---|---|---|---|---|
  | 0 | 11.564, 11.475 → 11.516 | 11.855, 11.733 → 11.752 | 11.2, 11.1 → 11.1 | 5.657, 5.551 → 5.794 | PASS |
  | 1 | 14.394, 14.281 → 14.380 | 14.460, 14.440 → 14.477 | 13.8, 13.6 → 13.6 | 5.637, 5.638 → 5.961 | PASS |
  | 2 | 14.705, 14.637 → 14.675 | 14.898, 14.964 → 14.937 | 14.4, 14.6 → 14.5 | 6.305, 5.630 → 5.971 | PASS |
  | 3 | 14.866, 14.941 → 14.959 | 15.351, 15.243 → 15.231 | 14.7, 14.9 → 14.8 | 5.995, 5.945 → 5.691 | PASS |

  The monthly downside bound (-1.440%), the losing-streak bounds (2, 3, 3, 3 trades) and every gate's
  pass/fail are the same in all three runs.
- Tests: `SeededBoundsTest` (statistics: `BoundedDrawdowns` bar and trade level and
  `BoundFutureReturns` with a key give the same bounds twice and on a single-thread and a pooled
  executor, and other bounds with another key), `BootstrapSeedingTest` (the identity ignores order;
  engines from one key repeat; the seed's text), `RegimeMixStressRunnerTest` (a seeded case; the
  existing cases pass a key), `ValidationProfileTest` (the seed line in bootstrap modes only).

Next step (not built): `--bootstrap-seed N` (default `kDefaultCrnMasterSeed`), a profile key
`bootstrapSeed`, the source shown as for other settings (`(--bootstrap-seed)`, `(profile)`,
`(default)`), and the seed recorded in the reports as above.

### 8.10 palvalidator ignores the exit answers outside the Unadjusted method (fixed in step 9f-1)
The owner currently validates only with the Unadjusted method, which is unaffected. palvalidator
asks for same-day exits and the maximum holding period (long, short), but only the Unadjusted method
uses both answers throughout. **Masters, Romano-Wolf and Benjamini-Hochberg** build their permutation
test strategies with `defaultStrategyOptions` and no same-day exits whatever was answered
(`StrategyDataPreparer::prepare` calls `makePalStrategy` with its defaults; the Benjamini-Hochberg
factory takes no options), and their bootstrap/meta-strategy stage takes the same-day answer but
always 8 bars. In **Bootstrap-only mode** the survivors loaded from file (`OutputUtils.cpp`,
both sides) always use `defaultStrategyOptions`, 8 bars; the detailed surviving-patterns report
clones the survivors and inherits whatever they were built with (Section 9.2). Also: in "Permutation Testing Only" mode the questions are not asked
(no same-day exits, 8/8). **Fixed in step 9f-1** (Section 9.2): every method, the Bootstrap-only
loader and the meta-strategy use the answers, which are asked in every pipeline mode; settings mode
(9f-3) takes them from the settings file's `"exits"` section.

### 8.11 The generated EasyLanguage code does not reproduce validated statistics (low priority)
The owner currently generates only WealthLab 8 code, which trades as the backtester does (no
same-day exits; `idx − EntryBar ≥ N` exits at the next open, the backtester's bar). The
EasyLanguage template (`EasyLanguageFromTemplateCodeGen.cpp`, `el_template.txt`) differs:
- the holding-period exit is one bar early (`myBarsSinceEntry ≥ MaxHoldPeriod − 1`, so its M is the
  backtester's M − 1), and `MaxHoldPeriod` is hard-coded to 10 (`MinHoldPeriod` 4);
- an extra exit: after the minimum hold, a VChart overbought/oversold reading (`oscVChartHigh ≥ 10`,
  `oscVChartLow ≤ −10`) exits at the next open;
- pyramiding by default (`MaxPyramids` 5) and reversal on an opposite signal (`Reverse_Option` 2);
- (an optional entry-bar-only stop, `TurnOnEntryBarStop`, off by default, at a different level).

### 8.12 One source for the execution-tick rules (done)
Before this change, `ExitPriceRounding` (libs/palsearch) repeated about 15 lines of
`StrategyBroker::computeExecutionTick` / `roundToExecutionTick` (libs/backtesting): start from the base
tick; for equities, apply the fractional-tick policy, then the sub-penny policy; use the attributes'
half-tick if the tick is unchanged, otherwise tick / 2; round with `num::Round2Tick`. It also named
the broker's policy choices itself (`NysePre2001Fractions`, `Rule612SubPenny`, split-adjusted =
true). A change to `BacktesterStrategy<Decimal>::Broker` would therefore have made the search stop
matching the backtester. Only `BacktesterAgreementTest` and the test-10 grid would have caught it, and
only for the symbols and dates they cover.

Decided (owner):
- One header-only function in `PriceTickPolicies.h` combines the tick policies (policies as template
  parameters; attributes, order date and reference price in; tick and half-tick out).
- `StrategyBroker::computeExecutionTick` calls it, with no change in behavior.
- `BacktesterStrategy` exposes its policy choices. `ExitPriceRounding` uses those exposed choices and
  no longer names the policies itself.
- `SecurityAttributesAwareRounding` (`RoundingPolicies.h`, data-file rounding) is left alone. Its
  differences are deliberate: the 1% split-adjusted fallback, and always tick / 2. (Since Section
  5.11 no program rounds data files; the policy remains in the library.)
- Before committing: the backtester unit tests, `BacktesterAgreementTest` and the full test-10 grid
  must all pass unchanged.

Done:
- `PriceTickPolicies.h` has `computeExecutionTick<Decimal, FractionPolicy, SubPennyPolicy,
  PricesAreSplitAdjusted>(attrs, orderDate, refPrice)`, returning `ExecutionTick<Decimal>` (`tick`,
  `tickDiv2`). `ExecutionTickRules<FractionPolicy, SubPennyPolicy, PricesAreSplitAdjusted>` bundles
  the three choices.
- `StrategyBroker` exposes its choices as `TickRules`. Its `TickPair` is now `ExecutionTick<Decimal>`,
  and `computeExecutionTick` calls the shared function.
- `BacktesterStrategy` exposes its broker's choices as `BrokerTickRules`. The `Broker` type itself is
  unchanged: it is not re-declared through alias templates, which GCC can treat as different
  templates.
- `ExitPriceRounding::executionTick` returns the tick and half-tick from
  `BacktesterStrategy<Num>::BrokerTickRules`; `round` takes that pair. Its own copy of the half-tick
  rule is gone.
- Pure refactor: the backtester unit tests, `BacktesterAgreementTest`, the full test-10 grid and all
  other unit tests pass unchanged.

### 8.13 Permutation-test policy selection (done)
palvalidator's prompt for the permutation-test policy (the Monte Carlo statistic) was hard to use
correctly. The owner's policy is `RegularizedLogProfitFactorPolicy` (formerly
`BootStrappedLogProfitFactorPolicy`), the file's `"default"`. Before
this change:
- Enter selected menu item 1, `AllHighResLogPFPolicy`. The prompt's default was hard-coded to 1, and
  the file's `"default"` was used only with `interactive_mode` false.
- The menu showed display names only. The numbers come from the enabled list sorted by class name
  (`sort_by` is not parsed), so enabling a policy renumbers the others.
- The default was written in several places: the file, `createDefault()`, two strings in
  `main.cpp` (the bootstrap-only default and a fallback for an unusable configured default) and the
  hard-coded "Recommended" hint.

Decided and done (owner):
- **A. Enter selects the configured default.** The prompt reads `Select a policy by number or class
  name (default: 1 = Regularized Log Profit Factor [RegularizedLogProfitFactorPolicy])`, and the
  menu marks it `(default)`. The default must be given, registered and offered (enabled). Otherwise
  palvalidator stops with an error before any prompt; there is no silent fallback. The
  recommendation line shows the configured default.
- **B. Class names shown and accepted.** Each menu line reads `Display Name [ClassName]`. The prompt
  accepts a menu number, a class name, or a unique case-insensitive prefix of one. An invalid or
  ambiguous entry is explained and asked again. The menu order is unchanged. The menu numbers set
  their own alignment and fill: earlier output left `std::cout` with a '0' fill, so the menu read
  `001.`, `002.`.
- **C. `--permutation-policy NAME`.** It skips the prompt. It takes an exact class name, which must be
  enabled in the policy file; a registered but disabled or unknown name is an error. The run summary
  reads `Computation Policy: <display> [<class>] (<source>)`, where the source is
  `--permutation-policy`, `prompt`, `prompt, the configured default` or `configured default`.
- **D. One source for the default.** The policy file's `"default"`, or `createDefault()` when no
  file is found, is used for Enter, for `interactive_mode` false and for the bootstrap-only mode.
  `main.cpp` no longer names a policy.
- **E. Display text only.** Two classes named `BootStrapped…` do not bootstrap; they compute their
  statistic once per permutation. Their display names, descriptions, tags and requirements now say
  what they do:
  - `BootStrappedLogProfitFactorPolicy`: "Regularized Log Profit Factor". It computes the log
    profit factor of the bar-by-bar returns with ruin clipping, a denominator floor and a weak prior
    (strength 0.01), and needs 9 trades and 10 bars.
  - `BootStrappedSharpeRatioPolicy`: "Sharpe Ratio of Log Returns". Its previous description, a
    bootstrapped composite with bars in market, was wrong.

  `BootStrappedProfitFactorPolicy`, `BootStrappedProfitabilityPFPolicy` and
  `BootStrappedLogProfitabilityPFPolicy` do bootstrap, and keep their text.

**Done: the two classes renamed.** `BootStrappedLogProfitFactorPolicy` is now
`RegularizedLogProfitFactorPolicy`, and `BootStrappedSharpeRatioPolicy` is now
`LogReturnSharpeRatioPolicy`: in the classes, `permutation_test_policies.json`, `createDefault()`, the
registry, the `PolicyFactory` wrapper specializations, the help text and the tests. Behaviour is
unchanged.
- **Old names accepted, with a warning, until the end of step 11** (`PolicyRenames.h`), as was
  planned for `policies.json` (Section 9.3): in the policy file (`"enabled"`, `"default"`,
  `"groups"`; one warning per old name, after the line naming the file), in
  `--permutation-policy` and, typed exactly, at the prompt. The warning says when the old name stops
  being accepted. The registry holds only the new names. At the end of step 11, `PolicyRenames.h`
  and its uses are removed.
- **The menu follows the enabled list (owner).** It lists the enabled, registered policies in the
  order of the file's `"enabled"` list (or `createDefault()`'s), no longer sorted by class name, so
  a rename or a newly registered policy never renumbers it. `RegularizedLogProfitFactorPolicy` is
  first in both lists, so the default is number 1. New policies go at the end of the list.

### 8.14 `BootStrappedLogProfitabilityPFPolicy` is disabled until it is redesigned (pending)
The policy is registered, but it is no longer in the enabled list of `permutation_test_policies.json`
or of `createDefault()`. It is not on the menu, and `--permutation-policy` rejects it as registered but
not enabled. The menu now has 9 policies. The default was still number 2 (it is number 1 since the
menu follows the enabled list, Section 8.13); the policies after `BootStrappedLogProfitFactorPolicy`
moved up one. Its code, registry entry and `PolicyFactory`
wrappers are unchanged; it is removed from the unused `groups` too.

Already fixed: its target and stop were used as fractions but are in percent, so a stop of 1% or more
took the log of 0 or of a negative number. Now both are divided by 100 first. On IEF (fixed seed, one
thread, 200 permutations) its permutation survivors went from 21 to 13.

Two problems remain:
- **The target log profit factor is in the wrong units.** `getTargetLogProfitFactor()` is
  `ln 2 = 0.693`; its comment says 0 is breakeven and 0.693 is a PF of 2. The `lpf` it is compared with,
  from `StatUtils::getBootStrappedLogProfitability`, is a ratio: summed log wins over the absolute
  summed log losses. Like an ordinary profit factor, its breakeven is 1. So the target behaves as a PF
  of about 0.69, below breakeven. Both uses are affected:
  - `lpfPerformanceRatio = lpf / 0.693`, clamped at 1.5, reaches the clamp at a ratio of about 1.04.
    A PF-2 strategy gives about 2.9, always clamped.
  - The expected log profitability `100 * targetLogPF / (targetLogPF + expectedLRWL)` mixes the ratio
    scale with a log payoff ratio.
- **It admits patterns that the bootstrap stage cannot test.** Its minimum is 3 closed trades
  (`getMinStrategyTrades()`); trade-level bootstrapping needs 9 (`FilteringPipeline`). On IEF, every
  one of its 13 survivors had 3 to 6 trades. The bootstrap stage filtered them all for
  "Insufficient trades for trade-level bootstrapping", so the meta-strategy stage never ran.

Fixing the target changes the policy's results again. A redesign decides:
- the target's scale (for example a ratio target of 2.0, or a true log PF);
- the clamp;
- the expected-profitability formula;
- a trade minimum consistent with the bootstrap stage.

To re-enable it after the redesign:
- add it back to both enabled lists;
- update `PolicyConfigurationSyncTest` (it now requires the policy to be absent) and the
  `PolicySelectorTest` menu.

### 8.15 The meta-strategy's required return and participation (decided: no change)
The meta-strategy stage passes a level only if its annualized lower bound clears the required return,
`max(cost-based hurdle, risk-free rate + risk premium)`; with the defaults, 3% + 5% = 8%. The question
was whether the hurdle should allow for a strategy that is invested only part of the time.

On IEF (Unadjusted, `BootStrappedLogProfitFactorPolicy`), the meta-strategy was invested about 10% of
the time, at about 10 trades a year. Its annualized lower bound was 2.77% (level 0) and 3.33% (levels
1 to 3), so every level failed the 8% hurdle.

Decided (owner): keep the current behavior. The 8% minimum applies to the strategy's total annualized
return on its capital, whatever its participation: a system that returns less than 8% a year is not
worth the risk. The IEF result stands as a correct failure.

Revisit only if several systems ever share one pool of capital. Then a system's capital is committed
only while it is invested, and the hurdle could apply to the pool's return or allow for participation.

### 8.16 Pooling out-of-sample evidence across related markets (decided: staged plan; stage 1 measured)
For a market with few regimes in its history (for example, Treasury ETFs with one long rate cycle),
one market's out-of-sample period gives little independent evidence. Related markets that trade the
same factor (IEF, IEI, TLH, TLT, GOVT, SHY: Treasuries of different maturities) could be tested
together: a pattern validated on one is tested out of sample on the others, or the evidence is pooled
across them. The markets are strongly correlated, so pooled evidence is not independent, and every
pooled test must allow for that.

**Goal (owner).** More independent out-of-sample trades for the permutation test and the bootstrap
than one market gives.

**Decisions (owner):**
1. **Each market's own target and stop.** A pattern tested on another market uses that market's own
   palsetup target and stop (volatility scaling), with its price comparisons unchanged. The
   substitution is explicit: an option names the source market, so an IR file exported for a
   different market is still an error without it. Target and stop are part of the pattern hash, and
   so the bootstrap seeds, so the substituted pattern hashes differently from its source. Reports
   must therefore show the source pattern next to the substituted one.
2. **Pooled tests allow for correlation:**
   - the bootstrap resamples whole dates (cluster resampling: all markets' trades on a date stay
     together), with a matching delete-cluster jackknife for the BCa acceleration;
   - the permutation test shuffles all markets in step: one shared day order, applied to every
     market on aligned dates;
   - trade-count minimums (the 9-trade minimum, the n ≥ 20 rule of Section 8.19) count distinct
     dates, not trades.
3. **One split for the family.** Every market uses the source market's split dates, and the reserve
   is untouched in all of them.
4. **Staged plan.** Each stage decides whether the next is worth building:
   1. measure signal and outcome overlap across the markets;
   2. cross-market replication: validate the source market's survivors on each other market with
      substituted targets and stops, with palvalidator otherwise unchanged;
   3. pooled bootstrap;
   4. pooled permutation test.

**Distributions: unadjusted prices (decided, owner).** The data files are not adjusted for
distributions. On each ex-dividend day the price drops by about one month's coupon, and the six
Treasury ETFs go ex on the same day (the first trading day of the month). The drop is not a tradable
edge: a short pays the distribution, and a long receives it. It can still make patterns look
profitable on ex-dates, and it can create apparent cross-market agreement, because every market moves
the same way that day. In the scratch measurement, the first trading day of the month underperformed
the other days by about one month's coupon in every market, tracking the level of yields: near zero
in 2021–2022, and about −0.3% in 2025 for IEF and SHY (3.5 daily standard deviations for SHY).

Decided:
- **Keep unadjusted prices.**
- **Total-return-adjusted data is rejected.** Each new distribution rescales the whole history, so
  re-exports of the same file change. Adjusted prices are also off the tick grid (Section 5.11).
- **Where it matters.** The effect matters for high-yield, low-volatility funds such as Treasury ETFs,
  whose monthly drop is about the size of a normal day's move. It is negligible for equity index ETFs
  (SPY: about 0.3% quarterly, against daily moves of about 1%).
- **Possible later change.** Crediting distributions in the backtester and in the search simulation.
  It would have to keep test 10's exact agreement, and it needs ex-dates and amounts.
- **Until then:**
  - the ex-date split (trades spanning the first trading day of a month against the rest) is a
    diagnostic in cross-market reports;
  - bond short patterns whose edge depends on trades that span an ex-date are treated with
    suspicion.

**Data quality.** Before measuring, every bar of the six files up to the out-of-sample end was
screened for bad prints: a high or low more than 3 times the 20-day average true range beyond both
the previous and the next close.
- **Out-of-sample:** one bad bar, GOVT 2024-12-31, a 2.25% rise reversed the next day while IEF and
  TLH fell. The owner corrected it from 5-minute data (22.51, 22.52, 22.45, 22.463). The next bar,
  2025-01-02, was checked the same way and is correct. Every other out-of-sample flag, at 2 times as
  well as 3 times, fell on a date when all six markets moved together (2023-03-13 to 03-15,
  2023-05-01, 2025-04-04), so they are real moves.
- **Corrected earlier by the owner and now clean:** GOVT 2018-02-05 and 2019-05-01, IEI 2020-04-27,
  TLH 2023-09-05.
- **In-sample, still to correct (they do not affect the out-of-sample measurement):** IEI 2010-05-06
  (high 168.96 with closes near 112), TLH 2015-08-24 (high 156.80 with closes near 137), GOVT
  2013-09-05 (open and high 25.19 with closes near 24.0), SHY 2012-01-06 and 2014-10-13, IEI
  2007-12-03, IEI and TLH 2008-06-02, and smaller ones (3 to 5 times the average true range) in GOVT
  2012-05-25 and 2015 (04-02, 04-06, 04-29, 05-29).
- Flags on dates shared by most markets (2013-06-19, 2014-10-15, 2020-03-09, 2021-02-25) are real
  moves.

GOVT is not in SecurityAttributes, so it uses the default 0.01 tick; that is fine for this purpose.
The backtester's broker looks up the tick by symbol and throws for GOVT
(`No SecurityAttributes for symbol: GOVT`), so palvalidator could not backtest GOVT. GOVT is being
added to SecurityAttributes as an ETF like IEF (branch `backtesting/add-govt-attributes`). The stage
1 measurement ran GOVT's bars under IEF's attributes (an ETF with a 0.01 tick).

**Stage 1 results (IEF source, December 2026).**
- **Setup.**
  - The source was the IEF search `IEF_Search_Dec_08_2026_1638`, `Risk_Reward_1_1`, with its two
    Unadjusted validations: same-day exits no (65 permutation survivors, 2 final survivors) and yes
    (67 and 1). Both used a maximum hold of 8 bars on each side.
  - The out-of-sample period was 2023-01-03 to 2026-05-29: 854 bars, on the same dates in all six
    markets.
  - Every permutation survivor was backtested on every market, unchanged except for that market's
    own palsetup target and stop (the 1.0 multiple, IEF's split dates), with the exit rules of its
    validation. The backtester was the production one, as palvalidator's backtesting stage runs it:
    one pattern on a one-security portfolio.
  - The IEF trades reproduce the validation reports exactly (trades, wins and bars of all three
    final survivors).

  | Market | Long target / stop (%) | Short target / stop (%) |
  |---|---|---|
  | IEF | 0.4554 / 0.5500 | 0.5098 / 0.4937 |
  | IEI | 0.2538 / 0.3029 | 0.2715 / 0.2894 |
  | TLH | 0.6580 / 0.7882 | 0.7239 / 0.7192 |
  | TLT | 0.9327 / 1.1447 | 1.0652 / 1.0213 |
  | GOVT | 0.2791 / 0.3419 | 0.3026 / 0.3192 |
  | SHY | 0.0951 / 0.1065 | 0.0946 / 0.1069 |

- **Per market** (same-day exits no; the other validation is within a few hundredths). Medians
  across the 65 patterns:

  | Market | Trades | Signal dates shared with IEF | Same outcome on shared dates | Win rate | PF |
  |---|---|---|---|---|---|
  | IEF | 10 | | | 0.70 | 2.37 |
  | IEI | 7 | 0.60 | 1.00 | 0.62 | 1.47 |
  | TLH | 7 | 0.60 | 1.00 | 0.60 | 1.45 |
  | TLT | 6 | 0.50 | 1.00 | 0.60 | 1.22 |
  | GOVT | 7 | 0.86 | 1.00 | 0.60 | 1.30 |
  | SHY | 5 | 0.29 | 1.00 | 0.60 | 1.36 |

  Over all trades, the outcome on a date shared with IEF was the same 85–93% of the time, depending
  on the market. The patterns replicate on the other markets, but more weakly (PF 1.3–1.6 over all
  trades, against IEF's 2.2).
- **Pooled evidence.** A pattern's trades on all six markets fall on about twice as many distinct
  signal dates as it has IEF trades. The median is 41 pooled trades on 20 distinct dates, against
  10 IEF trades. Without SHY, it is 37 trades on 18 dates (1.75 times IEF's trades). About two
  trades share each date, and their outcomes mostly agree. So the gain in independent dates is
  about 2 times, not 6 times, and the cluster resampling of decision 2 is needed.
- **Final survivors** (all six markets):
  - Index 35 long: IEF 12 trades, PF 10.7. Pooled, 51 trades on 23 dates. The outcome on a shared
    date agreed every time (22 of 22). PF ranges from 0.96 (SHY) to 5.6 (GOVT).
  - Index 44 short: IEF 12 trades, PF 7.1. Pooled, 41 trades on 23 dates. It fails on TLH (PF
    0.67) and SHY (0 of 3 wins).
- **Ex-dividend split.** About 10% of trades span an ex-date (first trading day of the month).
  Across all permutation survivors:
  - long trades that span one do much worse: PF 0.19 on IEI, 0.27 on GOVT, 0 wins in 9 on SHY,
    and 1.48 on IEF against 2.23 for the rest;
  - short trades that span one do better: PF 2.67 on IEF, and 18 on SHY.

  This is the unadjusted distribution drop: a long loses it and a short gains it, though neither
  happens in a real account. The figures without the spanning trades are close to the figures for
  all trades, so the overlap results above do not depend on them. This led to the distribution
  decision above.

**Survey for stages 2–4 (read from code).**
- **Backtester.** A Portfolio can hold several securities, and the backtester runs them on one
  timeline. But PalStrategy takes its target and stop from the pattern, so one strategy cannot
  have per-market values. Also, PalMetaStrategy builds its filter from the first security only, and
  no test runs a PAL strategy on several securities. So each market is backtested on its own, with
  its own clone of the pattern (`PriceActionLabPattern::clone(profitTarget, stopLoss)` already
  exists), and the trades are merged. Positions carry their symbol and dates.
- **Substitution.** Settings mode checks that every pattern's target and stop equal the settings
  file's (`checkPatternTargetsAndStops`, SettingsMode.cpp). That check is the "mismatched export"
  error of decision 1. The substitution option has to apply after it, naming the source market.
  Nothing compares the IR's `File:` name with the data.
- **Identity and seeds.** `PalStrategy::deterministicHashCode()` is the pattern hash. The bootstrap
  CRN key is built from it (`makeCRNKey`), and so are the Masters and Romano-Wolf maps. A
  substituted pattern hashes differently. If two markets ever share a target and stop, they would
  also share a key, so pooled code should add the market (or the market set) to the key.
- **Bootstrap (stage 3).** The resampler is a template parameter, and every engine passes it one
  flat vector of `SampleType`. Trade level is `IIDResampler<Trade<Decimal>>`, and BCa takes its
  jackknife from the resampler. So a `DateCluster` element (one date's trades from every market),
  resampled with the existing `IIDResampler`, gives cluster resampling. Its existing delete-one
  jackknife is then the delete-one-date jackknife. Every n-based gate counts elements, so it would
  count dates without change: `kBcaMinSampleSize`, `kPercentileTMinSampleSize`,
  `kMOutOfNMinTradeSampleSize`, m-out-of-n's subsample size, and Percentile-T's outer size.
  - Needed: a statistic overload over `DateCluster`, and `makeBCa` overloads for it in
    `TradingBootstrapFactory` (the other engines are already generic over `SampleType`).
  - Also needed: a strategy id for the pooled CRN key, and a pooled entry point outside the
    one-market `StrategyAnalysisContext`.
  - The 9-trade minimum (`FilteringPipeline.cpp`) counts `tradeLevelReturns.size()` and would have
    to count distinct dates.
  - `Trade<Decimal>` carries no dates today. `ClosedPositionHistory::getTradeLevelReturns` drops
    them.
- **Permutation test (stage 4).**
  - Today's per-permutation RNG is a thread-local PCG32 seeded from entropy
    (`PermutationTestComputationPolicy.h`, `RandomMersenne::withStream`). The permutation index is
    ignored, and there is no CRN key, so runs are not reproducible (Section 8.9).
  - The shuffle itself depends only on the bar count and the engine state, never on prices (N0,
    N1; Lemire bounded draws). So one keyed engine per permutation, copied to every market, would
    give the same day order on aligned dates. N2's block size comes from each market's data and
    would have to be shared.
  - `MonteCarloPermuteMarketChanges` rejects a strategy with more than one security, so an in-step
    test needs a new driver: one `SyntheticCache` per market and one shared permutation.
  - `RegularizedLogProfitFactorPolicy` computes a regularized log profit factor from the bar-level
    returns of all trades (`getAllHighResReturns`). The formula does not depend on the security, so
    pooled bars just make it the log PF of the pooled bar returns, weighted by each market's bars in
    the market. Its 9-trade minimum would apply to the pooled count, so it would need to count
    distinct dates.
- **Where an orchestrator sits.** Above `runValidationWorker` (palvalidator `main.cpp`), as a
  market-family driver. It would:
  - load one configuration per market (the source IR and each market's data and palsetup values);
  - clone the patterns with substituted targets and stops;
  - check that the dates align;
  - run the existing per-market pipeline unchanged for stage 2;
  - pool trades and statistics for stages 3–4.

  The backtester, the strategies, the validation methods and the filtering stages can be wrapped
  unchanged for stage 2. Core changes start at stage 3, in the bootstrap factory and the trade
  type, and at stage 4, with a multi-market permutation driver and keyed seeding. No existing class
  handles several markets. palholdinganalysis's `MetastrategyComposer` joins dated returns and
  could be reused for date alignment.

### 8.17 The Unadjusted method's synthetic null model (done)
The permutation test's synthetic series are built from ratios (`SyntheticTimeSeries.h`). Each
bar is split into a gap (open / previous close) and a day shape (high, low and close / open, always
kept together). The first bar is fixed, and only the order changes, so every synthetic series has
the source's total change (drift). The null model says how the factors are shuffled:
- `N1_MaxDestruction`: gaps and day shapes are shuffled independently (Masters' method);
- `N0_PairedDay`: whole days are shuffled, each gap staying with its day's shape;
- `N2_BlockDays`: blocks of whole days are shuffled, keeping local volatility regimes.

Masters, Romano-Wolf and Benjamini-Hochberg always used N1. The Unadjusted method was hard-wired to
N0 (`PolicyFactory.cpp`). A comment in `PermutationTestComputationPolicy.h` said N0 was the default;
the default there is N1.

Decided and done (owner):
- The Unadjusted method's model is a setting, `--null-model N1|N0|N2` (or the full name), default
  **N1**, as the other methods use. N0 and N2 are for robustness checks. Giving it with another
  method, or in bootstrap-only mode, is an error.
- The configuration summary and the detailed surviving-patterns report show `Synthetic Null Model:`;
  for the other methods it reads N1, "fixed for this method".
- With N0 or N2 the output folder and the file names in it end in `_N0` or `_N2`
  (`Unadjusted_SameDayExit_True_N0/SPY_Unadjusted_SameDayExit_True_N0_...`), so robustness runs
  never mix with N1 runs. N1, the default, keeps the existing names.
- The names and parsing are in `libs/timeseries/SyntheticNullModel.h`, where the enum now lives.
- The misleading comment is corrected.

SPY (22,228 patterns, Unadjusted, `RegularizedLogProfitFactorPolicy`, 10,000 permutations, same-day
exits, 8/8 bars; fixed seed, one thread), N0 vs N1:

| | N0 (before) | N1 (after) |
|---|---|---|
| Permutation survivors (long / short) | 201 (155 / 46) | 215 (166 / 49) |
| Final survivors (long / short) | 13 (13 / 0) | 13 (13 / 0) |

- 194 permutation survivors are common. The 21 found only with N1 have p-values 0.027 to 0.050
  under N1; the 7 found only with N0 have 0.035 to 0.050 under N0. All are near the threshold.
- For comparison, two N0 runs with different random numbers differ by 3 and 5 patterns (201 vs
  203). N1 passes about 7% more patterns, all near the threshold.
- The final survivors are the same 13 patterns, and the meta-strategy's report is identical.

### 8.18 The BCa jackknife: Decimal precision and the leftover block (done)
A review of `BiasCorrectedBootstrap.h` found it a faithful BCa (Efron 1987; Efron & Tibshirani 1993,
ch. 14) and raised two minor points about the jackknife that estimates the acceleration â.

**Precision (measured; no change).** The statistics return `Decimal` (8 decimal places), so the
jackknife values are rounded to 1e-8 before â is computed. The measurement compared â from these
values with â from the same statistic computed in double, for the mean and `GeoMeanStat`, with the
leave-one-out jackknife and the block jackknife (L = n^(1/3)). Both â's were turned into 95% bounds
from the same 15,000 bootstrap replicates, so any difference in the bounds comes from â alone.

| Series | Returns | Largest relative change in â | Effect on the 95% bounds |
|---|---|---|---|
| SPY daily, 2021-01-04 to 2025-12-05 | 1,237 | 0.5% | identical to 8 decimals |
| `SSO_Hourly.txt` | 248 | 0.1% | identical |
| `SSO_RAD_Hourly.txt` | 15,819 | 10.5% (GeoMean, leave-one-out), at most 2.6% otherwise | identical, except one lower bound that moved by one replicate (0.0000583) |

The rounding bites hardest on long series: in `SSO_RAD_Hourly`, the 15,819 leave-one-out values take
only 198 distinct values. Even there, the 10.5% is of an â of about −0.0001, which moves no bound.
Not material: the jackknife values stay in `Decimal`.

**The leftover block (changed).** The delete-block jackknife (Künsch 1989) in
`StationaryBlockResampler` and `StationaryMaskValueResamplerAdapter` deleted ⌊n/L⌋ non-overlapping
blocks, so when L did not divide n, the last n mod L observations were never deleted and had no
influence on â. Both resamplers now delete them as a final, shorter block: ⌈n/L⌉ jackknife values,
and every observation is deleted exactly once. When L divides n, nothing changes.

Effect:
- **palvalidator (SPY, bootstrap-only on the 215 Unadjusted permutation survivors, same seed):**
  - The same 17 strategies pass the bootstrap stage, with the same pass rates, and the same 13 are
    accepted.
  - 152 of 209 per-strategy block bounds changed. The change in the annualized lower bound was 0.015
    points at the median, 0.042 at the 90th percentile and 0.169 at most. Three bounds near zero
    changed sign; no pass decision changed.
  - The meta-strategy's performance report is unchanged. Its bar-level block bounds moved slightly,
    but the report uses the trade-level IID bound.
- **palsetup and `palsearch --setup`:** the profit-target and stop widths come from a block BCa
  (`BootStrapIndicators.h`), so they move slightly for a market whose in-sample length is not a
  multiple of the block length. For QQQ, the stop moved from 2.17048 to 2.17021, the target from
  1.72498 to 1.72490, and the thresholds by about 0.003 points. The QQQ golden files were
  regenerated; the other three golden cases are unchanged. **Setups made before this change differ
  slightly from new ones** made from the same data.

### 8.19 AutoCI on small trade samples and one-sided runs (done)
A review of `MOutOfNPercentileBootstrap.h` and of how AutoCI chooses among interval methods led to three
changes, measured on two SPY validations (bootstrap-only, 10 rounds; a strategy is accepted when it
passes all 10):
- **SPY 2021–2025:** the 215 Unadjusted permutation survivors of the 2021-01-04 to 2025-12-05
  out-of-sample period.
- **SPY 2017–2026:** the owner's run `SPY_Search_Dec_06_2026_2334`, with out-of-sample period
  2017-02-14 to 2026-05-01 (`Risk_Reward_1_1`, same-day exits off).

Every production AutoCI run is one-sided lower. At trade level only m-out-of-n, Percentile-T and BCa
compete, and Percentile-T is gated out below 20 trades. Almost every trade-level tournament is below
20 trades (all on SPY 2021–2025; all but 3 of 558 strategies on SPY 2017–2026), so in practice they
were m-out-of-n against BCa.

**1. One-sided runs are scored on two-sided intervals (changed).** The tournament's center-shift,
length and ordering measures are designed for two-sided intervals. In a one-sided run every candidate
carried a stand-in upper bound: the largest replicate (Percentile, m-out-of-n), 2θ̂ minus the smallest
(Basic), θ̂ + 10⁶·SE (Normal), or the α/1000 quantile (BCa). Those measures then compared artefacts of
the stand-ins: BCa's center shift was fixed at 0, m-out-of-n's was driven by its single largest
replicate, and the length penalty rewarded a higher lower bound once an interval was over its band.
`StrategyAutoBootstrap::run()` now builds every candidate as a two-sided interval at the configured
level and selects on those. It then runs the winning method again for the one-sided interval and
reports that bound. The random streams are not keyed by interval type, so the reported bound comes from
the same replicates. An m-out-of-n winner with excessive bias gets the usual haircut on the reported
bound.

**2. m-out-of-n is excluded below 20 trades (changed).** `kMOutOfNMinTradeSampleSize` is defined as
Percentile-T's threshold of 20. Below it BCa alone decides, at trade level only. There is no fallback:
when BCa fails its gates the strategy fails the bootstrap stage, and the failure reason names the check,
for example `no reliable interval: BCa |skew| 3.59 > 3, n = 9`.

The reasons:
- The rescaled interval uses the percentile form, θ̂ + c·q, where the m-out-of-n theory justifies the
  pivot form, θ̂ − c·q reflected (c = √(m/n)). For a right-skewed statistic the percentile form's lower
  bound is the higher one.
- Subsampling inflates skewness. The m-out-of-n replicates' skewness was a median 1.25 times the full
  bootstrap's (quartiles 1.08–1.54), against √(n/m) ≈ 1.2 predicted. The rescaling keeps that skewness.
- The asymptotics behind both forms (m → ∞, m/n → 0, a √n rate) don't hold at 9 trades with a fixed
  ratio of 0.75.
- In practice m-out-of-n supplied the bound wherever it beat BCa's by a wide margin. The four strategies
  the exclusion rejects on SPY 2017–2026 (one-sided lower bounds over 10 rounds):

| Strategy | Trades | GeoMean, BCa | GeoMean, m-out-of-n | log PF, BCa | log PF, m-out-of-n |
|---|---|---|---|---|---|
| PalLongStrategy_SPY_149_20150710 | 9 | +0.0001..+0.0002 | +0.0005 | −0.195..−0.165 | +0.254..+0.256 |
| PalLongStrategy_SPY_37_20160908 | 9 | −0.0003..+0.0003 | +0.0007 | −0.115..−0.097 | +0.316..+0.321 |
| PalLongStrategy_SPY_143_20151209 | 11 | +0.0006..+0.0007 | +0.0011 | −0.010..+0.009 | +0.381..+0.386 |
| PalLongStrategy_SPY_68_20160629 | 10 | +0.0001..+0.0008 | +0.0015 | −0.015..+0.082 | +0.448..+0.456 |

**3. The adaptive ratio policy's refinement runs (fixed).** `IAdaptiveRatioPolicy::
computeRatioWithRefinement` was a non-virtual template, so an installed `TailVolatilityAdaptivePolicy`
called through the interface fell back to its prior ratio. It is now virtual. Only the L-sensitivity
and robustness stages use it (through `conservative_smallN_lower_bound`), and they are advisory and
off by default. With them switched on for SPY 2021–2025, the refinement changed m in all 32 L-grid
evaluations (up in 24); advisory L-sensitivity failures went from 3 to 4 and robustness failures
from 9 to 8. Decisions are unchanged.

**Effect.**

| | SPY 2021–2025 | SPY 2017–2026 |
|---|---|---|
| Accepted before | 13 | 75 |
| Accepted, change 1 alone | 14 (SPY_126 30% → 100%) | 77 (SPY_73_20160711 30% → 100%, SPY_128_20150710 90% → 100%) |
| Accepted, changes 1 and 2 | **9** | **71** |
| Rejected by change 2 | SPY_130, SPY_24, SPY_74 → 0%; SPY_66 → 40% | SPY_149, SPY_37 → 0%; SPY_143 → 40%; SPY_68 → 90% |
| Newly accepted | none | none |

- **SPY 2021–2025:** SPY_24 fails because BCa's bootstrap skew (3.04) is over the gate of 3, which
  leaves no method; the other three fail on BCa's own bounds.
- **SPY 2017–2026:** all four fail on BCa's own bounds. BCa was gated out, always on |skew| > 3 in the
  PF tournament, for four other strategies: Short SPY_21_20150630 (10 of 10 rounds), Short
  SPY_77_20170131 (5), SPY_76_20161215 (2) and Short SPY_56_20160830 (1). All four were already
  rejected before the change.
- **Change 1 at 20 trades or more** (SPY 2017–2026, 3 strategies): 7 GeoMean winners changed from
  Percentile-T to BCa, with no decision changes.
- **The meta-strategy** uses its own BCa, not AutoCI, so only its membership changed.
  - **SPY 2017–2026** (71 strategies, 357 closed positions instead of 369): it still passes at every
    pyramid level (table below).
  - **SPY 2021–2025** (9 strategies instead of 13; 74 closed positions instead of 94 at level 0): it
    now **fails at pyramid levels 0–2** and passes only at level 3; before, it passed at all four. Its
    GeoMean lower bound is still above the required 8% at every level (level 0: 11.52% → 8.15%), but
    the multi-split gate's median slice bound falls below it at levels 0–2 (10.59% → 6.22%,
    14.65% → 7.38%, 14.99% → 7.88%; level 3: 14.16% → 8.10%). At level 0 the selection-aware bound
    (7.7%) and the regime-mix stress test fail as well.

SPY 2017–2026, before → after:

| Pyramid level | GeoMean lower bound | Mean lower bound | Selection-aware bound | Drawdown bound |
|---|---|---|---|---|
| 0 | 29.95% → 28.80% | 32.64% → 31.34% | 26.0% → 25.3% | 7.73% → 8.09% |
| 1 | 41.98% → 39.76% | 45.30% → 42.77% | 39.0% → 37.6% | 8.74% → 8.53% |
| 2 | 47.14% → 43.04% | 50.28% → 46.67% | 44.6% → 42.8% | 8.29% → 8.47% |
| 3 | 47.61% → 44.34% | 51.62% → 48.25% | 47.2% → 45.1% | 8.20% → 8.71% |

**Rejected alternatives.**
- **One-sided scoring formulas, (a).** This replaced center shift with the replicates' own bias
  (|median θ* − θ̂|/SE, for every method), dropped length, and scored ordering on lower-tail coverage.
  With length gone both methods scored about 1e-4 and the bias term differed only by Monte Carlo
  noise: 542 tournaments on SPY 2021–2025 flipped from BCa to m-out-of-n by chance, and SPY_10 went
  from 0% to 40%. A dead zone of 0.25 SE on the bias term, (a′), removed the noise and gave the same
  decisions as change 1 (14 accepted). It was not adopted: it needs new scoring formulas and a dead-zone
  constant chosen against noise, while change 1 reuses the tournament as designed, with no new
  constants.
- **The pivot form for m-out-of-n.** It is the form the theory justifies, but at 9 trades the PF
  replicates have skewness 2–3, and reflecting that long upper tail drives the lower bound far down
  (SPY_24: 0.77 → −1.66). On SPY 2021–2025 it accepted 9 with change 1 and 8 with (a′), rejecting
  SPY_106, 24, 4, 66 and 74. It was stricter than BCa alone, which accepts SPY_106 (+0.66) and SPY_4
  (+0.05). Neither form is well founded at these sizes, so m-out-of-n is excluded there instead.
- **A fallback when BCa is gated out.** Below 20 trades it would mean falling back to the method the
  exclusion removes. The strategy fails, with the reason stated.

## 9. Implementation plan

1. **Read the codebase.** `libs/priceactionlab` (parser, AST, description fields), `src/palvalidator`
   (consumption of the AST list), `libs/timeseries` (OHLC loading), `libs/concurrency`,
   `libs/statistics` (first thought to be where the hypothesis count should go; Section 8.8 decided
   it does not). Write down the AST types to target.
2. **Simulator first.** Implement `OutcomeTable` + delay-aware simulator; pass acceptance test 2
   (12,060/12,060) using patterns from the existing parser. This validates data loading and every
   trade rule before any search code exists.
3. **Writer + AstBuilder.** Pass tests 4 and 5.
4. **Catalog loader + signature generator** for one search mode (Close), compared with
   `reference/regen.py` output restricted to that mode.
5. **All four modes, both sides, delay policy, filters.** Pass test 6 (exact match with the reference),
   track test 7.
6. **Parallelism and determinism** (Section 5.9; tests 8, 9).
7. **CLI / palvalidator integration:** emit text export and/or hand the AST list directly to validation.
   The in-sample hypothesis counts (tested, eligible, rankings; per mode and per delay) go to the run
   summary only, as diagnostics; validation's multiple-testing corrections count the strategies tested
   out-of-sample (Section 8.8), so nothing is passed to `libs/statistics`.
8. **Catalog expansion** with all available exports (Section 8.1).
9. **palsetup integration:** compute T/S and the profitability thresholds inside palvalidator with the
   existing `libs/timeseries` code and feed them into the search configuration.
10. **Backtester agreement** (Section 8.6 decision, then test 10).
11. **Candidate-window options** (Section 5.10) and the out-of-sample study (Section 8.7).

### 9.1 Step 9 design addendum (draft for review)

**Structure.** palsetup's computing code (loading (with symbol-aware rounding until Section 5.11), the quantization-aware
clean start, the split, the bootstrapped target/stop, the thresholds, the output files) moves into a
library (`libs/palsetup`, namespace `mkc_palsetup`). The `palsetup` command becomes a thin wrapper
around it and keeps its options and outputs; a golden test checks its files are byte-identical before
and after the move. `palsearch --setup` calls the same library and writes the export,
`<SYM>_config.csv`, `<SYM>_ALL.txt` and the settings file. *(Superseded: this paragraph first planned
a palvalidator self-contained mode running data → setup → search (in memory) → `AstBuilder` →
validation in one process. Step 9f (Section 9.2) instead has palvalidator read the settings file
palsearch writes, and a thin driver runs the two; the in-process search remains a later option.)*

**Target, stop and threshold: one value each, made once.**
- Target and stop are `decimal<8>` values produced once by the library, at the precision palsetup
  prints. Every consumer receives that same value: the search, the export (printed exactly), the AST,
  the settings file. Nothing re-derives them from a double or from text at a different precision.
- The pattern hash covers target and stop through `num::toString` of the value
  (`ProfitTargetInPercentExpression::hashCode`, `StopLossInPercentExpression::hashCode`), so an in-memory
  pattern and its parsed export hash identically. The step 7 test checks every pattern's target, stop,
  their hashes and the whole-pattern hash, and the system's hash keys (12,838 DIA patterns).
- The threshold is computed once, from those values, by one function: palsetup's
  `100·Pf/(Pf + T/S)` in `decimal<8>` (T/S and each step rounded to 8 decimals, half up). This
  reproduces all four fixture values exactly (an earlier note blaming unrounded T/S was wrong). The search takes that value as its minimum win %; `profitabilityThreshold()` (double)
  remains only for comparison with the Python reference.
- Target and stop are used beyond the exit rules and the hash:
  the validation policies (`MonteCarloTestPolicy.h`: expected PAL profitability, log payoff ratio),
  palvalidator's `calculateTheoreticalPALProfitability` and `PatternReporter`, `MetaStrategyAnalyzer`'s
  slippage floor, the code generators, palholdinganalysis and palcodegen. With one value at the source,
  all of them see the same numbers for in-memory and parsed patterns. **Open:** the policies and
  palvalidator compute the threshold as `(Pf/(Pf + R))·100` in `decimal<8>`, which differs from
  palsetup's by up to 4×10⁻⁷ (DIA long 72.04542100 vs 72.04542098). Making them call the shared
  function changes validation output, so it needs the owner's approval.

**Settings file.** Every run (palsetup, palsearch, self-contained palvalidator) writes
`<SYM>_settings.json`: program and git version; data file, format, timeframe, symbol and a content hash;
clean-start bar; the split method and its parameters; the **actual** first and last bar and bar count of
each period (in-sample, out-of-sample, reserved); per side the target, stop and threshold (exact text)
with Pf and the holding period; the bootstrap master seed actually used (`BootStrapIndicators`
reports it); and, for a search, the catalog file and fingerprint and the search settings.

**In-sample split.** Exactly one of:
- a percent split (default, today's behaviour: 60/40/0 of the bars after the clean start). *(As
  built, step 9c/9d: palsetup keeps its interactive percentages, with no `--is-percent` option;
  `palsearch --setup` takes `--split IS,OOS,RES`.)*
- `--is-end YYYYMMDD`: inclusive, snapped to the last bar on or before that date (for intraday, the
  last bar of that day);
- `--is-end YYYYMMDDTHHMMSS` (intraday): snapped to the last bar at or before that time.

Optional `--is-start` (default: the clean start), snapped to the first bar on or after it. The
out-of-sample period runs from the next bar. The reserve is the final held-back slice (as today: in-sample,
then out-of-sample, then reserved): with an optional `--oos-end` date or date-time (inclusive, snapped
the same way) everything after it is the reserve; without it the reserve percentage applies as today.
Errors: a date outside the data (before the clean start or after the last bar), start after end, an
empty period. Warnings only: a period shorter than a configurable minimum (defaults: in-sample 1,000
bars, out-of-sample 250 bars). The dates used are printed and recorded in the settings file.

**Intraday.** The search and validation read the in-memory series with real bar times. Nothing on the
new path reads palsetup's bar-numbered `<SYM>_IS.txt`; that file is still written for PAL itself.

**palvalidator's input stays the config CSV** (symbol, IR path, data path, format, IS start/end, OOS
start/end, timeframe), unchanged. From step 9b `libs/palsetup` writes it from the same split dates it
records in the settings JSON, so the dates are never typed by hand. *(Since approved: step 9f adds a
settings-file mode to palvalidator, Section 9.2; the config CSV mode stays.)*

**Decisions (owner).** `libs/palsetup`; JSON settings file; short periods only warn, with configurable
minimums (1,000 / 250 bars); the reserve as above; threshold unification in validation approved in
principle, as a separate commit after a before/after palvalidator run that lists every output that
changes.

**Commits, each stopping for review:**
- 9a: pure extraction into `libs/palsetup` (namespace `mkc_palsetup`); palsetup's output files
  byte-identical (golden test `palsetup_golden_test`).
- 9b: the settings JSON, and the config CSV written from the same dates. Done: palsetup writes
  `Validation_Files/<SYM>_settings.json` (fields in `libs/palsetup/README.md`); every file it wrote
  before is byte-identical and its stdout unchanged. The data content hash is FNV-1a 64 (no new
  dependency). The threshold is `profitabilityThreshold()`, which the details file now also uses
  (same expression, same text). `BootStrapIndicators.h` gained `...StopAndTargetDetailed()` variants
  returning the block length and seed; the existing functions call them and return the same values.
- 9c: date-based split. Done (options in `libs/palsetup/README.md`). One `SplitPlan` drives the
  split, the setup summary and the settings file. Percent-split output files are byte-identical; the
  only changes are the short-period warning lines in stdout and four added settings fields. Choices
  made: the percent split stays interactive (no `--is-percent`); `--oos-end` requires `--is-end`;
  `--is-start` also works with a percent split; the warnings apply to both methods; empty periods are
  errors in a date split only (a percent split behaves as before); the setup summary prints dates
  without times, as before, also for intraday (the settings file and config CSV have the times).
- 9d: `palsearch` uses the library. Done: `palsearch --setup` (options in `libs/palsearch/README.md`).
  The split request (`SplitSpecification`) now carries the percentages too, so both methods are
  complete without prompts; `prepareSetup()`/`computeTargetsAndStops()` are the non-interactive
  pipeline that palsetup and palsearch both run (palsetup's golden outputs and stdout unchanged).
  The search's minimum win % is the library's `decimal<8>` threshold converted to double. Choices
  made: `--intraday-minutes` is required for intraday data (palsetup's prompt defaults to 90);
  `--target-multiple 0.5|1.0|2.0` selects the `.TRS` variant (default 1.0); the settings file defaults
  to `<SYM>_settings.json` in `Validation_Files`. Follow-up (owner): `--setup` also writes palsetup's
  validation files through the same library writers (`writeValidationOutputs()`, which palsetup now
  calls too) and the export as `<SYM>_IR.txt` in the target multiple's `Risk_Reward_*` directory, so
  one palsearch run replaces palsetup + PAL for palvalidator's file-based workflow; the golden test
  checks those files equal palsetup's byte for byte.
- 9e: threshold unification in validation (with the before/after palvalidator comparison).
  Status: the formula is `mkc_timeseries::palProfitabilityThreshold()` (header-only,
  `libs/timeseries/PalProfitabilityThreshold.h`): 100·Pf/(Pf+T/S) in `decimal<8>`, palsetup's
  order. palsetup's `profitabilityThreshold()`, the eight target/stop sites in
  `MonteCarloTestPolicy.h` and palvalidator's two `calculateTheoreticalPALProfitability()` now call
  it. Validation's old order, (Pf/(Pf+T/S))·100, differed by up to a few 1e-7 (corn long 70.48265300
  vs 70.48265319). The log-space expectation in `MonteCarloTestPolicy.h` (LPF/(LPF+LRWL)) is a
  different quantity and is unchanged.

### 9.2 Step 9f design addendum: palvalidator's settings-file mode (decided)

**Goal.** One file, `<SYM>_settings.json`, decides what palvalidator validates: the data, the
split dates and each side's target and stop. palvalidator reads it instead of asking or re-typing
those values, checks the patterns and data against it, and every validation method, stage and
report uses the same exit rules (this also fixes Section 8.10). The exit rules themselves are asked,
as in the legacy mode (decision 2, reversed). The legacy mode
(config CSV, prompts) stays.

**Scope (decided).** palvalidator reads the files `palsearch --setup` (or palsetup + PAL) already
writes; the search does not run inside palvalidator. After 9f a **thin driver** is planned: one
command that runs `palsearch --setup` and then `palvalidator --settings` on the settings file it
wrote. Running data → setup → search → validation in one process (SURVEY.md §7 decision 3) remains a
later option: it adds nothing to correctness once both programs read one settings file.

#### Command line

```
palvalidator [--version] [--bcastats] <config.csv>                          legacy, unchanged
palvalidator [--version] [--bcastats] --settings <SYM>_settings.json
             [--target-multiple 0.5|1.0|2.0] [--ir FILE]                    settings mode
```

`--settings` and a config CSV are mutually exclusive (an error names both). In settings mode the
config CSV is not read.

#### What comes from where

| Value | Legacy mode | Settings mode |
|---|---|---|
| Symbol, timeframe | config CSV | `data.symbol`, `data.timeFrame` |
| Data file, format | config CSV (`./<SYM>_ALL.txt`, `PAL` or `INTRADAY::TRADESTATION`) | the same `<SYM>_ALL.txt`, located through the new `validationFiles` section (below); format from the timeframe exactly as palsetup writes it into the config CSV |
| In-sample, out-of-sample dates | config CSV | `split.inSample`, `split.outOfSample` (`first`, `last`): the same text the config CSV is written from |
| Pattern file | config CSV `IRPath` | `--ir FILE`, else the IR file of the chosen target multiple from `validationFiles`; error if neither exists |
| Target, stop per side | each pattern's own values | each pattern's own values, **checked** against the settings (below) |
| Pf for the threshold | 2 (built in) | `long/short.profitFactor`, checked to be 2 (below) |
| Same-day exits, max hold long/short | prompts | prompts, exactly as legacy; the file's `exits` section (the search's rules) is shown in the prompt text for reference only |
| Pipeline mode, permutations, p-value, bootstrap samples and type, method, FDR, partitioning, policy, risk parameters | prompts | prompts, unchanged |

The target multiple is `search.targetMultiple` when the file has a search section; otherwise
`--target-multiple` (default 1.0). Given both and different: error.

#### Checks (errors unless stated)

- `settingsVersion` is one palvalidator knows.
- The data file's FNV-1a 64 hash equals the one recorded for it in `validationFiles` (the file
  palvalidator loads is `<SYM>_ALL.txt`, not the original data file, so its own hash is recorded; see
  below). A changed or replaced data file is an error, not a silently different validation.
- The split dates fall inside the loaded series, out-of-sample after in-sample (the legacy checks).
- **Target and stop.** Every long pattern's target and stop equal the settings' long values for the
  target multiple, and every short pattern's the short values, as `decimal<8>` values (a PAL export
  printing `1.08202` equals `1.08202000`). A mismatch lists the count and the first few patterns. This
  catches validating a PAL export made with another multiple or another setup run.
- **Pf.** palvalidator's threshold and the Monte Carlo policies use Pf = 2 throughout
  (`calculateTheoreticalPALProfitability`, `MonteCarloTestPolicy.h`); a settings file with another Pf
  is an error rather than a partial use of it. palsetup always writes 2 today.
- Warning only: the settings' threshold differs from `palProfitabilityThreshold(target, stop, 2)`
  (cannot happen since step 9e; reported if it ever does).

#### Settings-file additions

- **`validationFiles`** (new top-level section, written by `writeValidationOutputs()`, so by palsetup
  and `palsearch --setup` alike): per target multiple, its directory relative to the settings file
  (`Risk_Reward_1_1` …), and in it the config CSV, `<SYM>_ALL.txt` with its FNV-1a 64 hash, and the IR
  file name (written only when palsearch wrote it). palvalidator then does not rebuild palsetup's
  directory and file naming conventions, and paths do not depend on the directory either program was
  run from (today the search section's `irFile` is relative to palsearch's working directory).
- This changes palsetup's settings file (one added section; every other output byte-identical). The
  golden test's settings text is regenerated after review.
- As built (9f-2), after the `short` section:

  ```
  "validationFiles": {
    "targetMultiples": [
      { "multiple": "0.5", "directory": "Risk_Reward_0_5", "configFile": "QQQ_config.csv",
        "dataFile": "QQQ_ALL.txt", "dataContentHashFnv1a64": "0f43364a13307a79" },
      { "multiple": "1.0", "directory": "Risk_Reward_1_1", ..., "irFile": "QQQ_IR.txt" },
      { "multiple": "2.0", "directory": "Risk_Reward_2_1", ... } ] }
  ```

  `directory` is relative to the settings file's directory, '/'-separated (absolute only if no
  relative path exists); `irFile` appears only in the entry whose directory palsearch wrote the
  export to, and an IR file outside the Risk_Reward directories is an error. The three `<SYM>_ALL.txt`
  files are identical, so the three hashes are equal; each is computed from its own file.

#### Exit rules everywhere (Section 8.10)

One `StrategyRunOptions` value (same-day exits, max hold long, max hold short) is built once, from the
settings file or the prompts, and passed to every place a strategy is made:

| Where | Today | Change |
|---|---|---|
| Unadjusted (`PALMonteCarloValidation`) | options passed | none |
| Benjamini-Hochberg (`PALMonteCarloValidation`, default-constructed) | `defaultStrategyOptions`, no same-day exits | the factory passes the options, as for Unadjusted |
| Masters, Romano-Wolf (`StrategyDataPreparer::prepare` → `makePalStrategy` with its defaults) | 8/8, no same-day exits | `prepare()` and both validation classes take the options and same-day flag (defaulted to today's values, so other callers are unchanged) |
| Bootstrap-only mode: survivors loaded from file (`loadPermutationTestSurvivors`, `OutputUtils.cpp`) | same-day answer, but always 8/8 | takes the options |
| Meta-strategy and pyramid configurations (`runValidationWorker` → `MetaStrategyAnalyzer`) | options only for Unadjusted; 8/8 for the other methods | all methods forward the options |
| Performance filter, robustness, L-sensitivity, detailed surviving-patterns report | clone the survivors (`clone2`, `cloneForBackTesting`), which keep the survivors' options | none needed: correct once the survivors are |

Other strategy constructions in `libs/statistics` are not reached from palvalidator and are left
alone: `PALMonteCarloValidation::makeStrategy` (unused), `PALMCPTValidation` (legacy class, not
created by `PolicyFactory`) and `RobustnessTest.h` (not included by palvalidator).

(Correction to Section 8.10: the detailed report itself clones the survivors and so inherits their
options; the fixed 8 bars there came from the survivors built by Masters/Romano-Wolf/BH and from the
bootstrap-only loader.)

The four `runValidationFor…` orchestrators take the `StrategyRunOptions` bundle; the separate
`sameDayExits` bool disappears from main.cpp. A unit test builds each method through
`PolicyFactory` with non-default options and checks every strategy it backtests carries them
(same-day flag and both holding periods); another does the same for the bootstrap-only loader.

**Permutation-only mode.** Today it does not ask the exit questions and uses no same-day exits, 8/8,
although the permutation tests depend on them. Both modes ask the three exit questions in all three
pipeline modes (decided; one function, `askExitRules` in `ExitRulesPrompt.h`; settings mode first
took the file's exits, decision 2, reversed). This changes the order of answers for anyone piping
answers into a permutation-only run.

#### Reports

- The configuration summary prints where each value came from: `Settings file: <path>`, the target
  multiple, IR file and data hash. It already prints the exit values (the answers); in settings mode
  it adds `Search Exit Rules (settings file): ...`, the search's rules, for reference. (It first
  printed `(settings file)` / `(prompt)` beside the exit values; with decision 2 reversed they are
  always the answers.)
- The bootstrap log and the detailed surviving-patterns report gain one header line each with the
  exit rules (`Exit rules: same-day exits no, max hold long 8, short 8`), so a report records what it
  was validated with (decided; this changes those files' text).
- Output file names are unchanged (they already carry the same-day flag, not the holding periods).

#### Verification

1. **Legacy mode unchanged with default answers:** with the fixed-seed, single-thread patch used for
   step 9e (Section 8.9; not committed), a before/after palvalidator run for each of the four
   methods, Full pipeline, default exit answers: every output file byte-identical (apart from the
   report header lines, listed).
2. **Settings mode equals legacy mode:** on a `palsearch --setup` output, the settings-mode run and a
   legacy run on that multiple's config CSV, with the same exit answers typed, give byte-identical
   outputs for all four methods (apart from the summary's source annotations).
3. **The exits reach every method:** Masters, Romano-Wolf and BH with same-day exits yes and 5/12
   now differ from their 8/8 results (they did not before), and the unit tests above pass.
4. Unit tests for the settings reader: missing or malformed sections, unknown version, hash mismatch,
   target/stop mismatch (both sides, with a PAL-precision export), Pf ≠ 2, `--ir` and
   `--target-multiple` handling, `--settings` together with a config CSV.

#### Commits, each stopping for review

- 9f-1: exit rules everywhere (the table above), legacy mode; verification 1 and 3. Done; unit tests
  `src/palvalidator/test/ExitRulesPropagationTest.cpp`.
- 9f-2: `validationFiles` in the settings file (palsetup and palsearch); golden settings text
  regenerated. Done: the four palsetup golden settings files gain only this section (25 lines each;
  every other output file and stdout unchanged); unit tests in `libs/palsetup/test/SettingsFileTest.cpp`
  and `libs/palsearch/test/SetupModeTest.cpp`.
- 9f-3: `--settings` mode, checks and report lines; verification 2 and 4. Done; unit tests
  `src/palvalidator/test/SettingsModeTest.cpp`. As built:
  - The nine config-CSV fields are built from the settings file (`SettingsMode.cpp`) and go through
    the same `buildValidatorConfiguration` the config CSV reader now calls (split out of
    `readConfigurationFile`, unchanged); the FileFormat field comes from palsetup's
    `FileOperations::validatorFileFormat`, which also writes the config CSV. Paths are resolved from
    the settings file's directory, so palvalidator can run from any directory; `--ir` is taken as
    given (relative to the working directory).
  - Errors (exit 1, `Settings file error: ...`): unreadable or invalid JSON, unknown
    `settingsVersion`, no `validationFiles` section, no entry for the target multiple, a changed data
    file (hash), no IR file recorded and no `--ir`, an empty in-sample or out-of-sample period,
    Pf ≠ 2 on either side, any pattern whose target or stop differs from its side's value for the
    target multiple (count, and the first five patterns), `--target-multiple` different from the
    search's, `--settings` with a config file, `--ir` or `--target-multiple` without `--settings`.
  - Warning only: a recorded threshold that differs from `profitabilityThreshold(target, stop, 2)`.
  - stdout gains the settings lines at the start (settings file, target multiple and its source, IR
    file and its source, data file and hash, the target/stop check) and in the configuration
    summary, and `(settings file)` / `(prompt)` beside the exit values. The output files are those
    of the legacy mode.
  - Verification 2 (fixed-seed, single-thread build; QQQ `palsearch --setup --split 60,30,10`, IR cut
    to 60 long and 60 short patterns; 1,000 permutations, 5,000 bootstrap samples; all four
    methods; default exits and same-day exits with 5/12): every output file byte-identical between
    settings mode and the legacy run with the same exit answers typed, except Masters' file order
    (Section 8.9; it varies between legacy runs too, identical once sorted); stdout differs only by
    the settings lines, the exit prompts it no longer asks, and the order noise of Section 8.9
    (Masters' inherited list, BH's completion counter; identical once sorted, BH p-values identical
    in order). The legacy mode is unchanged: the same 8 legacy runs with the 9f-1 build give
    identical files and the same stdout up to that order noise.

#### Decisions (owner)

1. Scope: settings-file mode only; then the thin driver; the in-process search remains a later option.
2. ~~Settings mode takes the file's exits with no prompt and no override (validating with other exits
   than the search used would make the search's statistics disagree with validation). A file without
   an `exits` section (palsetup alone) falls back to the prompts.~~ **Reversed (owner):** settings
   mode asks the same-day-exits and holding-period questions exactly as the legacy mode, and shows
   the search's exit rules from the file in the prompt text for reference. Reason: the owner searches
   with PAL's exit rules (now palsearch's defaults, Section 8.6) and chooses the validation exit rules
   at validation time, deliberately. The search's statistics are then the patterns' statistics under
   the search's rules; validation does not rely on them.
3. Legacy mode asks the exit questions in all three pipeline modes.
4. The `validationFiles` section in the settings file (palsetup and palsearch).
5. Both report header lines.
6. A target/stop mismatch is an error.

### 9.3 Step 9g design: the installed template catalog and policies.json (decided)

**Goal.** The catalog is installed with palsearch and found without `--catalog`, so a run from any
directory (for example one directory per symbol) needs only the data and the split. It is a small
step of its own, before the driver (Section 9.4): it is useful for runs by hand, it can be tested on
its own, and the driver then has nothing catalog-related to pass.

**Renamed `pal_template_catalog.json` (owner, after step 9g).** The catalog was
`template_catalog.json`; the file, the install, the build-tree copy and both looked-up names now use
`pal_template_catalog.json`. Its contents did not change (fingerprint fb34fbc0421a3684). There is
no transition for the old name: it was never installed. The lookup ignores a `template_catalog.json`
left in the build tree or an install prefix. `--catalog` and `PALSEARCH_CATALOG` are unchanged.

**Install and build tree.**
- `install(TARGETS palsearch_cli DESTINATION bin)`: palsearch has no install rule today.
- `install(FILES docs/pal-replacement/reference/pal_template_catalog.json DESTINATION share/palvalidator)`.
- Build tree: a copy next to the binary (`build/src/palsearch/pal_template_catalog.json`), made with
  `configure_file(... COPYONLY)` so it is refreshed whenever the source catalog changes.

**Lookup** (a library function, `locateCatalog`, unit-tested; palsearch's `main` gives it its own
location: `/proc/self/exe`, falling back to `argv[0]` made absolute):

1. `--catalog FILE`.
2. The environment variable `PALSEARCH_CATALOG`.
3. `<executable dir>/../share/palvalidator/pal_template_catalog.json`: the installed file.
4. `<executable dir>/pal_template_catalog.json`: the build-tree copy.

(Installed before the build-tree copy: in an installed tree, a file left next to the executable by
an older install, such as `bin/policies.json` before this step, must not win over the installed one.
The build tree has no `../share/palvalidator`, so there the copy is found.)

Decided rule: a source that is **given but missing** is an error and does not fall through to the
next one. A mistyped `--catalog` or a stale `PALSEARCH_CATALOG` must not silently search with
another catalog. If nothing is given and neither file exists, the error lists every place looked and
why, for example `--catalog: not given; PALSEARCH_CATALOG: not set; /…/bin/pal_template_catalog.json:
not found; /…/share/palvalidator/pal_template_catalog.json: not found`. `--catalog` stays accepted
exactly as today, so existing commands and tests (`golden_test.sh`, the fixtures) are unchanged.

**What is recorded.**
- The run summary's catalog line gives the absolute path, where it came from and the fingerprint:
  `catalog: /usr/local/share/palvalidator/pal_template_catalog.json (installed), FNV-1a 64
  fb34fbc0421a3684, 521 templates (521 searched)`. This is the fingerprint already in
  `fixtures/reference_output/catalog_fingerprint.txt`.
- The settings file's `search.catalog` records the absolute path (today: the path as typed) and gains
  `"source"`. The hash is already recorded.

**As built.**
- The shared lookup is `libs/palsetup/ResourceLocator` (`locateResource`, `executableDirectory`,
  `installedDataDirectory`). palsearch uses it through `locateCatalog` (`SearchCommandLine`;
  `SearchCommand::executableDir` is set by palsearch's `main`), and palvalidator through
  `locatePolicyFile` (`src/palvalidator/PolicyFileLookup`).
- `--catalog` is no longer required. The catalog is located first, before the setup.
- The summary line reads, for example, `catalog: /…/share/palvalidator/pal_template_catalog.json
  (installed), FNV-1a 64 fb34fbc0421a3684, 521 templates (58 searched)`.
- `search.catalog` in the settings file records `file` (absolute), `source` and the hash.
- palvalidator prints `Policy configuration: <path> (<source>)`, or the places looked before using
  the defaults (`loadPolicyConfiguration`). A file that does not load stops it with exit status 1.
- Build-tree copies: `build/src/palsearch/pal_template_catalog.json` and
  `build/src/palvalidator/permutation_test_policies.json` (`configure_file`, refreshed when the
  source changes).
- Install: `bin/palsearch`, `share/palvalidator/pal_template_catalog.json` and
  `share/palvalidator/permutation_test_policies.json` (moved from `bin/policies.json`).
- Tests: `libs/palsetup/test/ResourceLocatorTest.cpp`, `libs/palsearch/test/CatalogLookupTest.cpp`,
  `src/palvalidator/test/PolicyFileLookupTest.cpp` (including a found file that does not load: an
  error, even with a valid file later in the order), and the ctest `palsearch_catalog_lookup_test`
  (the built binary, no `--catalog`, `PALSEARCH_CATALOG` empty, another working directory).
- Checked by hand: `cmake --install` to a scratch prefix, then palsearch and palvalidator run from a
  per-symbol directory find the installed files. A local `./policies.json` takes precedence, and a
  named but missing file is an error for both programs.

**Tests (planned).** The lookup order with temporary directories and the environment variable; given but
missing is an error for both explicit sources; the error text lists every place; the summary line;
the build-tree copy is found by the built binary (a ctest run without `--catalog`).

**policies.json (decided, part of this step).** Before this step `policies.json` was installed to
`bin/`, but palvalidator read it only from its working directory, so the installed copy was normally
not found. It gets the same kind of lookup, with the same shared code (`libs/palsetup/ResourceLocator`):

1. `--policies FILE` (a new palvalidator option; renamed `--permutation-policies`, below, then
   `--permutation-policy-file`, Section 9.6).
2. The environment variable `PALVALIDATOR_POLICIES` (renamed `PALVALIDATOR_PERMUTATION_POLICIES`, below).
3. `./policies.json` in the working directory: the only place looked before, kept (owner) so that
   a per-directory policy file still applies.
4. `<executable dir>/../share/palvalidator/policies.json`: the installed file (the install rule
   moves from `bin/` to `share/palvalidator`).
5. `<executable dir>/policies.json`: the build-tree copy.

A named but missing file (option or variable) is an error. If none is found, palvalidator uses the
built-in defaults, as before (owner), and prints every place it looked. It always prints which file
it used: `Policy configuration: <path> (<source>)`. A file that is found but does not load is an
error naming the file, its source and the loader's message (owner). Before this step palvalidator
fell back to the defaults; now the defaults apply only when no file is found anywhere.

The driver (Section 9.4) therefore needs no `--policies` handling of its own beyond passing the
option through.

**Renamed: `permutation_test_policies.json` (owner, after step 9g).** An investigation found only one
kind of `policies.json`: the permutation-test policies palvalidator's interactive selection offers
(`computation_policies`: the enabled list, the default and groups; `policy_settings`), read by
`PolicyConfiguration` and used by `PolicySelector::selectPolicy`. The repository's file, the test
fixture, the old `/usr/local/bin/policies.json` and the built-in `createDefault()` all have this
schema. They give the same selection menu, confirmed with the pre-9g binary with and without the
file. The generic name is replaced:

- The file is `permutation_test_policies.json` (in `src/palvalidator/`, moved there from the
  repository root on 2026-12-07; a build-tree copy; installed to `share/palvalidator`). The option
  is `--permutation-policies FILE` and the variable is `PALVALIDATOR_PERMUTATION_POLICIES`. They replace `--policies` and `PALVALIDATOR_POLICIES`, which
  were renamed with no transition because they had just been added.
- The lookup order above is unchanged. **Transition (ended 2026-12-07):** at each of the three
  places (working directory, installed, next to the executable), the old name `policies.json` was
  read if `permutation_test_policies.json` was not there, with a warning naming the file and the new
  name. It was planned to last until the end of step 11 and was removed early, at the owner's
  request; `ResourceLocator` no longer supports old names.
- The report line is `Permutation-test policy configuration: <path> (<source>)`.
- `--policies` is rejected with a message naming `--permutation-policies`. Any other unknown `--`
  option is now an error naming it; before, palvalidator took it for the config file name and failed
  later.
- Left alone (owner): `createDefault()` repeats the file's enabled list. Of the file's contents,
  palvalidator uses only the enabled list, the default and the settings. The groups are used only by
  `PolicySelector` functions that `main` never calls, and `sort_by` is not parsed (the menu now follows
  the enabled list's order, Section 8.13). This is noted in `PolicyConfiguration.h`.
- The test fixture `src/palvalidator/test/config/policies.json` was removed on 2026-12-07. It had
  drifted from the shipped file (its groups differed), and `PolicyConfigurationSyncTest` compared it,
  not the shipped file, with `createDefault()`. The test now reads the shipped file. The built-in
  groups were made to match it (`BootStrappedSharpeRatioPolicy` in `advanced`, not `recommended`;
  palvalidator does not use the groups).

### 9.4 Step 9h design: the thin driver (proposed, for review)

**Goal.** One command from a data file to validation results: `palsearch --setup`, then
`palvalidator --settings` on the settings file it wrote (Section 9.2, scope). The driver adds no
computation; every value reaches palvalidator through the settings file, and the validation settings
through a validation profile (Section 9.6, done before the driver) or palvalidator's prompts.

#### Command

```
palpipeline [driver options] <palsearch --setup options>
palpipeline --data QQQ.txt --split 60,30,10 --same-day-exits yes --max-hold-long 5
palpipeline --profile standard --data QQQ.txt --split 60,30,10
```

(`--same-day-exits` and `--max-hold-long` here are palsearch's: the search's exit rules.)

Name: **`palpipeline`** (a new program, `src/palpipeline`). Not `palsearch --validate`: palsearch
would then launch palvalidator, and the option would mean nothing without `--setup`.

Driver options (none collides with a palsearch option):

| Option | Meaning |
|---|---|
| `--profile NAME\|FILE` | the validation profile (Section 9.6), passed to palvalidator |
| `--no-prompts` | passed to palvalidator: a validation setting the profile does not give is an error, not a question (batch runs) |
| `--bcastats` | passed to palvalidator |
| `--permutation-policy-file FILE` | the permutation-test policies palvalidator offers (see "Working directory") |
| `--palvalidator PATH` | the palvalidator executable (default: the one built with the driver, then `PalValidator` on PATH) |
| `--search-only` | stop after the search and print the palvalidator command it would run |

#### What goes where

- **To palsearch:** every other argument, unchanged, with `--setup` added. These include the data,
  split, target multiple, sides, search filters, exit rules (`--same-day-exits`, `--max-hold*`),
  `--output-dir`, `--settings`, and `--catalog` only if the user gives one. Otherwise the in-process
  search finds the installed catalog by the lookup of Section 9.3 (step 9g, done first), from the
  driver's own executable location. palsearch's own checks, errors and `--help` apply.
- **To palvalidator:** `--settings <the settings file palsearch wrote>`, plus `--profile`,
  `--no-prompts`, `--bcastats` and `--permutation-policy-file` when given. A `--profile NAME` is passed
  as the absolute path of the file the driver found by the lookup of Section 9.6 from its own
  starting directory, because palvalidator runs in another directory (below) and would otherwise
  look in that one first. It gets no `--target-multiple` and no `--ir`: the settings file records
  both (the `search` section and `validationFiles`). The validation exit rules are not passed on the
  command line: they come from the profile, or palvalidator asks for them, showing the search's
  from the file (Section 9.2, decision 2, reversed).
- **No individual validation options.** palvalidator's options for single settings (Section 9.6)
  are not offered by the driver: three share their names with palsearch's (`--same-day-exits`,
  `--max-hold-long`, `--max-hold-short`) and there mean the search's rules. A run that needs other
  values uses a profile file made for it, or answers the prompts.
- If the search exports no pattern, the driver stops before validation with a message and exit
  status 0. palvalidator would have nothing to test.

#### Working directory

palvalidator writes its results under its working directory (`<Method>_SameDayExit_<bool>/...`,
time-stamped). The driver runs it **in the target multiple's `Risk_Reward_*` directory**: the
`validationFiles` entry that records the IR file, which sits one level below the settings file. That is
where a legacy run is made today, next to the config CSV, `<SYM>_ALL.txt` and `<SYM>_IR.txt`.
Running it in the settings file's own directory instead would put runs of different target
multiples in the same result directories, because the output names record neither the multiple nor
the holding periods.

palvalidator finds `permutation_test_policies.json` by the lookup of Section 9.3 (step 9g, done),
whose third place is its working directory. Because the driver changes that directory, it passes
`--permutation-policy-file` itself: the user's if given, otherwise `./permutation_test_policies.json`
from the directory the driver was started in, if that file exists. Otherwise palvalidator's own lookup continues (the variable, the
`Risk_Reward_*` directory, the installed file), and its `Policy configuration:` line shows which file
was used.

Before starting palvalidator, the driver prints the directory and the exact command, so that the
validation can be rerun by hand. `--search-only` prints the same and stops.

#### Validation settings: profiles, not an answers file

palvalidator stays interactive by default and the driver does not ask its questions. It runs
palvalidator as a child process that inherits the terminal (standard input, output, error), so any
question the profile does not answer appears after the search finishes and is answered as today.

- **With `--profile`:** palvalidator takes the profile's settings and asks only what the profile
  leaves out (Section 9.6). `--profile standard` answers every question with today's defaults, so a
  driver run with it asks nothing.
- **With `--no-prompts`:** nothing is asked; a missing setting is an error before the run starts,
  listing every missing profile key. Batch runs and the ctest smoke test use it.
- **Replaces `--answers FILE`** (proposed before). An answers file depended on the order and number
  of the questions, which change with the pipeline mode and the method, and changed in step 9f-1. A
  profile names each setting and is checked before the run. (The earlier text also said the exit
  questions are not asked in settings mode; that was before decision 2 of Section 9.2 was reversed.
  They are asked unless the profile answers them.)

The driver returns palvalidator's exit status, or palsearch's error status if the search fails.

#### C++ or script

**C++ (recommended).**
- The search runs **in-process** through the library (`parseSearchCommandLine` on the passed-through
  arguments plus `--setup`, then `runSearchCommand`), so no option parsing is duplicated. The
  settings file's path comes back from the run (`SearchSummary` gains it), and the `validationFiles`
  entry is read with the code palvalidator uses.
- **palvalidator runs as a child process** (`posix_spawn` with the working directory set). Its `main` is
  not a library and has global state; running it in-process would mean restructuring `main.cpp`,
  which is out of scope.
- It is built and versioned with the tree, has no jq or Python dependency, and can have a ctest
  smoke test.

A bash script would be about 30 lines. It would have to rebuild palsetup's directory naming, or
require `--settings`, to find the settings file, and parse `validationFiles` with jq or Python. Those
are the conventions the settings file exists to avoid duplicating, so the script is not proposed.

**Platform.** The child-process call is POSIX (Linux and WSL, where the project is built). Windows
would need a separate `CreateProcess` path, which is not planned.

#### Verification

1. A driver run and the same two steps run by hand (`palsearch --setup ...`, then
   `palvalidator --settings ...` in the `Risk_Reward_*` directory) give identical outputs, using the
   fixed-seed, single-thread build of Section 8.9.
2. Unit tests for splitting the arguments (driver options versus palsearch's), the working directory
   from `validationFiles`, `--search-only`, and the "no patterns" stop.
3. A ctest smoke test: QQQ, a test profile file (Permutation Testing Only, a few permutations) and
   `--no-prompts`.

#### Decisions for the owner

0. Catalog: located by palsearch (Section 9.3, step 9g, before the driver), not passed by the driver.
1. Name: `palpipeline`.
2. palvalidator's working directory: the target multiple's `Risk_Reward_*` directory (proposed), or
   the settings file's directory.
3. The policy file: settled by step 9g (`--permutation-policy-file`, Section 9.6, and the lookup); the driver passes
   the starting directory's file as above (proposed).
4. ~~`--answers FILE` for batch runs (proposed), or interactive only.~~ Replaced by validation
   profiles (Section 9.6): the driver passes `--profile` and `--no-prompts` to palvalidator and offers
   no options for single validation settings (proposed).
5. C++ with an in-process search and palvalidator as a child process (proposed), or a script.

### 9.5 Where palsearch writes the run summary (done)
With `--output-dir`, the run summary belongs with the run's other outputs:
- A relative `--summary FILE` is resolved against `--output-dir`: `--output-dir sameday_no --summary
  summary.txt` writes `sameday_no/summary.txt`. An absolute `--summary` is used as given. Without
  `--output-dir` (which needs `--setup`), a relative `--summary` is relative to the working directory,
  as before.
- Without `--summary`, the summary is printed to standard output, as before. With `--setup
  --output-dir`, it is also written to `<output-dir>/<SYM>_search_summary.txt`, so every output
  directory carries its own summary.
- The resolved path is recorded in the settings file (`search.outputs.summary`; empty when the summary
  is only printed) and in the summary's header (`summary file: <path>`, only when a file is written).

### 9.6 Validation profiles (decided; P-1 and P-2 built)

**Goal.** palvalidator asks as many as 14 questions on a run (15 different questions in all), and
most runs give the same answers. A
**validation profile** is a JSON file of named settings. `--profile NAME|FILE` loads one, and
palvalidator asks only what neither the command line nor the profile gives. Each question also gets
a command-line option. The profile is done before the driver (Section 9.4), which uses it instead of
an answers file.

**Scope.** Profiles hold *validation* settings only: what to run and with which parameters. Data,
split dates, targets and stops still come from the config CSV or the settings file (Section 9.2),
and the permutation-test policy file is still found by its own lookup (Section 9.3). A profile works
the same in both modes. Nothing about how a value is *used* changes: the same value reaches the same
code as when it is typed at the prompt.

#### Every question palvalidator asks today

Asked in this order (main.cpp, `askExitRules`, `PolicySelector::selectPolicy`). "Permutation modes"
are Full and Permutation Testing Only; "bootstrap modes" are Full and Bootstrap Analysis Only.

| # | Question (default) | Asked when | Profile key | Command-line option | Values |
|---|---|---|---|---|---|
| 1 | Pipeline mode (Full) | always | `pipeline` | `--pipeline` | `full`, `permutation-only`, `bootstrap-only` |
| 2 | Monte Carlo survivor file (none) | Bootstrap Analysis Only | `survivorFile` | `--survivor-file` | a path; must pass `validateSurvivorFile` |
| 3 | Number of permutations (10000) | permutation modes | `permutations` | `--permutations` | integer ≥ 1 |
| 4 | p-value threshold (0.05) | permutation modes | `pValueThreshold` | `--p-value-threshold` | 0 < p < 1 |
| 5 | Number of bootstrap samples (15000) | bootstrap modes | `bootstrapSamples` | `--bootstrap-samples` | integer ≥ 1 |
| 6 | Bootstrap type (trade level) | bootstrap modes | `bootstrapType` | `--bootstrap-type` | `trade`, `bar` |
| 7 | Same-day exits (no) | always | `sameDayExits` | `--same-day-exits` | JSON `true`/`false`; `yes`/`no` on the command line |
| 8 | Max holding period, long (8; 0 = unlimited) | always | `maxHoldingBarsLong` | `--max-hold-long` | integer ≥ 0 |
| 9 | Max holding period, short (8) | always | `maxHoldingBarsShort` | `--max-hold-short` | integer ≥ 0 |
| 10 | Validation method (Unadjusted) | permutation modes (Bootstrap Analysis Only is always Unadjusted) | `method` | `--method` | `masters`, `romano-wolf`, `benjamini-hochberg`, `unadjusted` |
| 11 | False discovery rate (0.10) | permutation modes, Benjamini-Hochberg | `falseDiscoveryRate` | `--false-discovery-rate` (alias `--fdr`) | 0 < q < 1 |
| 12 | Pattern partitioning (Masters, Romano-Wolf: by direction; BH: none) | permutation modes, Masters, Romano-Wolf, BH | `partitionByFamily` | `--partition-by-family` | `true`/`false` (`yes`/`no`); `false` is the method's default partitioning |
| 13 | Permutation-test policy (the policy file's `default`) | permutation modes, when the policy file's `interactive_mode` is on | `permutationPolicy` | `--permutation-policy` (exists) | an enabled class name (old names with the Section 8.13 warning, until the end of step 11), or `default`: the policy file's default, not asked |
| 14 | Synthetic null model (N1) | never asked; option only (Section 8.17) | `nullModel` | `--null-model` (exists) | `N1`, `N0`, `N2` or the full names, case ignored; Unadjusted only |
| 15 | Risk-free rate in % (3) | bootstrap modes (decision 6) | `riskFreeRatePercent` | `--risk-free-rate` | a number, in percent as at the prompt, −100 < r < 100 |
| 16 | Risk premium in % (5) | bootstrap modes (decision 6) | `riskPremiumPercent` | `--risk-premium` | a number, in percent, −100 < r < 100 |
| 17 | Trade cost model (tick/ATR) | never asked; option only (Section 9.7) | `costModel` | `--cost-model` | `tick-atr`, `fixed`; bootstrap modes |
| 18 | Cost per side in % (0.10) | never asked; option only, with `costModel` `fixed` (Section 9.7) | `costPerSidePercent` | `--cost-per-side` | a number, in percent, 0 ≤ c < 100 |

Also convenient: `--max-hold N` sets both holding periods, as palsearch's `--max-hold` does (no
profile key; giving it with `--max-hold-long` or `--max-hold-short` is an error).

Not settings, and not in profiles:
- **The config file path**, asked again when the config CSV named on the command line does not
  exist (legacy mode). It is an input like `--settings`, given on the command line. With
  `--no-prompts`, a missing config file is an error instead of the question.
- `--bcastats` (a diagnostic that writes to fixed paths), `--settings`, `--target-multiple`, `--ir`
  and `--permutation-policy-file` (renamed from `--permutation-policies`, below): options only.

Notes on the table:
- Row 12 is a boolean because the code has one (`partitionByFamily`): "not by family" means by
  direction for Masters and Romano-Wolf and no partitioning for BH. A value naming a partitioning
  (`direction`, `none`) would be valid for some methods only.
- Rows 15 and 16 were asked in every mode, but only the bootstrap stage's meta-strategy uses them
  (`MetaStrategyAnalyzer`). They are no longer asked in Permutation Testing Only mode, are not
  required there under `--no-prompts`, and are not shown in its summary (decision 6). This removes
  two answers from a piped permutation-only session.
- The holding-period keys are named as in the settings file's `exits` section
  (`maxHoldingBarsLong`, `maxHoldingBarsShort`), so the same name means the same thing in both
  files. The options keep palsearch's spelling (`--max-hold-long`, `--max-hold-short`).

**Renamed option: `--permutation-policy-file`** (owner). `--permutation-policies FILE` (Section 9.3)
becomes `--permutation-policy-file FILE`, next to `--permutation-policy NAME`. The old spelling is
accepted with a warning naming the new one until the end of step 11 (as the policy renames of
Section 8.13). The environment variable `PALVALIDATOR_PERMUTATION_POLICIES` is unchanged.
- A value of the wrong JSON type is an error, including a number written as a string (`"10000"`).
  Percent values are numbers as typed at the prompt (`3`, not `0.03`).

#### Profile file

```json
{
  "profileVersion": 1,
  "description": "Today's defaults: every question answered as Enter would answer it",
  "settings": {
    "pipeline": "full",
    "permutations": 10000,
    "pValueThreshold": 0.05,
    "bootstrapSamples": 15000,
    "bootstrapType": "trade",
    "sameDayExits": false,
    "maxHoldingBarsLong": 8,
    "maxHoldingBarsShort": 8,
    "method": "unadjusted",
    "falseDiscoveryRate": 0.10,
    "partitionByFamily": false,
    "permutationPolicy": "default",
    "nullModel": "N1",
    "riskFreeRatePercent": 3,
    "riskPremiumPercent": 5
  }
}
```

- **`profileVersion`** is required; a version palvalidator does not know is an error. Version 1 is
  the table above. A later version that renames or removes a key gets a new number; adding an
  optional key does not.
- **`description`** is optional and is printed with the profile line.
- **`settings`** holds any subset of the keys. A key left out is asked, as today.
- Keys starting with `_` are comments and are ignored, at the top level and in `settings`, as in
  `permutation_test_policies.json` (`_comment_enabled`).
- **Unknown keys are errors**, at both levels, naming the file and the key, with the nearest known
  key when one is close (`pValue: unknown key; did you mean pValueThreshold?`). A misspelt key
  must not silently fall back to a question or a default.
- `survivorFile` is relative to the working directory, as at the prompt (it names a run's output,
  not something stored with the profile).

#### The installed "standard" profile

The file above, `profiles/standard.json` in `src/palvalidator/`, installed to
`<prefix>/share/palvalidator/profiles/standard.json`, with a build-tree copy
(`build/src/palvalidator/profiles/standard.json`, `configure_file`, as for the policy file). It
answers every question with today's default, so `--profile standard` asks nothing except the survivor
file in Bootstrap Analysis Only mode. It names the policy as `default` rather than a class name, so
it follows the policy file's default. Settings it gives that a run does not use (the FDR in an
Unadjusted run) are ignored (below). A unit test checks every value in it against the prompts'
defaults, so the two cannot drift apart.

#### Lookup

`--profile ARG`. ARG is a **file** if it contains a `/` or ends in `.json`, and is used as given (a
missing file is an error). Otherwise it is a **name** (letters, digits, `.`, `_`, `-`), and
`NAME.json` is looked for in:

1. the working directory: `./NAME.json`;
2. the user's directory: `$XDG_CONFIG_HOME/palvalidator/profiles/NAME.json`, where
   `$XDG_CONFIG_HOME` defaults to `~/.config`;
3. the installed directory: `<executable dir>/../share/palvalidator/profiles/NAME.json`;
4. the build-tree copy: `<executable dir>/profiles/NAME.json` (as for the catalog and the policy
   file, so the built binary and the tests find `standard`; decision 2).

The first found is used, through the shared `ResourceLocator`. A name found nowhere is an error
listing every place looked. A file that is found but does not load or check is an error and does not
fall through to the next place (Section 9.3's rule). `--profile` given twice is an error; profiles
are not layered. Without `--profile` nothing is looked up: no environment variable and no default
profile, so a run without the option behaves exactly as today.

#### Precedence

For each setting: **the command-line option, then the profile, then the prompt.** A prompt that is
not asked keeps today's behaviour for that question: the policy prompt with `interactive_mode` off
still takes the policy file's default.

The remaining questions are asked in today's order with today's text, skipping the ones answered,
so a partial profile reads like today's session with some questions gone. The question code moves
out of `main()` into one function that reads and writes streams (as `askExitRules` does), so it can
be unit-tested. Prompt input is not checked any more than today (decision 7).

**`--no-prompts`.** Nothing is asked. If, for the run's pipeline mode and method, any setting is
still missing, palvalidator stops before the run with one error listing every missing profile key.
Settings the run does not use are not required. With `--no-prompts`, the policy is the policy file's
default when neither the option nor the profile gives one, as with `interactive_mode` off, so a
policy file never makes a batch run ask.

#### Checks (all before the run starts)

- **Before any question:** the profile is found and parsed; `profileVersion` is known; there are no
  unknown keys; every value given in the profile or on the command line has the right type and range
  (the table); the policy name is enabled in the policy file (as `--permutation-policy` today); the
  survivor file passes `validateSurvivorFile`; options that cannot go together (`--max-hold` with
  `--max-hold-long`) are rejected. An invalid value is an error even if the run would not use it:
  the profile is wrong either way.
- **Settings that do not apply to the run:**
  - On the **command line**, an option the run does not use is an error, as `--null-model` with
    another method is today (for example `--fdr` with Masters, `--bootstrap-samples` with
    Permutation Testing Only, `--method` with Bootstrap Analysis Only). The user asked for something
    the run would not do.
  - In a **profile**, it is ignored and listed in the summary (`Not used in this run (profile):
    falseDiscoveryRate, partitionByFamily`). A profile is reused across runs; the standard profile
    gives the FDR so that `--method benjamini-hochberg` with it asks nothing (decision 3).
- Whether a setting applies depends on the pipeline mode and the method. When both come from options
  or the profile, these checks run before any question. When one is answered at a prompt, they run
  right after that answer, before the next question.

#### Summary and reports

The configuration summary gains the profile line and gives each value's source:

```
=== Configuration Summary ===
Profile: daily (/home/me/.config/palvalidator/profiles/daily.json, user; FNV-1a 64 3f0c…)
  Daily runs: full pipeline, same-day exits, BH settings ready
Security Ticker: QQQ
...
Pipeline Mode: Permutation + Bootstrap (profile)
Validation Method: Benjamini-Hochberg (--method)
Computation Policy: RegularizedLogProfitFactorPolicy (...) (profile: the policy file's default)
Pattern Partitioning: None (profile)
Permutations: 10000 (profile)
Synthetic Null Model: N1_MaxDestruction (...), fixed for this method
P-Value Threshold: 0.01 (prompt)
False Discovery Rate: 0.1 (profile)
Bootstrap Samples: 15000 (prompt, default)
Bootstrap Type: Trade level (profile)
Same Day Exits: Yes (--same-day-exits)
...
Not used in this run (profile): nullModel
```

- **Sources:** `--option`, `profile`, `prompt`, `prompt, default` (Enter pressed), and the fixed
  ones that exist today (`fixed for this method`, `configured default; interactive_mode is off`,
  Bootstrap Analysis Only's method). Without a profile the line reads `Profile: none`.
- The profile line gives the path, where it was found (`--profile FILE`, working directory, user,
  installed, build tree) and the FNV-1a 64 hash of the file's bytes, so a report records exactly
  which profile it ran with even if the file changes later.
- New summary line: **Bootstrap Type**, which is asked but not shown today.
- **Reports:** one function writes the settings block (every setting with its value and source,
  the profile line, the not-used list), used by the configuration summary and written at the head of
  the detailed surviving-patterns report and the bootstrap log. In the surviving-patterns report it
  replaces today's individual settings lines (method, policy, permutations, null model, p-value, FDR,
  exit rules), which become the block's lines; the security ticker, the out-of-sample range and the
  survivor count stay. This changes those files' text (decision 4). The permutation-survivors file
  is read back by Bootstrap Analysis Only mode and is not changed. The rejected-patterns report keeps
  its header and gains the profile line.
- Output folder and file names do not change: they record the method, same-day exits and the null
  model (Section 8.17), not the profile.

#### Verification

1. **No profile, no new options: unchanged.** With the fixed-seed, single-thread patch (Section
   8.9; not committed), each method and pipeline mode with all-default answers gives byte-identical
   output files before and after, apart from the report lines listed above, and the same stdout apart
   from the source annotations, the new lines and the risk questions no longer asked in Permutation
   Testing Only mode.
2. **A profile equals the prompts.** `--profile standard` gives the same output files as a run
   answered with Enter throughout. A profile with other values (BH, FDR 0.2, family partitioning,
   same-day exits, 5/12, bar bootstrapping, 2,000 permutations) gives the same files as those
   answers typed, and as the same values given as options.
3. **Unit tests:** the lookup order (temporary directories, `XDG_CONFIG_HOME`), name versus file,
   missing and unloadable files; `profileVersion`; unknown keys and the suggestion; each key's types
   and ranges; comment keys; precedence for every key; not-used settings (an option is an error, a
   profile value is listed); the questions skipped and the order of the rest (stream-based, as
   `ExitRulesPromptTest`); `--no-prompts` and its list of missing keys; the summary's sources; the
   standard profile matching the prompts' defaults.

#### Commits, each stopping for review

- P-1: the settings and their sources in one structure; the questions moved into a stream-based
  function (text and order unchanged, except the risk questions in Permutation Testing Only mode);
  the command-line options, with `--permutation-policy-file`; the summary's sources and the
  Bootstrap Type line. Verification 1, and 2 for the options. As built:
  - `src/palvalidator/ValidationSettings.h/.cpp`: each setting with its source; the option parser
    (`parseValidationSettingOption`; words ignore case; a setting given twice, also through `--fdr`
    or `--max-hold`, is an error); `checkOptionsApply`; the questions (`askValidationSettings`,
    `askExitRuleSettings`, `askRiskSettings`), moved from `main()` with their text. When a group's
    first question is skipped, the next one asked opens with the blank line the first one had.
    `askExitRules` now calls `askExitRuleSettings`. The policy question stays in `main()`.
  - An option the run does not use is an error before any question when the pipeline mode and method
    come from options, otherwise right after the answer that decides it. `--null-model` with another
    method is now found there too, before the remaining questions (it was checked after all of them).
    `--permutation-policy` in Bootstrap Analysis Only mode, silently ignored before, is now an error.
  - Risk parameters typed or given are percent / 100, as a typed answer always was; Enter keeps the
    exact defaults (`"0.03"`, `"0.05"`). In Permutation Testing Only mode they are not asked and not
    shown.
  - Summary sources: the option as typed (`--fdr`), `prompt`, `prompt, default`, `default` (the null
    model when not given), `Bootstrap Analysis Only` (the method there), and the policy's existing
    sources plus `--permutation-policy default: the configured default`.
  - Verification 1 (fixed-seed, single-thread builds of master and of P-1; the QQQ subset of step
    9f-3, 60 long and 60 short patterns; 1,000 permutations, 5,000 bootstrap samples, otherwise
    Enter): Full with each method (Unadjusted and Masters/Romano-Wolf with survivors; BH and an
    Unadjusted run at p 0.05 with none), Unadjusted Permutation Testing Only, all output files
    byte-identical, timestamps aside. Bootstrap Analysis Only (the 5 Unadjusted survivors, same-day
    exits, 5/12; its bootstrap has a fixed seed, so compared with the installed pre-P-1 build
    f15bc76, whose code there is master's): the results file byte-identical. Masters' and Romano-Wolf's survivor order varies between runs of
    either build (Section 8.9); runs with the same order are byte-identical. stdout differs only by
    the source annotations, the Bootstrap Type line, and the risk questions and lines gone in
    Permutation Testing Only mode.
  - Verification 2 for options: Masters, 2,000 permutations, p 0.2, 3,000 bar-level samples,
    same-day exits, 5/12, family partitioning, risk 2.5/4: typed into master's build, typed into
    P-1's, and given as options to P-1's (no input), all byte-identical once the survivor order
    matched.
  - Tests: `src/palvalidator/test/ValidationSettingsTest.cpp` (the exact question text with no
    options, typed answers, options, partial options, settings mode, each pipeline mode, bad values,
    duplicates and `--max-hold`, options the run does not use); `ExitRulesPromptTest` unchanged and
    passing; `PolicyFileLookupTest` uses `--permutation-policy-file`.
- P-2: profiles: the reader, the lookup, the checks, the standard profile and its install, the
  summary's profile line, the report block, `--no-prompts`. Verification 2 and 3. As built:
  - `src/palvalidator/ValidationProfile.h/.cpp`: `locateProfile` (through `ResourceLocator`; the
    places are reported as `working directory`, `user`, `installed`, `build tree`, and a file as
    `--profile FILE`), `readValidationProfile` (rapidjson; the FNV-1a 64 hash is palsetup's
    `fileContentHash`). Each value is checked by its option's code (`parseProfileSetting`), so a
    profile and an option accept and reject the same values; messages name the file and the key
    (`profile /…/p.json: settings.pValue: unknown key; did you mean pValueThreshold?`). A key is
    suggested when it is within a small edit distance, or when the unknown key's letters appear in it
    in order (`maxHoldLong` for `maxHoldingBarsLong`). A key given twice in the file is an error.
  - `ValidationSettings`: one table of settings (key, which modes and methods use it) drives the
    command-line errors, `dropUnusedProfileSettings` (the profile's unused settings are removed, so
    they cannot reach the run, and their keys listed) and `missingSettings` (`--no-prompts`).
    `mergeSettings` puts the profile under the command line.
  - `src/palvalidator/SettingsReport.h/.cpp`: the settings lines, moved from `main()`'s summary, and
    the profile lines (`Profile: none` without one). The summary prints the profile lines first, then
    the settings-file lines, the ticker and the in-sample range, then the settings lines; the
    surviving-patterns report and the bootstrap log get the profile and settings lines.
  - Reports: `ValidationParameters::settingsReport` carries the block. The detailed
    surviving-patterns report's summary is the ticker, the out-of-sample range, the block and the
    survivor count. The bootstrap log file starts with `=== Validation Settings ===`, the block and a
    rule; its stdout copy does not repeat it, and its `Exit rules:` line stays. The rejected-patterns
    report has not been written since before this step (`generateReports` has it disabled), so it gets
    nothing.
  - `--no-prompts`: before any question, one error listing every missing key (only `pipeline` if the
    mode is not given); a missing config file is an error instead of the question. The policy is the
    policy file's default unless given (source `configured default; --no-prompts`).
  - `src/palvalidator/profiles/standard.json`, installed to `share/palvalidator/profiles`, with a
    build-tree copy in `build/src/palvalidator/profiles`.
  - A profile's `permutationPolicy` is resolved with the policy file before any question, like the
    option; its source reads `profile` or `profile: the configured default`.
  - Verification (fixed-seed, single-thread builds of P-1 and P-2; the QQQ subset): typed answers
    give byte-identical files on P-1 and P-2 (Full Unadjusted with survivors, Permutation Testing
    Only, Bootstrap Analysis Only with same-day exits and 5/12), apart from the bootstrap log's new
    head. A profile file with the same values, run with `--no-prompts` and no input, gives the same
    files as P-1's typed run in each of those modes, and for Masters (2,000 permutations, p 0.2, bar
    bootstrap, same-day exits, 5/12, family partitioning, risk 2.5/4) once the survivor order matched
    (Section 8.9). `--profile standard --no-prompts` and Enter throughout give the same files and the
    same summary values.
  - The report block on real survivors (SPY, the 215 Unadjusted permutation survivors of Section
    8.17, Bootstrap Analysis Only, `--profile standard --no-prompts --same-day-exits yes`): the
    detailed surviving-patterns report starts with the block, then the same 13 survivors; after its
    summary it is byte-identical to P-1's with the same answers typed, and so is the surviving-patterns
    file. The meta-strategy's bootstrap bounds differ in the second decimal between any two runs,
    also two runs of P-1's fixed-seed build (it is not covered by the fixed-seed patch); its required
    return is the same (8%).
  - Tests: `src/palvalidator/test/ValidationProfileTest.cpp` (values and types, every error,
    precedence, unused settings dropped and listed, `--no-prompts`' missing keys per mode and method,
    the standard profile against the prompts' defaults including the risk values, the lookup order
    with temporary directories and `XDG_CONFIG_HOME`/`HOME`, the summary lines, the settings report's
    exact text).
- Then the driver (Section 9.4), which uses `--profile` and `--no-prompts`.

#### Decisions (owner)

1. Key and option names as in the table (camelCase keys; options as in palsearch where both
   programs have the setting, such as `--same-day-exits yes|no`), with these changes: the
   holding-period keys are `maxHoldingBarsLong` and `maxHoldingBarsShort`, as in the settings file's
   `exits` section; the FDR option is `--false-discovery-rate`, with `--fdr` kept as an alias;
   `--permutation-policies` is renamed `--permutation-policy-file`, the old spelling accepted with a
   warning until the end of step 11.
2. The lookup order, with the build-tree copy as a fourth place.
3. A profile setting the run does not use is ignored and listed; the same setting as a command-line
   option is an error.
4. The reports' settings block replaces the surviving-patterns report's individual settings lines.
5. `permutationPolicy: "default"` for the policy file's default, and the standard profile uses it.
6. The risk-free rate and premium are not asked in Permutation Testing Only mode, where nothing uses
   them, and are not required there under `--no-prompts`.
7. Prompt answers are not checked more than today (an unexpected answer to a menu question takes the
   default; a non-number where a number is asked stops palvalidator). Checking them and asking again
   would be a separate change.
8. No `PALVALIDATOR_PROFILE` environment variable and no default profile, so a run without
   `--profile` is exactly today's.

### 9.7 The trade cost model (decided)

palvalidator's bootstrap stages judge strategies on returns net of trading costs. Until this
change the costs were:

- **Bootstrap returns:** 0.10% per side on entries, stops and time exits, profit targets exempt,
  on the trade-level returns only; the bar-level returns (bar bootstrap, the advisory stages, the
  meta-strategy's bar returns) carried none.
- **Single-strategy hurdle (advisory):** trades per year × the median of a 20-bar Corwin–Schultz
  spread over the out-of-sample bars, with negative estimates replaced by one tick.
- **Meta-strategy gates:** max(risk-free + premium, 1.5 × trades per year × 2 × max(0.10%,
  median / 2)), a second gate at median + 1·Qn, gross meta-strategy returns, and a 2 bps floor
  (MicroTargetSlippage) for small profit targets.

Three findings made these unusable (the scratch studies of the spread-estimator review):

1. **Daily-bar spread estimators do not measure these markets' spreads.** On simulated prices
   with a one-cent spread at $100 (one tick, 0.01%) and 1.2% daily volatility, the EDGE
   estimator (Ardia, Guidotti and Kroencke 2024), now matching its reference implementation,
   gives 2.9× the true spread over 4000 days, with ±2.4× between replications. Its 21-bar rolling
   median gives 12×, and half its windows are negative. With 0.15% volatility it is within 15%.
   With a 0.10% or wider spread it is accurate. Daily bars carry about a cent of spread
   information against a dollar of price noise.
2. **The old hurdle was a floor, not an estimate.** The 20-bar Corwin–Schultz series was
   replaced by tick ÷ close on 83–100% of the bars in every market tested, so its median was one
   tick (SPY 0.0080% in-sample; the 0.0053% seen in an earlier run is one cent at about $190).
3. **The real costs of these ETFs are a tick, not tenths of a percent.** In-sample EDGE:

   | Market | one tick ÷ price | EDGE, full in-sample | EDGE, 21-bar median |
   |---|---|---|---|
   | SPY | 0.0077% | 0.369% | 0.283% |
   | QQQ | 0.0176% | 0.481% | 0.362% |
   | IEF | 0.0099% | 0.102% | 0.124% |
   | IEI | 0.0083% | 0.095% | 0.071% |
   | TLT | 0.0090% | 0.170% | 0.245% |
   | GOVT | 0.0400% | 0.197% | 0.109% |

   SPY, QQQ and the Treasury ETFs trade at a one-cent quoted spread almost all day. The EDGE
   values are 10–100× that: the noise of finding 1, not a cost.

**The model.** Costs depend on how each side is filled, not on an estimate from bars:

| Side | Order | Cost (fraction of fill price) | Why |
|---|---|---|---|
| Entry | market at the open | one tick ÷ entry price | crosses half the quoted spread, rounded up to a tick |
| Time exit | market at the open | one tick ÷ exit price | the same |
| Profit target | limit | none | filled at its price when the market trades through it |
| Stop | stop | 5% of the in-sample average true range (as a fraction of the previous close) | slippage in a moving market; a stop gapped through fills at the open (TradingOrderManager), so the allowance covers only intrabar slippage |
| Other (none recorded) | — | one tick ÷ exit price | as a market order |

The average true range is the mean of max(high, previous close) − min(low, previous close),
divided by the previous close, over the in-sample bars (SPY 2017–2026: 1.503%, so stops pay
0.0752%; IEF: 0.516%, so 0.0258%). The tick is the security's. Everything is estimated in-sample,
before the out-of-sample bars the bootstrap judges.

A profit-target fill is not certain when the bar only touches the target. Among the accepted
strategies' target exits filled at the target price, the bar went beyond it by less than one tick
in 0.5% (SPY, 5 of 1038), 2.9% (IEF, 3 of 104) and 1.8% (IEF with same-day exits, 1 of 56). The
model has no allowance for these.

**One model everywhere it applies:**

- The trade-level and bar-level bootstrap returns are net of it (BacktestingStage), and so the
  advisory stages and the bar bootstrap use the same costs as the trade bootstrap.
- **Single-strategy hurdle (advisory):** trades per year × the mean round-trip cost of the
  strategy's own trades under the model. The bootstrap lower bound is already net of one round of
  costs, so this asks it to cover them a second time: a cost-stress margin, logged and used by
  the advisory stages only.
- **Meta-strategy:** its trade and bar returns are net of the model. Its gates require the
  annualized lower bound to exceed the risk-free rate plus the premium (3% + 5% = 8% by default),
  and, as the stress gate, to exceed that plus trades per year × the mean round-trip cost
  (twice the model's costs in all). The 1.5× buffer, the Qn stresses and MicroTargetSlippage are
  gone.
- **palholdinganalysis:** its out-of-sample paired return series (baseline and candidate holding
  periods) are net of the same model, estimated from the same in-sample bars.
- **EDGE is reported, not used:** the bootstrap log shows the in-sample EDGE estimate next to the
  model, as a check on markets where it is reliable (spreads of 0.10% or more).

The earlier model stays as an option: `costModel` `fixed` charges `costPerSidePercent` (default
0.10) on every side, profit targets exempt, now on the bar-level returns too.

**Where costs are not applied (unchanged):** the permutation tests, which rank a strategy against
its own runs on permuted data on gross returns; palsearch; and palsetup's reports, which show the
spread estimates.

**Effect** (SPY 2017–2026 and IEF, bootstrap stage on the permutation survivors; accepted
strategies, then their exits by type: target / stop / time):

| Costs | SPY | IEF | IEF, same-day exits |
|---|---|---|---|
| 0.10% per side, targets exempt (before) | 71: 694 / 97 / 55 | 2: 18 / 3 / 3 | 1: 9 / 1 / 2 |
| half the in-sample EDGE per side | 38: 385 / 43 / 27 | 7: 58 / 11 / 4 | 4: 33 / 5 / 4 |
| one tick on every side | 124: 1141 / 198 / 99 | 12 | 7 |
| none | 133 | 12: 111 / 27 / 7 | 8 |
| **by exit type, stops 5% of ATR (this model)** | **111: 1038 / 175 / 93** | **11: 104 / 25 / 7** | **7: 56 / 10 / 6** |
| by exit type, stops 10% of ATR | 95: 903 / 142 / 76 | 9: 74 / 14 / 6 | 6: 49 / 9 / 5 |

All survivors' exits: SPY 3984 / 1613 / 449; IEF 440 / 202 / 24; IEF with same-day exits
438 / 203 / 20. Stops are 27–31% of the survivors' exits but 13–18% of the accepted
strategies' under this model: the stop allowance is what separates the by-exit-type rows.

Meta-strategy gates, annualized geometric lower bound against the hurdles (pyramid levels 0 / 3).
Before: gross returns, base = max(RF + premium, cost-based), second gate median + 1·Qn. After:
net returns, base = RF + premium (8%), stress = base + trades per year × mean round trip.

| Run | Before (tick/ATR survivors): LB vs base | After, tick/ATR: LB vs base / stress | After, fixed 0.10%: LB vs base / stress |
|---|---|---|---|
| SPY 2017–2026 | 36.7% vs 14.4% / 59.8% vs 24.5%: pass | 35.9% vs 8% / 8.70%; 58.4% vs 8% / 9.16%: pass | 24.2% vs 8% / 12.6%; 36.3% vs 8% / 15.7%: pass |
| IEF | 3.7% / 4.9% vs 8%: fail | 3.4% / 4.5% vs 8% / 8.44–8.53%: fail | 0.83% vs 8% / 8.79%: fail |
| IEF, same-day exits | 3.3% / 3.6% vs 8%: fail | 3.2% / 3.4% vs 8% / 8.25–8.27%: fail | 0.02% vs 8% / 8.44%: fail |

Netting the costs lowers the lower bounds by 0.4–1.2 points (tick/ATR); the hurdle no longer
scales with an assumed 0.10% side cost, so SPY's falls from 14–25% to 8.7–9.2%. No verdict changes.

### 9.8 The bootstrap gates and the profit factor statistic (measured; no change)

The single-strategy bootstrap stage has three vetoes, in order: the per-period GeoMean lower
bound > 0, the profit factor lower bound ≥ 1.0, and the bootstrap median PF ≥ 1.10. On the
trade-level path all three are computed from each trade's log bars, log(max(1 + r, 1e-8)), with
trades as the IID resampling unit. The PF statistic (`LogProfitFactorFromLogBarsStat_LogPF_Custom`,
`kPFBootstrapPriorStrength` = 0.01) flattens a resample into its bars:
PF = W / (L + 0.01 · fade · W), where W and L are the sums of the positive and |negative| log bars.

**Same event per resample.** Bar PF > 1, trade PF > 1 and GeoMean > 0 all mean Σ log bars > 0
(a trade's log return is the sum of its bars'). The prior makes PF slightly stricter: PF > 1 needs
W − L > 0.01 · fade · W.

**Why the PF lower bound binds.** The two bootstraps draw different resamples (separate seed
streams), so the event is the same in distribution, not draw by draw. BCa estimates its bias and
acceleration per statistic. In every strategy that fails only the PF bound, PF's acceleration is
more negative than GeoMean's (e.g. −0.072 against −0.046), which moves the PF bound lower. With the
percentile method the two would coincide up to the prior. The median ≥ 1.10 gate never acted alone.

Round 1 of the 10 bootstrap rounds (the only round that logs per-strategy values), tick/ATR costs,
on the permutation survivors:

| Run | Accepted (10/10 rounds) | Fail only PF LB | Fail only median ≥ 1.10 | Fail only GeoMean LB | Fail before the gates |
|---|---|---|---|---|---|
| SPY 2017–2026, bar PF (current) | 111 | 29 | 0 | 0 | 5 |
| SPY 2017–2026, trade PF | 90 | 42 | 0 | 0 | 16 |
| IEF, bar PF | 11 | 1 | 0 | 0 | 4 |
| IEF, trade PF | 7 | 2 | 0 | 0 | 3 |
| IEF same-day exits, bar PF | 7 | 0 | 0 | 0 | 4 |
| IEF same-day exits, trade PF | 5 | 0 | 0 | 0 | 3 |

"Trade PF" collapses each trade to its total log return before the statistic, so N and the loss
count are trades.

**Decision: keep bar PF and the three gates as they are.** Trade PF was not adopted because it does
not carry more information about profitability: the PF > 1 event is the same. Its lower counts come
from the cap. With about ten trades, many resamples have no losing trade and sit at PF = 1/0.01 =
100. That concentrates the bootstrap distribution, and BCa fails more often: on SPY the tournament
could not produce an interval for 14 strategies, against 3 with bar PF.

### 9.9 Meta-strategy annualization: observations per year (done)

**Principle.** A meta-strategy gate bootstraps a per-observation statistic (the geometric mean
return per observation) and compounds its bounds to a year. The exponent is the number of
observations the gate's series has per year: observations in the series ÷ back-test years
(`computeObservationAnnualizationFactor`, years from `BackTester::getBacktestDurationYears`). Counting
observations stays correct with overlapping and pyramided positions, where trades per year × a
holding period does not.

| Gate | Series bootstrapped | One observation is |
|---|---|---|
| Regular BCa (gate 2) | closed trades' per-bar net returns | a position-bar |
| Multi-split (gate 4) | the same, in slices | a position-bar |
| Regime mix (gate 5) | closed position-bars with dates | a position-bar |
| Selection-aware (gate 3) | date-aligned average of the surviving components | a bar on which a component is in the market |
| Block-length sensitivity (diagnostic) | all position-bars of the level, open positions included | a position-bar |

A position-bar is one bar of one open position: a bar held by three pyramided positions is three
observations. The selection-aware series is built from the survivors, not the pyramided strategy,
so its factor is the same at every pyramid level. The hurdles do not use the factor (base = RF +
premium; stress = base + trades per year × mean round trip). The factor is clamped to at least 1.

Before: every gate used max(1, trades per year × median holding bars). For position-bars the new
factor equals trades per year × mean holding bars to within 1% (trades per year also counts open
positions); the change is mostly median → mean, and it changes the selection-aware factor, which
was never a property of its series.

**Pyramiding.** Compounding position-bars treats each pyramided position as a full-capital
observation: level 3 assumes up to four times the exposure. The run log and the performance
report state this for levels 1–3. The owner uses neither margin nor pyramiding, so **level 0 is
the decisive level**.

**Measurements** (tick/ATR costs; base hurdle 8% throughout). Factor = position-bars per year /
selection-aware bars per year. LB = annualized geometric lower bound (%); regime mix = share of
mixes passing. A level passes only if all four gates pass.

Before (median hold):

| Run | Level | Factor | Stress | Regular LB | Multi-split LB | Selection-aware LB | Regime mix | Verdict |
|---|---|---|---|---|---|---|---|---|
| SPY 2017–2026 | 0 | 144 / 144 | 8.70 | 35.9 | 34.7 | 32.6 | 100% | pass |
| SPY 2017–2026 | 3 | 245 / 245 | 9.16 | 58.4 | 52.5 | 61.6 | 100% | pass |
| SPY 2021–2025 | 0 | 49 / 49 | 8.30 | 9.4 | **7.9** | 10.5 | 50% | **fail** |
| SPY 2021–2025 | 1–3 | 57 / 57 | 8.33 | 11.1 | **7.8** | 12.3 | 100% | **fail** |
| IEF | 0 | 54 / 54 | 8.44 | 3.4 | 1.8 | 4.2 | 0% | fail |
| IEF | 2–3 | 66 / 66 | 8.53 | 4.5 | 1.9 | 5.1 | 0% | fail |
| IEF, same-day exits | 0 | 35 / 35 | 8.25 | 3.2 | 2.2 | 3.1 | 0% | fail |
| IEF, same-day exits | 1–3 | 38 / 38 | 8.27 | 3.4 | 2.6 | 3.4 | 0% | fail |

After (observations per year):

| Run | Level | Factor | Stress | Regular LB | Multi-split LB | Selection-aware LB | Regime mix | Verdict |
|---|---|---|---|---|---|---|---|---|
| SPY 2017–2026 | 0 | 172 / 202 | 8.70 | 44.2 | 42.7 | 48.4 | 100% | pass |
| SPY 2017–2026 | 3 | 325 / 202 | 9.16 | 84.1 | 75.4 | 48.4 | 100% | pass |
| SPY 2021–2025 | 0 | 85 / 91 | 8.30 | 16.8 | 14.1 | 20.3 | 100% | **pass** |
| SPY 2021–2025 | 1–3 | 101 / 91 | 8.33 | 20.5 | 14.3 | 20.3 | 100% | **pass** |
| IEF | 0 | 90 / 100 | 8.44 | 5.7 | 3.0 | 7.8 | 0% | fail |
| IEF | 2–3 | 111 / 100 | 8.53 | 7.7 | 3.2 | 7.7 | 33% | fail |
| IEF, same-day exits | 0 | 54 / 57 | 8.25 | 4.9 | 3.5 | 5.1 | 0% | fail |
| IEF, same-day exits | 1–3 | 59 / 57 | 8.27 | 5.4 | 4.1 | 5.1 | 0% | fail |

SPY 2021–2025 is the reference run `SPY_Search_Dec_06_2026_2322` (in-sample to 2020-12-31,
out-of-sample to 2025-12-05, 176 permutation survivors, 15 accepted). Its multi-split bound was
below the stress hurdle with the median-hold factor and is above it with the observation count;
it is the only verdict that changes. Single-strategy accept counts are unchanged
(SPY 111, SPY 2021–2025 15, IEF 11, IEF same-day 7).

### 9.10 Meta-strategy verdict: level 0 decides; a skipped gate is not a pass (done)

**Level 0 decides.** The meta-strategy's verdict, its recommendation and its position sizing
come from pyramid level 0 alone. Levels 1–3 are analyzed and reported for information, labeled
"information only" in the run log and the performance report; nothing ranks the levels.
`didMetaStrategyPass()` is level 0's verdict. (Before, three rules picked a "best" passing level
and could disagree: MAR then margin then lower bound for the stored result, the highest lower
bound for the report file, and a `max_element` whose comparator was not a strict weak ordering
for the summary and the sizing.)

**Verdicts.** Each gate is PASS, FAIL or SKIP (it could not run, with the reason). A level is

| Gates | Verdict |
|---|---|
| all PASS | PASS |
| any FAIL | FAIL (a failure outweighs a skip; the reason names both) |
| no FAIL, any SKIP | INSUFFICIENT DATA — not a pass, with the reason |

A level with fewer than 2 returns or fewer than 2 closed trades is INSUFFICIENT DATA without
running its gates (the trade-level bootstrap needs two trades; before, it threw and the whole
meta analysis was abandoned). Skips: the selection-aware gate without component series; the
multi-split gate on a series too short to slice; the regime-mix gate with too little data, a
zero close, or fewer than two volatility regimes.

**Hurdles.** Every gate requires its bound to clear both the base and the stress hurdle (§9.7).
The regime-mix gate now compares each mix, and its median over the hurdle, with the larger of the
two; the block-length sensitivity check uses both.

**Selection-aware bound once.** Its series is built from the survivors and does not depend on the
pyramid level, so it is computed at level 0 and reused; each level compares it with its own
hurdles.

**Effect** (SPY 2017–2026, SPY 2021–2025, IEF, IEF same-day exits): level-0 verdicts unchanged
(pass, pass, fail, fail), no gate skipped. Every level-0 bound is unchanged; the regime-mix median
over the hurdle falls by the stress − base gap (70, 30, 44, 25 bp).

### 9.11 Meta-strategy: no winsorizing, a trade-level regime-mix gate, what the selection-aware gate does (done)

**No winsorizing.** Every geometric mean of the meta-strategy analysis (the point estimate, the
regular gate, the multi-split slices, the regime-mix gate and the selection-aware gate) is taken
without winsorizing, as in the single-strategy stage. The library statistics winsorize by
default, and on the meta's position-bars (n > 100) that clipped about 2% of the values per tail
on every series: a fixed trim, not a small-sample guard, whose direction depended on which tail
was heavier. `MetaGeoMean.h` builds the meta's statistics; `RegimeMixStressRunner` and
`MetaSelectionBootstrap` take a `winsorize` constructor argument (default on, so the
single-strategy regime-mix stage is unchanged).

**Trade-level regime-mix gate** (trade-level mode). Each closed trade is labeled with the
volatility regime (OOS volatility terciles, as before) of its entry date. For each of the same
six mixes, a BCa bootstrap draws whole trades within regimes in the mix's proportions (largest
remainder) and bounds the geometric mean of the drawn trades' position-bars, annualized by
closed position-bars per year (§9.9). A mix passes when its bound clears the higher of the base
and stress hurdles; the gate passes when at least 50% of the mixes do. There is one runner and no
50 bp forgiveness (the forgiveness arbitrated between the stationary and fixed-block bar runners,
which are gone). No bar of one trade is joined to a bar of another, which the bar-level gate did.

- **Thin regimes.** If any regime the out-of-sample period visits has fewer than 10 trades, the
  gate is SKIP with the reason (so level 0 is INSUFFICIENT DATA, §9.10). The regime is not
  dropped, since dropping it would remove the stress the mixes put on it.
- **Independence.** Resampling trades one at a time assumes they are independent. That holds at
  level 0, which holds one position at a time; at pyramided levels positions overlap and are
  correlated, so the gate there understates the spread. Levels 1–3 are information only (§9.10).
- **Block-length sensitivity check.** It varied the bar bootstrap's block length; trade-level mode
  has no block length, and it no longer runs there.
- Bar-level mode keeps the bar-level regime-mix gate and the sensitivity check, without
  winsorizing.

**What the selection-aware gate does.** Kept as it is for now. It backtests each surviving
strategy on its own over the out-of-sample period, takes the bars on which any survivor is in
the market, averages the survivors present on each bar, and resamples those dates with one shared
stationary block path (so concurrent bars stay together), giving a percentile lower bound of the
geometric mean. It rebuilds this component average in each replicate but does **not** redo the
selection of the survivors, so it does not correct for having selected them on the out-of-sample
data; its name overstates it. It also ignores the meta-strategy's own construction (one position
at a time, both sides skipped when long and short fire together, pyramiding), which is why it is
the same at every level.

**Effect** (level 0; today = master before this change, branch = this change):

| Run | Regular LB | Multi-split LB | Selection-aware LB | Regime mix (median over hurdle; lowest mix) | Verdict |
|---|---|---|---|---|---|
| SPY 2017–2026 (hurdle 8.70) | 44.22 → 48.10 | 42.72 → 47.25 | 48.4 → 51.6 | bar 3664 bp → trade 4652 bp; 44.05 | PASS → PASS |
| SPY 2021–2025 (8.30) | 16.82 → 17.41 | 14.09 → 13.87 | 20.3 → 20.7 | 719 → 949 bp; 13.07 | PASS → PASS |
| IEF (8.44) | 5.66 → 5.89 | 3.03 → 3.05 | 7.8 → 7.9 | −267 → −192 bp; 5.47 | FAIL → FAIL |
| IEF same-day exits (8.25) | 4.92 → 4.73 | 3.48 → 3.62 | 5.1 → 5.2 | −369 → −311 bp; 4.29 | FAIL → FAIL |

No gate skipped: the thinnest regime had 17 trades (IEF same-day exits). The lowest trade-level
mix is HighVolFav in all four runs.

### 9.12 Selection optimism of the level-0 meta-strategy (reported, not a gate) (done)

The final selection stage picks some of the permutation survivors on the out-of-sample data, and
the meta-strategy is built from those picks and evaluated on the same data. The selection-aware
gate does not account for this (§9.11). The meta-strategy analysis now estimates how much the
selection flatters level 0 and reports it; it is not a gate and changes no verdict.

**Estimate** (`MetaSelectionOptimism.h`; Efron's bootstrap estimate of optimism):

- **Candidates:** the permutation survivors, each backtested alone over the out-of-sample period
  (its closed trades, net of the cost model).
- **Replicates:** 500. Each draws as many 3-month calendar blocks as the period has, with
  replacement, and lays them end to end; a candidate keeps its whole trades that enter in a drawn
  block, moved with the block, so trades stay whole and concurrent trades stay together. Seeded
  from the meta-strategy's stream (site `SELECTION_OPTIMISM`).
- **Selection:** each replicate keeps the real accepted count, ranked by a fixed statistic: the
  95% normal-approximation lower bound of the mean log trade return (mean − 1.645·sd/√n), among
  candidates with at least 5 trades and profit factor > 1. No per-run tuning.
- **Level-0 merge:** one position at a time, flat from the day after an exit; the first pattern
  (candidate order) wins on a day several enter; when a long and a short enter the same day the
  meta stands aside.
- **Optimism** of a replicate: the selected meta's annualized geometric mean on the replicate
  minus the same meta's on the original data, annualized over the back-test years
  (exp(Σ log growth / years) − 1, the same compounding as the level-0 bound). The figure is the
  mean over replicates, with its spread; the **corrected level-0 bound** is the reported level-0
  lower bound minus the mean optimism, shown next to the higher of the base and stress hurdles.
- **A lower limit.** The permutation stage's own selection is not repeated, and the fixed
  statistic is simpler than the real gates, so the figure is a lower limit on the selection bias.

Reported in the run log after the level analyses and in the meta-strategy report file
(`writeSelectionOptimism`). Without permutation survivors (e.g. another caller of
`analyzeMetaStrategy`) it reads "Not estimated" with the reason.

**Scratch checks that led to the design** (out-of-sample trades dumped from a scratch build):

- The merge reproduces the real level-0 meta: 434 of 442 trades (SPY 2017–2026), 119 of 119
  (SPY 2021–2025), 90 of 91 (IEF), 58 of 59 (IEF same-day exits); annualized geometric means
  within 0.6 points. Treating the exit day as flat matched much worse (e.g. 379 of 442).
- With the accepted set held fixed (no reselection) the optimism is within ±0.5 points of zero on
  three runs and −0.9 points on SPY 2017–2026 (3-month blocks): the resampling itself adds no
  material bias.
- 1-month and 3-month blocks gave similar figures (within 0.4 points). A selection rule with a
  threshold instead of a fixed count selected 1.5–2 times as many candidates per replicate as on
  the data (and gave up to twice the optimism); the fixed count avoids that.

**Measured** (500 replicates, 3-month blocks; optimism and bounds in annualized points):

| Run | Candidates (trades) | Accepted | Level-0 LB | Optimism mean (sd) | 5% / 50% / 95% | Corrected LB | Hurdle |
|---|---|---|---|---|---|---|---|
| SPY 2017–2026 | 560 (6046) | 111 | 48.10 | 28.49 (10.71) | 13.17 / 27.39 / 48.36 | 19.61 | 8.70 (above) |
| SPY 2021–2025 | 176 (1759) | 15 | 17.41 | 10.90 (4.05) | 4.73 / 10.60 / 17.57 | 6.51 | 8.30 (below) |
| IEF | 65 (666) | 11 | 5.89 | 4.43 (1.80) | 1.90 / 4.26 / 7.60 | 1.46 | 8.44 (below) |
| IEF same-day exits | 67 (661) | 7 | 4.73 | 3.06 (1.18) | 1.37 / 2.91 / 5.16 | 1.67 | 8.25 (below) |

The scratch implementation of the same estimate gave 28.40, 11.43, 4.48 and 3.00 points (standard
errors of the mean 0.43, 0.18, 0.09, 0.05), so the C++ figures reproduce it within Monte Carlo
error (SPY 2021–2025 at about two standard errors). SPY 2021–2025 passes the gates but its
corrected bound is below its hurdle: the reported bound does not survive the final selection's
optimism. SPY 2017–2026 does.

Cost: the candidates' backtests run on the thread pool; SPY 2017–2026 (560 candidates) took 139 s
against 137 s without the estimate.
