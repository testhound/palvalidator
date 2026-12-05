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
# --update rewrites the manifests and stdout files (only after an intended, reviewed change).
set -u
bin=$1; data=$2; manifests=$3; update=${4:-}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
status=0

# name | data file | file type | answers (ticker, timeframe, [minutes], IS%, OOS%, reserved%, holding)
cases=(
  "QQQ|QQQ.txt|5|\n\n60\n30\n10\n\n"
  "SSO_Hourly|SSO_Hourly.txt|3|\nI\n60\n70\n30\n0\n2\n"
)

for c in "${cases[@]}"; do
  IFS='|' read -r name file type answers <<< "$c"
  dir="$work/$name"
  mkdir -p "$dir"
  if ! (cd "$dir" && printf "$answers" | "$bin" "$data/$file" "$type" > stdout.txt 2>&1); then
    echo "FAIL $name: palsetup exited with an error"; sed 's/^/  /' "$dir/stdout.txt" | tail -20
    status=1; continue
  fi
  actual="$work/$name.sha256"
  (cd "$dir" && find . -type f ! -name stdout.txt -print0 | sort -z | xargs -0 sha256sum) > "$actual"
  stdout="$work/$name.stdout"
  sed "s|$data/|<DATASET>/|g" "$dir/stdout.txt" > "$stdout"
  if [ "$update" = "--update" ]; then
    cp "$actual" "$manifests/$name.sha256"; cp "$stdout" "$manifests/$name.stdout"
    echo "updated $manifests/$name.sha256 and $name.stdout"
    continue
  fi
  if diff -u "$manifests/$name.sha256" "$actual" > "$work/$name.diff"; then
    echo "ok   $name: $(wc -l < "$actual") files identical"
  else
    echo "FAIL $name: output files differ from the manifest (lines starting - expected, + actual):"
    sed 's/^/  /' "$work/$name.diff"; status=1
  fi
  if diff -u "$manifests/$name.stdout" "$stdout" > "$work/$name.stdout.diff"; then
    echo "ok   $name: stdout identical"
  else
    echo "FAIL $name: stdout differs (lines starting - expected, + actual):"
    sed 's/^/  /' "$work/$name.stdout.diff"; status=1
  fi
done
exit $status
