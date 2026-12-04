#!/bin/bash
# Record what this build complains about, as the thing later builds are
# measured against.
#
# Usage: tools/gate_record.sh [--landing] [keyscript] [sessions] [first-seed]
#        tools/gate_record.sh tools/keys/dive.keys 40 1
#        tools/gate_record.sh --landing tools/keys/dive-depth-5.keys
#
# The full and the landing baseline play with different settings files
# (tools/gates/soak-Options.Dat and tools/gates/landing/Options.Dat), so each
# comes from its own soak. Re-record BOTH together, in this order:
#   tools/gate_record.sh tools/keys/dive-depth-<d>.keys 40 1
#   tools/gate_record.sh --landing tools/keys/dive-depth-<d>.keys
# --landing records only the landing baseline, from a 10-session soak.
#
# Test hooks: GATE_RECORD_FROM=<soak dir> reads a finished soak instead of
# playing one; GATE_RECORD_GATES_DIR and GATE_RECORD_LANDING_DIR move the output.
#
# It runs the seeds, reduces the session logs to a small set of numbers (see
# tools/gate_lib.sh for which, and why those), and writes them to
# tools/gates/<script>.baseline. That file is meant to be committed: it is the
# record of what the build did on the day somebody was satisfied with it.
#
# Record a baseline only from a build you believe in. A baseline taken from a
# broken build makes the gate defend the breakage.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/tools/gate_lib.sh"

LANDING=0
if [ "${1:-}" = "--landing" ]; then LANDING=1; shift; fi

KEYS="${1:-tools/keys/dive.keys}"
if [ "$LANDING" = 1 ]; then
    SESSIONS="${2:-$GATE_LANDING_SESSIONS}"
else
    SESSIONS="${2:-40}"
fi
FIRST="${3:-1}"

[ -f "$KEYS" ] || { echo "no such key script: $KEYS"; exit 2; }

# Every session plays with a pinned settings file rather than the live one,
# and its checksum goes into the baseline. See the note in tools/gate_lib.sh.
# The landing baseline and the full baseline each use their own file.
if [ "$LANDING" = 1 ]; then GATE_OPTIONS="$GATE_OPTIONS_LANDING"; else GATE_OPTIONS="$GATE_OPTIONS_SOAK"; fi
[ -f "$GATE_OPTIONS" ] || {
    echo "the pinned settings file is missing: $GATE_OPTIONS"
    echo "restore it from git -- it is committed so that a baseline and the"
    echo "runs measured against it share one set of options."
    exit 2
}
export INCURSION_OPTIONS="$GATE_OPTIONS"

NAME="$(basename "$KEYS" .keys)"
# inc-nch.5: with SOAK_CHAR the key script starts in play (dive-depth-<d>-play.keys)
# but the committed baseline keeps the name dive-depth-<d>.baseline.
[ -n "${SOAK_CHAR:-}" ] && NAME="${NAME%-play}"
FULL_DIR="${GATE_RECORD_GATES_DIR:-$ROOT/tools/gates}"
LANDING_DIR="${GATE_RECORD_LANDING_DIR:-$GATE_LANDING_DIR}"
OUT="$FULL_DIR/$NAME.baseline"
[ "$LANDING" = 1 ] && OUT="$LANDING_DIR/$NAME.baseline"
SOAK="$ROOT/logs/gate/record-$NAME-$$"

mkdir -p "$(dirname "$OUT")" "$(dirname "$SOAK")"

echo "recording a baseline from the build in this tree"
echo "  keys:     $KEYS"
echo "  seeds:    $FIRST..$((FIRST + SESSIONS - 1))"
echo "  options:  $GATE_OPTIONS"
echo "  into:     $OUT"
[ -n "${SOAK_CHAR:-}" ] && echo "  char:     $SOAK_CHAR"
echo

if [ -n "${GATE_RECORD_FROM:-}" ]; then
    SOAK="$GATE_RECORD_FROM"
    echo "reading the soak in $SOAK instead of playing the seeds"
else
    SOAK_DIR="$SOAK" SOAK_CHAR="${SOAK_CHAR:-}" ./tools/soak.sh "$SESSIONS" "$FIRST" "$KEYS" > "$SOAK.log" 2>&1
    tail -5 "$SOAK.log"
fi

# inc-nch.5: when a baseline is about to be replaced, say in the new header how
# the new run differs per seed. Comment lines start with "#", and gate_field
# matches a first field exactly, so none of them reads as a field.
gate_old_new_comment() { # <old baseline> <new body file>
    local old="$1" new="$2" f
    echo "# Replaces a baseline recorded with keys $(gate_field "$old" keys), char $(gate_field "$old" char | grep . || echo chargen.keys)."
    for f in played died lines findings turns_median; do
        echo "# summary $f: old $(gate_field "$old" $f | grep . || echo absent) new $(gate_field "$new" $f | grep . || echo absent)"
    done
    awk -F'\t' '
        FNR==NR { if ($1=="turns_seed") ot[$2]=$3; if ($1=="prompt_stop_seed") op[$2]=$3; if ($1=="turns_seed" || $1=="prompt_stop_seed") seen[$2]=1; next }
        { if ($1=="turns_seed") nt[$2]=$3; if ($1=="prompt_stop_seed") np[$2]=$3; if ($1=="turns_seed" || $1=="prompt_stop_seed") seen[$2]=1 }
        END {
            for (s in seen) {
                o = (s in ot) ? ot[s] : "absent"; n = (s in nt) ? nt[s] : "absent"
                po = (s in op) ? op[s] : "none"; pn = (s in np) ? np[s] : "none"
                printf "# %s: turns old %s new %s; prompt_stop old [%s] new [%s]\n", s, o, n, po, pn
            }
        }' "$old" "$new" | sort -t- -k2,2n
}

# write_baseline <out file> <soak dir> <sessions the soak was meant to hold>
write_baseline() {
    local out="$1" soak="$2" want="$3" body played tmed oldcopy=""

    body="$(gate_collect "$soak")" || exit 2
    played="$(printf '%s\n' "$body" | gate_field /dev/stdin played)"
    tmed="$(printf '%s\n' "$body" | gate_field /dev/stdin turns_median)"
    [ -n "$tmed" ] || { echo "REFUSED: no session carries a turn stamp; cannot record turns_median."; exit 2; }

    # A baseline recorded from sessions that never entered a map says nothing,
    # and it says nothing quietly: every later comparison against it passes.
    # That is how 250 sessions which played nothing became the evidence for a
    # fix on 2026-08-14. Refuse rather than write one.
    if [ "$played" -lt $((want * 3 / 4)) ]; then
        echo
        echo "REFUSED: only $played of $want sessions reached a map ($out)."
        echo "A baseline drawn from sessions that never played would pass every"
        echo "later comparison without measuring anything. Check that Options.Dat"
        echo "in this tree is the one you meant to use, and that the key script"
        echo "still fits character generation. The run is kept in $soak."
        echo "Set GATE_ALLOW_VOID=1 to record it anyway."
        [ "${GATE_ALLOW_VOID:-0}" = "1" ] || exit 1
    fi

    if [ -f "$out" ]; then
        oldcopy="$(mktemp "${TMPDIR:-/tmp}/gate-old.XXXXXX")"
        cp -f "$out" "$oldcopy"
        printf '%s\n' "$body" > "$oldcopy.new"
    fi

    mkdir -p "$(dirname "$out")"
    {
        echo "# Incursion regression baseline -- see tools/gate_compare.sh."
        echo "# Recorded $(date '+%Y-%m-%d %H:%M') from $(git rev-parse --short HEAD 2>/dev/null || echo 'no git')."
        echo "# Metric: error volume and message-set membership. A message that is"
        echo "# not in this file is a regression; a message that has left it is a fix."
        if [ -n "$oldcopy" ]; then gate_old_new_comment "$oldcopy" "$oldcopy.new"; fi
        printf 'keys\t%s\n' "$KEYS"
        [ -n "${SOAK_CHAR:-}" ] && printf 'char\t%s\n' "$SOAK_CHAR"
        printf 'first\t%s\n' "$FIRST"
        printf 'options\t%s\n' "$(gate_options_sum "$GATE_OPTIONS")"
        printf '%s\n' "$body"
    } > "$out"

    [ -n "$oldcopy" ] && rm -f "$oldcopy" "$oldcopy.new"
    echo
    echo "wrote $out"
    grep -v '^#' "$out" | head -12
    return 0
}

write_baseline "$OUT" "$SOAK" "$SESSIONS"

echo
echo "commit that file. The soak it came from is in $SOAK"
