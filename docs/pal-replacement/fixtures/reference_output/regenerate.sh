#!/usr/bin/env bash
# Regenerates the Python reference generator's output used by the C++ golden tests
# (libs/palsearch/test/ReferenceGeneratorTest.cpp: DESIGN.md 9 step 4, Close mode, plain text;
#  libs/palsearch/test/FullCatalogTest.cpp: step 5 / acceptance test 6, all modes, gzipped).
# Target, stop and minimum trades are those in ../../reference/README.md (palsetup values).
# Run from anywhere; writes into this directory. Prints the tested/eligible counts the tests check.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cd "$here/../../reference"
fx=../fixtures

# Fingerprint of the catalog these outputs were generated from (FNV-1a 64 of the file's bytes).
# ReferenceGeneratorTest.cpp recomputes it and fails if the catalog has changed since.
python3 - pal_template_catalog.json > "$here/catalog_fingerprint.txt" <<'PY'
import sys
h = 0xcbf29ce484222325
for b in open(sys.argv[1], 'rb').read():
    h = ((h ^ b) * 0x100000001b3) & 0xFFFFFFFFFFFFFFFF
print(f"{h:016x}")
PY
run() {  # name data export side target stop [options...]
  local name=$1; shift
  echo "== $name"
  python3 regen.py "$@" --out "$here/$name.txt" | head -1
}
run_gz() {  # as run, but writes name.txt.gz (gzip -n: no name or time stamp, so reproducible)
  local name=$1; shift
  local tmp
  tmp="$(mktemp)"
  echo "== $name"
  python3 regen.py "$@" --out "$tmp" | head -1
  gzip -9 -n -c "$tmp" > "$here/$name.txt.gz"
  rm -f "$tmp"
}
run DIA_Close_L_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json L 1.08202 1.394308 --modes Close
run DIA_Close_S_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json S 1.197429 1.211169 --modes Close
run DIA_Close_L_full  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json L 1.08202 1.394308 --modes Close --window 0
run DIA_Close_S_full  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json S 1.197429 1.211169 --modes Close --window 0
run UNG_Close_L_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json L 2.9257312 3.323406 --modes Close --min-trades 10
run UNG_Close_S_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json S 2.9244484 3.4026765 --modes Close --min-trades 10
run UNG_Close_L_full  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json L 2.9257312 3.323406 --modes Close --min-trades 10 --window 0
run UNG_Close_S_full  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json S 2.9244484 3.4026765 --modes Close --min-trades 10 --window 0

# All search modes, 500-bar window (PAL-compatible): acceptance test 6.
run_gz DIA_All_L_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json L 1.08202 1.394308
run_gz DIA_All_S_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt pal_template_catalog.json S 1.197429 1.211169
run_gz UNG_All_L_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json L 2.9257312 3.323406 --min-trades 10
run_gz UNG_All_S_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt pal_template_catalog.json S 2.9244484 3.4026765 --min-trades 10
