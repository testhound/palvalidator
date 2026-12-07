#!/usr/bin/env bash
#
# palsearch_helper.sh - run palsearch --setup on one data file, with PAL's search
# exit rules (palsearch's defaults), into a new output directory named for the
# local time the script starts (as PalValidator names its result files):
#
#     <SYMBOL>_Search_<Mon>_<DD>_<YYYY>_<HHMM>/   e.g. QQQ_Search_Dec_06_2026_2316/
#         <SYMBOL>_Validation/<timeframe>/Roc<N>/Validation_Files/...
#
# Usage:
#     palsearch_helper.sh [--force] DATA_FILE [-- extra palsearch options...]
#
# The script asks for the symbol, the data format, the in-sample end date and the
# out-of-sample end date. Anything after "--" is passed unchanged to palsearch
# (for example: -- --min-trades 20 --window 500).
#
# The validation exit rules are chosen when PalValidator runs, which asks for them.
#
#   --force   replace the output directory if it already exists (only when two
#             runs start in the same minute) instead of stopping
#
# Environment:
#   PALSEARCH   the palsearch executable to run (default: palsearch on PATH)

set -euo pipefail

PROG=$(basename "$0")
FORMATS="pal tradestation csi csi-extended pinnacle wealth-lab"
DEFAULT_FORMAT="wealth-lab"
PALSEARCH_BIN="${PALSEARCH:-palsearch}"
# The local time the script starts, in PalValidator's file-name format (%b_%d_%Y_%H%M, C locale).
START_STAMP=$(LC_ALL=C date +%b_%d_%Y_%H%M)

usage() {
    sed -n '3,23p' "$0" | sed 's/^# \{0,1\}//'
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

# ---------------------------------------------------------------- command
split_opts=(--is-end "$is_end")
if [[ -n "$oos_end" ]]; then
    split_opts+=(--oos-end "$oos_end")
else
    split_opts+=(--reserve 0)
fi

outdir="${symbol}_Search_${START_STAMP}"

# No --same-day-exits or --max-hold: palsearch searches with PAL's exit rules by default.
CMD=("$PALSEARCH_BIN" --setup --data "$data_file" --format "$format" --symbol "$symbol"
     "${split_opts[@]}" --output-dir "$outdir"
     ${extra[@]+"${extra[@]}"})

# Each run gets a new directory; this only catches two runs started in the same minute.
if [[ -e "$outdir" ]]; then
    if (( force )); then
        echo "Replacing existing directory $outdir (--force)."
    else
        die "$outdir already exists; remove it, run elsewhere, or use --force"
    fi
fi

echo
echo "Output directory: $outdir"
echo "The palsearch run:"
printf '  '; printf '%q ' "${CMD[@]}"; echo
echo
read -r -p "Run it? [Y/n]: " go
[[ -z "$go" || "$go" =~ ^[Yy] ]] || { echo "Cancelled."; exit 0; }

# ---------------------------------------------------------------- run
(( force )) && rm -rf -- "$outdir"
echo
echo "=== palsearch -> $outdir ==="
if ! "${CMD[@]}"; then
    die "palsearch failed; see the messages above"
fi

# ---------------------------------------------------------------- next steps
echo
settings=$(find "$outdir" -name "${symbol}_settings.json" -print -quit 2>/dev/null || true)
ir=$(find "$outdir" -name "${symbol}_IR.txt" -print -quit 2>/dev/null || true)
if [[ -n "$settings" && -n "$ir" ]]; then
    # PalValidator runs in the directory holding the patterns (the target multiple's
    # Risk_Reward_* directory), one level below the settings file.
    echo "Done. To validate, run:"
    echo
    echo "  cd $(printf '%q' "$(dirname "$ir")") && PalValidator --settings ../$(basename "$settings")"
    echo
    echo "PalValidator asks for the validation exit rules (and shows the search's, PAL's, for"
    echo "reference). Run it twice, answering same-day exits \"no\" the first time and \"yes\" the"
    echo "second: the results go to separate directories, <Method>_SameDayExit_False/ and"
    echo "<Method>_SameDayExit_True/, so the second run does not overwrite the first."
else
    echo "Done, but the settings or pattern file was not found under $outdir; see the search summary"
    echo "(${outdir}/${symbol}_search_summary.txt)."
fi
