#!/bin/bash
# palsetup golden test: runs palsetup on fixed data with fixed answers and checks every output
# file against a SHA-256 manifest. The manifests were made with palsetup before it became a thin
# wrapper over libs/palsetup (DESIGN.md 9.1, step 9a), so this fails if the library changes any
# output byte.
#
#   golden_test.sh PALSETUP DATASET_DIR MANIFEST_DIR [--update]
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
bin=$1; data=$2; manifests=$3; update=${4:-}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
status=0

# name | data file | file type | answers | options
# answers: ticker, timeframe, [minutes], IS%, OOS%, reserved% (a date split asks only for the reserve,
# and not at all with --oos-end), holding period
cases=(
  "QQQ|QQQ.txt|5|\n\n60\n30\n10\n\n|"
  "SSO_Hourly|SSO_Hourly.txt|3|\nI\n60\n70\n30\n0\n2\n|"
  "QQQ_dates|QQQ.txt|5|\n\n\n|--is-start 20211001 --is-end 20231231 --oos-end 20241231 --min-is-bars 500"
  "SSO_Hourly_dates|SSO_Hourly.txt|3|\nI\n60\n20\n2\n|--is-end 20120507T150000 --min-is-bars 100 --min-oos-bars 50"
)

for c in "${cases[@]}"; do
  IFS='|' read -r name file type answers options <<< "$c"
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
done
exit $status
