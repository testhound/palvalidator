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
#     palsearch_helper.sh [--force] [--profile NAME|FILE] DATA_FILE [-- extra palsearch options...]
#
# The script asks for the symbol, the data format, the in-sample end date and the
# out-of-sample end date. Anything after "--" is passed unchanged to palsearch
# (for example: -- --min-trades 20 --window 500).
#
# At the end it prints the two PalValidator commands that validate the search, one
# with same-day exits "no" and one with "yes", to run in the Risk_Reward_* directory
# that holds the patterns. Their results go to separate <Method>_SameDayExit_False/
# and <Method>_SameDayExit_True/ directories. The script does not run PalValidator.
#
#   --force           replace the output directory if it already exists (only when
#                     two runs start in the same minute) instead of stopping
#   --profile NAME|FILE
#                     the validation profile in the printed PalValidator commands
#                     (default: standard). It answers every question except
#                     same-day exits, which --same-day-exits sets. "none" prints the
#                     commands without a profile, and PalValidator asks its
#                     questions. A FILE (containing / or ending in .json) must exist
#                     and is printed as an absolute path. A NAME (letters, digits,
#                     . _ -) is looked up by PalValidator, not by this script.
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

# Prints the comment block at the top of this file (after the #! line and any empty comment
# lines that open it), up to the first line that is not a comment, so the help always matches
# the header.
usage() {
    awk 'NR == 1 { next } !/^#/ { exit } { sub(/^# ?/, "") } started || $0 != "" { started = 1; print }' "$0"
    exit "${1:-0}"
}

die() { echo "$PROG: error: $*" >&2; exit 1; }

# Prints its arguments as one shell-quoted command line (printf %q), without a trailing space.
quote_words() {
    local out="" word
    for word in "$@"; do
        out+=" $(printf '%q' "$word")"
    done
    echo "${out# }"
}

# ---------------------------------------------------------------- arguments
force=0
profile="standard"
profile_given=0
data_file=""
extra=()
while [[ $# -gt 0 ]]; do
    case "$1" in
        -h|--help) usage 0 ;;
        --force)   force=1; shift ;;
        --profile|--profile=*)
                   (( ! profile_given )) || die "--profile given twice"
                   profile_given=1
                   if [[ "$1" == --profile=* ]]; then
                       profile="${1#--profile=}"; shift
                   else
                       [[ $# -ge 2 ]] || die "--profile needs a NAME, a FILE or none"
                       profile="$2"; shift 2
                   fi ;;
        --)        shift; extra=("$@"); break ;;
        -*)        die "unknown option '$1' (palsearch options go after --)" ;;
        *)         [[ -z "$data_file" ]] || die "only one data file may be given"
                   data_file="$1"; shift ;;
    esac
done
[[ -n "$data_file" ]] || { echo "$PROG: error: no data file given" >&2; usage 2; }
[[ -f "$data_file" ]] || die "data file not found: $data_file"

# The profile is checked now, so a bad one stops the script before the search runs.
if [[ "$profile" == "none" ]]; then
    profile=""
elif [[ "$profile" == */* || "$profile" == *.json ]]; then
    # A file, as PalValidator decides it. The commands run in the Risk_Reward_* directory, so
    # print it as an absolute path.
    [[ -f "$profile" ]] || die "profile file not found: $profile"
    profile="$(cd -- "$(dirname -- "$profile")" && pwd)/$(basename -- "$profile")"
elif [[ ! "$profile" =~ ^[A-Za-z0-9._-]+$ ]]; then
    die "invalid profile name '$profile' (letters, digits and . _ - only; a file needs a / or .json)"
fi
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
    pv=(PalValidator --settings "../$(basename "$settings")")
    [[ -z "$profile" ]] || pv+=(--profile "$profile")
    echo "Done. To validate, run both (same-day exits no, then yes):"
    echo
    echo "  cd $(printf '%q' "$(dirname "$ir")")"
    for sde in no yes; do
        echo "  $(quote_words "${pv[@]}" --same-day-exits "$sde")"
    done
    echo
    if [[ -n "$profile" ]]; then
        echo "The results go to separate <Method>_SameDayExit_False/ and <Method>_SameDayExit_True/ directories; the profile answers every other question, and --same-day-exits overrides its value."
    else
        echo "The results go to separate <Method>_SameDayExit_False/ and <Method>_SameDayExit_True/ directories; PalValidator will ask its other questions."
    fi
else
    echo "Done, but the settings or pattern file was not found under $outdir; see the search summary"
    echo "(${outdir}/${symbol}_search_summary.txt)."
fi
