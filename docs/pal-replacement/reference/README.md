# Reference implementation (Python)

Executable specification of Price Action Lab behaviour. See `../DESIGN.md`.
Requires Python 3.8+ and NumPy.

```bash
cd reference
# 1. Simulator + Index Date check against PAL exports
python3 verify_export.py ../fixtures/DIA_IS.txt ../fixtures/DIA_IR_1_1_Delay5.txt        # 12060/12060, 11817/12060
python3 verify_export.py ../fixtures/UNG_IS.txt ../fixtures/UNG_Patterns_1_1_Delay5.txt  # 6240/6240,  5750/6240

# 2. Extend the template catalog: ADDITIVE, pass only new exports or a directory
python3 build_catalog.py pal_template_catalog.json ~/pal_exports/            # every *.txt in the directory
python3 build_catalog.py pal_template_catalog.json /path/to/QQQ_export.txt   # or individual files
#    exports already recorded in the catalog are skipped (matched by file name);
#    .txt files without PAL patterns (e.g. price data) are skipped;
#    a conflicting export is reported and the catalog is left unchanged (exit 1);
#    --rebuild starts from scratch using only the files/directories listed

# 3. Regenerate patterns and compare with PAL (T/S from the palsetup files in ../fixtures)
python3 regen.py ../fixtures/DIA_IS.txt ../fixtures/DIA_IR_1_1_Delay5.txt pal_template_catalog.json L 1.08202 1.394308
python3 regen.py ../fixtures/DIA_IS.txt ../fixtures/DIA_IR_1_1_Delay5.txt pal_template_catalog.json S 1.197429 1.211169
python3 regen.py ../fixtures/UNG_IS.txt ../fixtures/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json L 2.9257312 3.323406 --min-trades 10
python3 regen.py ../fixtures/UNG_IS.txt ../fixtures/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json S 2.9244484 3.4026765 --min-trades 10
# add --out FILE to write the generated patterns in PAL export format
# add --window 0 to draw candidates from the entire in-sample history (production default, DESIGN.md 5.10)
# add --modes Close[,HighLow,Mixed,OpenClose] to restrict the catalog and the PAL comparison to search modes
# ../fixtures/reference_output/regenerate.sh writes the Close-mode outputs the C++ golden tests use
```

| File | Contents |
|---|---|
| `pal_ref.py` | OHLC loader, export parser and writer, strict chain evaluation, `OutcomeTable`, delay-aware simulator, profitability threshold, ranking-signature generator, delay policy, search-mode classification |
| `verify_export.py` | Acceptance checks 2 and 3 (DESIGN.md §6) |
| `regen.py` | Reference generator vs PAL comparison (checks 6 and 7); search settings as options |
| `build_catalog.py` | Additive catalog recovery from PAL exports; accepts PAL's per-mode and global Index numbering (stores per-mode); per-mode coverage vs PAL's 545 Deep templates; skips already-included exports; refuses to write on conflicts |
| `pal_template_catalog.json` | 520 of 545 templates recovered from 24 exports, keyed by (mode, per-mode Index) |
