#!/bin/bash
# palsetup golden test: runs palsetup on fixed data with fixed answers and checks every output
# file against a SHA-256 manifest. The manifests were made with palsetup before it became a thin
# wrapper over libs/palsetup (DESIGN.md 9.1, step 9a), so this fails if the library changes any
# output byte.
#
#   golden_test.sh PALSETUP DATASET_DIR MANIFEST_DIR [--update] [--palsearch PALSEARCH CATALOG]
#
# With --palsearch, each case is also run as `palsearch --setup` with the same request (step 9d):
# every validation file it writes must equal palsetup's (same path, same SHA-256 in the manifest),
# every validation file palsetup writes must be there, and its settings file must equal palsetup's
# except for "program" and its "search" and "exits" sections; "exits" must hold palsearch's default
# search exit rules, PAL's (same-day exits, no holding period), and palsetup's settings file has none. It also writes <SYM>_IR.txt (the export) in the
# Risk_Reward_1_1 directory and no PAL_Files; its "validationFiles" section names that file for the
# 1.0 multiple and otherwise equals palsetup's.
#
# stdout is compared too (golden/NAME.stdout), with the dataset directory replaced by <DATASET>:
# it prints numbers no output file holds (bar counts, clean-start date, zero-spread diagnostic, ...).
#
# <SYM>_settings.json is compared as text (golden/NAME.settings.json), with the program version, the
# git description and the dataset directory replaced by placeholders, since those change with every
# build or checkout.
#
# --update rewrites the manifests, stdout and settings files (only after an intended, reviewed change).
set -u
bin=$1; data=$2; manifests=$3; shift 3
update=""; palsearch=""; catalog=""
while [ $# -gt 0 ]; do
  case "$1" in
    --update) update=--update; shift ;;
    --palsearch) palsearch=$2; catalog=$3; shift 3 ;;
    *) echo "unknown argument $1"; exit 2 ;;
  esac
done
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
status=0

# name | data file | file type | answers | options | palsearch --setup options for the same request
# answers: ticker, timeframe, [minutes], IS%, OOS%, reserved% (a date split asks only for the reserve,
# and not at all with --oos-end), holding period
intraday="--format tradestation --timeframe Intraday --intraday-minutes 60 --holding-period 2"
cases=(
  "QQQ|QQQ.txt|5|\n\n60\n30\n10\n\n||--split 60,30,10"
  "SSO_Hourly|SSO_Hourly.txt|3|\nI\n60\n70\n30\n0\n2\n||$intraday --split 70,30,0"
  "QQQ_dates|QQQ.txt|5|\n\n\n|--is-start 20211001 --is-end 20231231 --oos-end 20241231 --min-is-bars 500|--is-start 20211001 --is-end 20231231 --oos-end 20241231 --min-is-bars 500"
  "SSO_Hourly_dates|SSO_Hourly.txt|3|\nI\n60\n20\n2\n|--is-end 20120507T150000 --min-is-bars 100 --min-oos-bars 50|$intraday --is-end 20120507T150000 --reserve 20 --min-is-bars 100 --min-oos-bars 50"
)

for c in "${cases[@]}"; do
  IFS='|' read -r name file type answers options searchOptions <<< "$c"
  dir="$work/$name"
  mkdir -p "$dir"
  if ! (cd "$dir" && printf "$answers" | "$bin" $options "$data/$file" "$type" > stdout.txt 2>&1); then
    echo "FAIL $name: palsetup exited with an error"; sed 's/^/  /' "$dir/stdout.txt" | tail -20
    status=1; continue
  fi
  actual="$work/$name.sha256"
  (cd "$dir" && find . -type f ! -name stdout.txt ! -name '*_settings.json' -print0 | sort -z | xargs -0 sha256sum) > "$actual"
  stdout="$work/$name.stdout"
  sed "s|$data/|<DATASET>/|g" "$dir/stdout.txt" > "$stdout"
  settings="$work/$name.settings.json"
  found=$(find "$dir" -name '*_settings.json')
  if [ -n "$found" ]; then
    sed -e "s|$data/|<DATASET>/|g" \
        -e 's|^\(  *"version": \)".*"|\1"<VERSION>"|' \
        -e 's|^\(  *"git": \)".*"|\1"<GIT>"|' "$found" > "$settings"
  else
    echo "(no settings file written)" > "$settings"
  fi
  if [ "$update" = "--update" ]; then
    cp "$actual" "$manifests/$name.sha256"; cp "$stdout" "$manifests/$name.stdout"
    cp "$settings" "$manifests/$name.settings.json"
    echo "updated $manifests/$name.sha256, $name.stdout and $name.settings.json"
    continue
  fi
  if diff -u "$manifests/$name.sha256" "$actual" > "$work/$name.diff"; then
    echo "ok   $name: $(wc -l < "$actual") files identical"
  else
    echo "FAIL $name: output files differ from the manifest (lines starting - expected, + actual):"
    sed 's/^/  /' "$work/$name.diff"; status=1
  fi
  if diff -u "$manifests/$name.settings.json" "$settings" > "$work/$name.settings.diff"; then
    echo "ok   $name: settings file identical"
  else
    echo "FAIL $name: settings file differs (lines starting - expected, + actual):"
    sed 's/^/  /' "$work/$name.settings.diff"; status=1
  fi
  if diff -u "$manifests/$name.stdout" "$stdout" > "$work/$name.stdout.diff"; then
    echo "ok   $name: stdout identical"
  else
    echo "FAIL $name: stdout differs (lines starting - expected, + actual):"
    sed 's/^/  /' "$work/$name.stdout.diff"; status=1
  fi

  # The same request through palsearch --setup.
  [ -n "$palsearch" ] || continue
  sdir="$work/$name.palsearch"
  mkdir -p "$sdir"
  if ! (cd "$sdir" && "$palsearch" --setup --data "$data/$file" --catalog "$catalog" $searchOptions \
          --single-threaded > stdout.txt 2>&1 < /dev/null); then
    echo "FAIL $name (palsearch): exited with an error"; tail -20 "$sdir/stdout.txt" | sed 's/^/  /'
    status=1; continue
  fi
  (cd "$sdir" && find . -type f ! -name stdout.txt ! -name '*_settings.json' ! -name '*_IR.txt' -print0 \
     | sort -z | xargs -0 sha256sum) > "$work/$name.palsearch.sha256"
  grep '/Validation_Files/' "$manifests/$name.sha256" > "$work/$name.validation.sha256"
  if diff -u "$work/$name.validation.sha256" "$work/$name.palsearch.sha256" > "$work/$name.ps.diff"; then
    echo "ok   $name (palsearch): $(wc -l < "$work/$name.palsearch.sha256") validation files identical to palsetup's"
  else
    echo "FAIL $name (palsearch): validation files differ from palsetup's (- palsetup, + palsearch):"
    sed 's/^/  /' "$work/$name.ps.diff"; status=1
  fi
  ir=$(find "$sdir" -name '*_IR.txt')
  pal=$(find "$sdir" -type d -name PAL_Files)
  if [ -n "$pal" ] || [ "$(echo "$ir" | grep -c Risk_Reward_1_1/)" != 1 ]; then
    echo "FAIL $name (palsearch): expected one <SYM>_IR.txt in Risk_Reward_1_1 and no PAL_Files; got: $ir $pal"
    status=1
  fi
  if python3 - "$(find "$dir" -name '*_settings.json')" "$(find "$sdir" -name '*_settings.json')" <<'PY'
import json, sys
a, b = (json.load(open(f)) for f in sys.argv[1:3])
exits = b.pop("exits", None)
if "exits" in a or exits != {"sameDayExits": True, "maxHoldingBarsLong": 0, "maxHoldingBarsShort": 0}:
    print("  exits section: palsetup", a.get("exits"), "palsearch", exits)
    sys.exit(1)
ir = [(v["multiple"], v.pop("irFile")) for v in b.get("validationFiles", {}).get("targetMultiples", [])
      if "irFile" in v]
if ir != [("1.0", b["data"]["symbol"] + "_IR.txt")]:
    print("  validationFiles: expected the IR file for the 1.0 multiple only; got", ir)
    sys.exit(1)
for d in (a, b):
    d.pop("program"); d.pop("search", None)
sys.exit(0 if a == b else 1)
PY
  then
    echo "ok   $name (palsearch): settings file equals palsetup's (program, search and exits aside)"
  else
    echo "FAIL $name (palsearch): settings file differs from palsetup's"; status=1
  fi
done
exit $status
