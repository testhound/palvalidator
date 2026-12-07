#!/usr/bin/env bash
#
# palsearch_helper.sh - run palsearch --setup twice on one data file, once with
# same-day exits disabled and once enabled, into two separate output directories:
#
#     <SYMBOL>_Validation_SameDay_False/
#     <SYMBOL>_Validation_SameDay_True/
#
# Usage:
#     palsearch_helper.sh [--force] DATA_FILE [-- extra palsearch options...]
#
# The script asks for the symbol, the data format, the in-sample end date and the
# out-of-sample end date. Anything after "--" is passed unchanged to both palsearch
# runs (for example: -- --min-trades 20 --window 500).
#
#   --force   replace existing output directories instead of stopping
#
# Environment:
#   PALSEARCH   the palsearch executable to run (default: palsearch on PATH)

set -euo pipefail

PROG=$(basename "$0")
FORMATS="pal tradestation csi csi-extended pinnacle wealth-lab"
DEFAULT_FORMAT="wealth-lab"
PALSEARCH_BIN="${PALSEARCH:-palsearch}"

usage() {
    sed -n '3,20p' "$0" | sed 's/^# \{0,1\}//'
    exit "${1:-0}"
}

die() { echo "$PROG: error: $*" >&2; exit 1; }

# ---------------------------------------------------------------- arguments
force=0
data_file=""
extra=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        -h|--help) usage 0 ;;
        --force)   force=1; shift ;;
        --)        shift; extra=("$@"); break ;;
        -*)        die "unknown option '$1' (palsearch options go after --)" ;;
        *)         [[ -z "$data_file" ]] || die "only one data file may be given"
                   data_file="$1"; shift ;;
    esac
done
[[ -n "$data_file" ]] || { echo "$PROG: error: no data file given" >&2; usage 2; }
[[ -f "$data_file" ]] || die "data file not found: $data_file"
command -v "$PALSEARCH_BIN" >/dev/null 2>&1 || die "palsearch not found ('$PALSEARCH_BIN'); install it or set PALSEARCH"

# ---------------------------------------------------------------- questions
# Default symbol: the leading letters of the file name, as palsearch itself does.
base=$(basename "$data_file")
default_symbol=$(echo "$base" | sed -E 's/^([A-Za-z]+).*/\1/' | tr '[:lower:]' '[:upper:]')

ask() {   # ask PROMPT DEFAULT -> answer (default on empty input)
    local prompt="$1" default="$2" answer
    if [[ -n "$default" ]]; then
        read -r -p "$prompt [$default]: " answer
        echo "${answer:-$default}"
    else
        read -r -p "$prompt: " answer
        echo "$answer"
    fi
}

valid_date() {   # YYYYMMDD with a plausible month and day
    [[ "$1" =~ ^[0-9]{8}$ ]] || return 1
    local m=$((10#${1:4:2})) d=$((10#${1:6:2}))
    (( m >= 1 && m <= 12 && d >= 1 && d <= 31 ))
}

while :; do
    symbol=$(ask "Symbol" "$default_symbol")
    symbol=$(echo "$symbol" | tr '[:lower:]' '[:upper:]')
    [[ "$symbol" =~ ^[A-Z0-9._^-]+$ ]] && break
    echo "  Symbol may contain letters, digits and . _ ^ - only."
done

while :; do
    format=$(ask "Data format ($FORMATS)" "$DEFAULT_FORMAT")
    [[ " $FORMATS " == *" $format "* ]] && break
    echo "  Unknown format '$format'. Choose one of: $FORMATS"
done

while :; do
    is_end=$(ask "In-sample end date (YYYYMMDD)" "")
    valid_date "$is_end" && break
    echo "  Enter a date as YYYYMMDD, for example 20170213."
done

while :; do
    oos_end=$(ask "Out-of-sample end date (YYYYMMDD; empty = no reserve, out-of-sample to the end of the data)" "")
    if [[ -z "$oos_end" ]]; then break; fi
    if ! valid_date "$oos_end"; then
        echo "  Enter a date as YYYYMMDD, or leave it empty."
    elif (( oos_end <= is_end )); then
        echo "  The out-of-sample end must be after the in-sample end ($is_end)."
    else
        break
    fi
done

# ---------------------------------------------------------------- commands
split_opts=(--is-end "$is_end")
if [[ -n "$oos_end" ]]; then
    split_opts+=(--oos-end "$oos_end")
else
    split_opts+=(--reserve 0)
fi

declare -A outdir
outdir[no]="${symbol}_Validation_SameDay_False"
outdir[yes]="${symbol}_Validation_SameDay_True"

build_cmd() {   # build_cmd yes|no -> sets the array CMD
    CMD=("$PALSEARCH_BIN" --setup --data "$data_file" --format "$format" --symbol "$symbol"
         "${split_opts[@]}" --same-day-exits "$1" --output-dir "${outdir[$1]}"
         ${extra[@]+"${extra[@]}"})
}

for v in no yes; do
    d="${outdir[$v]}"
    if [[ -e "$d" ]]; then
        if (( force )); then
            echo "Replacing existing directory $d (--force)."
        else
            die "$d already exists; remove it, run elsewhere, or use --force"
        fi
    fi
done

echo
echo "The two palsearch runs:"
for v in no yes; do
    build_cmd "$v"
    printf '  '; printf '%q ' "${CMD[@]}"; echo
done
echo
read -r -p "Run them? [Y/n]: " go
[[ -z "$go" || "$go" =~ ^[Yy] ]] || { echo "Cancelled."; exit 0; }

# ---------------------------------------------------------------- run
for v in no yes; do
    d="${outdir[$v]}"
    (( force )) && rm -rf -- "$d"
    build_cmd "$v"
    echo
    echo "=== same-day exits: $v -> $d ==="
    if ! "${CMD[@]}"; then
        die "palsearch failed for same-day exits '$v'; see the messages above"
    fi
done

# ---------------------------------------------------------------- next steps
echo
echo "Done. To validate each run (settings mode reads its exit rules from the file):"
for v in no yes; do
    d="${outdir[$v]}"
    settings=$(find "$d" -name "${symbol}_settings.json" -print -quit 2>/dev/null || true)
    ir=$(find "$d" -name "${symbol}_IR.txt" -print -quit 2>/dev/null || true)
    if [[ -n "$settings" && -n "$ir" ]]; then
        # palvalidator runs in the directory holding the patterns (the target multiple's
        # Risk_Reward_* directory), one level below the settings file.
        echo "  cd $(printf '%q' "$(dirname "$ir")") && palvalidator --settings ../$(basename "$settings")"
    else
        echo "  ($d: settings or pattern file not found; see its search summary)"
    fi
done
