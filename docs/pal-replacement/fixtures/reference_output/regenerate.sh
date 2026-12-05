#!/usr/bin/env bash
# Regenerates the Python reference generator's output used by the C++ golden tests
# (libs/palsearch/test/ReferenceGeneratorTest.cpp, DESIGN.md 9 step 4).
# Target, stop and minimum trades are those in ../../reference/README.md (palsetup values).
# Run from anywhere; writes into this directory. Prints the tested/eligible counts the tests check.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
cd "$here/../../reference"
fx=../fixtures
run() {  # name data export side target stop [options...]
  local name=$1; shift
  echo "== $name"
  python3 regen.py "$@" --out "$here/$name.txt" | head -1
}
run DIA_Close_L_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt template_catalog.json L 1.08202 1.394308 --modes Close
run DIA_Close_S_w500  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt template_catalog.json S 1.197429 1.211169 --modes Close
run DIA_Close_L_full  $fx/DIA_IS.txt $fx/DIA_IR_1_1_Delay5.txt template_catalog.json L 1.08202 1.394308 --modes Close --window 0
run UNG_Close_L_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt template_catalog.json L 2.9257312 3.323406 --modes Close --min-trades 10
run UNG_Close_S_w500  $fx/UNG_IS.txt $fx/UNG_Patterns_1_1_Delay5.txt template_catalog.json S 2.9244484 3.4026765 --modes Close --min-trades 10
