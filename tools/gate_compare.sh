#!/bin/bash
# Run the recorded seeds again on the build in this tree, and say what changed
# against the baseline.
#
# Usage: tools/gate_compare.sh                       (every recorded baseline)
#        tools/gate_compare.sh tools/gates/dive-depth-5.baseline
#        tools/gate_compare.sh --landing                (the landing gate's 10-session soak)
#
# Ends: 0 nothing got worse, 1 a regression, 2 the comparison could not be run.
#
# WHAT COUNTS AS A REGRESSION, and what does not:
#
#   A message the baseline has never seen, in       regression. This is the
#   several sessions at once                        one that matters. The
#                                                   healthy shape is for the
#                                                   new message set to be a
#                                                   SUBSET of the recorded one.
#   The same, in one or two sessions only           printed, not failed. See
#                                                   the note on noise below.
#
# THE ENGINE IS NOT FULLY DETERMINISTIC, and the gate has to live with it.
# Measured 2026-08-15 on eleven runs of one seed and four runs of an eight-seed
# set, same binary, same key script, same seed:
#
#   seed 3 logged "ASSERT failed: 'cHP == mHP + Attr[A_THP]'" in 2 runs of 11.
#   seed 8 produced 0 map-audit findings in one soak and 148 in another.
#
# So a message can appear or vanish with no change to the code at all. Failing
# on a single unseen message would make this gate cry wolf, and a gate that
# cries wolf gets switched off. What the noise cannot do is fire in many
# sessions at once: every observed flake touched ONE session. A real regression
# of the kind this exists to catch does the opposite -- the Target zero-init
# defect logged 89,545 assertions across almost every session. The threshold
# below sits in the gap between those two.
#   Fewer sessions reached a map                    regression. A change that
#                                                   breaks the run drives every
#                                                   other number down, and
#                                                   would otherwise read as an
#                                                   improvement.
#   More sessions ended in Fatal() or the watchdog  regression.
#   More sessions killed by a signal (exit       regression. A crash after the
#   128 or above: 139 SIGSEGV, 134 SIGABRT)     first map still counts as played.
#   EVERY session died or got stuck at the death    regression, and see below.
#   prompt (inc-ep8fv)
#   Deaths at least double the baseline's AND at    regression, and see below.
#   least 10 more (inc-ep8fv)
#   Any smaller rise in deaths                      printed as a NOTE, not failed.
#   Median game turns played per session under      regression (inc-ep8fv).
#   half the baseline's median
#   EVERY session ended at a non-death prompt, or   regression (inc-ep8fv). A
#   that count at least double the baseline's AND   smaller rise is a NOTE.
#   at least 10 more
#   Run or baseline carries no turns figure         exit 2, cannot measure.
#   More sessions frozen at the threat-disengage     regression, and see below.
#   prompt (inc-loa.5) than the baseline
#   A known message firing much more often          reported, not failed. A fix
#                                                   that keeps the character
#                                                   alive longer produces more
#                                                   turns and therefore more of
#                                                   everything.
#   A message gone, or firing less                  reported as an improvement,
#                                                   with a caveat if any session
#                                                   in this run died or got
#                                                   stuck (see below).
#
# THE OPT_NODEATH DEATH PROMPT (inc-loa.3). The pinned settings ask "You
# die... Die? [yn]" instead of ending a session outright, and the key script
# answers it with whatever token comes next because it cannot see the screen.
# A session that dies for real, or gets stuck at an unanswered prompt for the
# rest of its key budget, generates no more real gameplay from that point --
# so it logs fewer errors and fewer audit findings than a live session, and
# used to read as "quieter than the baseline" with nothing to say otherwise.
# tools/gate_lib.sh counts both shapes as one 'died' tally. Since inc-tre9h a
# session plays one depth and stops at its first prompt, so a change that only
# reshuffles the random game moves deaths both ways by chance; one extra death
# must not fail the gate (inc-ep8fv). Deaths and turns are indicators, and fail
# only when wildly off: every session dead, deaths doubled and 10 more, or the
# median turns played under half the baseline's. Below that a rise is a NOTE.
# A dead session still plays less and logs fewer errors, so the NOTE says to
# read the count before reading quieter as healthier. The gate warns instead of
# guessing when the baseline predates the death count entirely. See
# tools/headless.sh's "death:" line for what a single session sees.
#
# TURNS (inc-ep8fv) are theGame->Turn game ticks, not player actions, read from
# the "turn N" stamp in each session's first and last screen dump.
#
# THE THREAT-DISENGAGE PROMPT (inc-loa.5). "You are in a threatened area.
# Abort, Flee or Disengage?" (src/Move.cpp:941) has no OPT_ gate at all.
# f7ff2d7 (2026-08-28) gave ChoicePrompt arrow+ENTER navigation, so
# tools/keys/dive.keys can now select 'a', 'f' or 'd', or land on '?' and
# get stuck in the combat manual, which has no ESC out. tools/gate_lib.sh
# counts that stall as 'threat_frozen'; this script fails the comparison
# when that count rises, the same way it does for 'died'. See
# tools/headless.sh's "stuck-prompt:" line for what a single session sees.
#
# The gate detects only what reaches a log. A defect that silently does the
# wrong thing and says nothing passes clean. It never replaces a play-test.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
. "$ROOT/tools/gate_lib.sh"

WORK="$(mktemp -d "${TMPDIR:-/tmp}/incursion-gate.XXXXXX")"
trap 'rm -rf "$WORK"' EXIT

# --from reads a soak directory that already exists instead of running the
# seeds again. It is how tools/check_gate.sh feeds this script known-bad input
# in a second rather than in three minutes, and it also lets a kept run be
# re-read against a different baseline.
FROM=""
LANDING=0
while :; do
    case "${1:-}" in
        --from)
            FROM="${2:-}"
            [ -d "$FROM" ] || { echo "no such soak directory: $FROM"; exit 2; }
            shift 2 ;;
        --landing) LANDING=1; shift ;;
        *) break ;;
    esac
done

# --landing compares against the landing baselines (10 sessions per depth) and
# FAILS CLOSED: a full baseline with no landing twin is red, not "skipped".
# Exit 2 reads as green in the landing gate, so every gap here exits 1.
GATES_DIR="${GATE_COMPARE_GATES_DIR:-$ROOT/tools/gates}"
LANDING_DIR="${GATE_COMPARE_LANDING_DIR:-$GATE_LANDING_DIR}"

BASELINES=("$@")
if [ "${#BASELINES[@]}" -eq 0 ]; then
    shopt -s nullglob
    if [ "$LANDING" = 1 ]; then
        BASELINES=("$LANDING_DIR"/*.baseline)
        MISSING=0
        for FULL in "$GATES_DIR"/*.baseline; do
            [ -f "$LANDING_DIR/$(basename "$FULL")" ] && continue
            echo "LANDING BASELINE MISSING: $LANDING_DIR/$(basename "$FULL")"
            MISSING=1
        done
        if [ "${#BASELINES[@]}" -eq 0 ]; then
            echo "LANDING BASELINE MISSING: no *.baseline in $LANDING_DIR"
            MISSING=1
        fi
        if [ "$MISSING" = 1 ]; then
            echo "Record them:  tools/gate_record.sh --landing tools/keys/dive-depth-<d>.keys"
            exit 1
        fi
    else
        BASELINES=("$GATES_DIR"/*.baseline)
    fi
    shopt -u nullglob
fi
if [ "${#BASELINES[@]}" -eq 0 ]; then
    echo "no baseline to compare against. Record one first:"
    echo "  tools/gate_record.sh tools/keys/dive.keys 40 1"
    exit 2
fi

VERDICT=0

for BASE in "${BASELINES[@]}"; do
    [ -f "$BASE" ] || { echo "no such baseline: $BASE"; exit 2; }

    KEYS="$(gate_field "$BASE" keys)"
    FIRST="$(gate_field "$BASE" first)"
    SESSIONS="$(gate_field "$BASE" sessions)"
    [ -f "$KEYS" ] || { echo "$BASE names a key script that is gone: $KEYS"; exit 2; }

    # inc-nch.5: a baseline recorded from a fixture names it; the run must use it.
    CHAR="$(gate_field "$BASE" char)"
    if [ -n "$CHAR" ]; then
        case "$CHAR" in
            */*|*.char) CHARSRC="$CHAR" ;;
            *)          CHARSRC="tools/fixtures/chars/$CHAR.char" ;;
        esac
        [ -f "$CHARSRC" ] || { echo "$BASE names a character fixture that is gone: $CHAR ($CHARSRC)"; exit 2; }
    fi

    NAME="$(basename "$BASE" .baseline)"
    SOAK="$ROOT/logs/gate/compare-$NAME-$$"
    mkdir -p "$(dirname "$SOAK")"

    echo "=== $NAME: $SESSIONS sessions of $KEYS${CHAR:+ (character fixture $CHAR)}, seeds $FIRST..$((FIRST + SESSIONS - 1))"
    echo "    baseline: $BASE"
    if [ -n "$FROM" ]; then
        SOAK="$FROM"
        echo "    reading the run in $SOAK instead of playing the seeds again"
    else
        # Refuse rather than report. A comparison across two sets of settings
        # measures the settings as much as the build, and it reaches a verdict
        # anyway -- which is worse than reaching none. Exit 2 is "could not be
        # run", not "failed": nothing here says the build is bad.
        SOAK_OPTIONS="$(gate_options_for "$BASE")"
        if ! gate_options_check "$BASE" "$SOAK_OPTIONS"; then
            echo
            echo "REFUSED: the settings this run would use are not the settings"
            echo "         the baseline was recorded with."
            exit 2
        fi
        echo "    options:  $SOAK_OPTIONS"
        SOAK_DIR="$SOAK" INCURSION_OPTIONS="$SOAK_OPTIONS" SOAK_CHAR="$CHAR" \
            ./tools/soak.sh "$SESSIONS" "$FIRST" "$KEYS" > "$SOAK.log" 2>&1
    fi
    gate_collect "$SOAK" > "$WORK/new" || exit 2

    B_PLAYED="$(gate_field "$BASE" played)"
    N_PLAYED="$(gate_field "$WORK/new" played)"
    B_LINES="$(gate_field "$BASE" lines)"
    N_LINES="$(gate_field "$WORK/new" lines)"
    B_FIND="$(gate_field "$BASE" findings)"
    N_FIND="$(gate_field "$WORK/new" findings)"
    B_DIED_RAW="$(gate_field "$BASE" died)"
    N_DIED="$(gate_field "$WORK/new" died)"
    N_DIED="${N_DIED:-0}"
    B_THREAT_RAW="$(gate_field "$BASE" threat_frozen)"
    N_THREAT="$(gate_field "$WORK/new" threat_frozen)"
    N_THREAT="${N_THREAT:-0}"

    echo "    reached a map:   $N_PLAYED of $SESSIONS   (baseline $B_PLAYED)"
    echo "    error lines:     $N_LINES   (baseline $B_LINES)"
    echo "    audit findings:  $N_FIND   (baseline $B_FIND)"
    if [ -z "$B_DIED_RAW" ]; then
        echo "    died or stuck:   $N_DIED of $SESSIONS   (baseline: not recorded)"
    else
        echo "    died or stuck:   $N_DIED of $SESSIONS   (baseline $B_DIED_RAW)"
    fi
    if [ -z "$B_THREAT_RAW" ]; then
        echo "    threat-frozen:   $N_THREAT of $SESSIONS   (baseline: not recorded)"
    else
        echo "    threat-frozen:   $N_THREAT of $SESSIONS   (baseline $B_THREAT_RAW)"
    fi
    # inc-tre9h: sessions @maponly ended at a prompt other than the death
    # prompt (deaths are in 'died'). Each seed is named with depth and prompt.
    B_PSO_RAW="$(gate_field "$BASE" prompt_stop_other)"
    N_PSO="$(gate_field "$WORK/new" prompt_stop_other)"
    N_PSO="${N_PSO:-0}"
    echo "    prompt-stopped:  $N_PSO of $SESSIONS   (baseline ${B_PSO_RAW:-not recorded}; other than the death prompt)"
    awk -F'\t' '$1=="prompt_stop_seed" { printf "      %s: %s\n", $2, $3 }' "$WORK/new"
    echo

    if [ "$N_PLAYED" -lt "$B_PLAYED" ]; then
        echo "  REGRESSION: $((B_PLAYED - N_PLAYED)) sessions that used to reach a map no longer do."
        echo "  Every other number below is drawn from fewer sessions and cannot be"
        echo "  read as an improvement. Check the run in $SOAK."
        echo
        VERDICT=1
    fi

    # A build that dies before it can log looks quiet. Read the exit tally too.
    for CODE in 1 4; do
        B_N="$(awk -F'\t' -v c="$CODE" '$1=="exits" { for (i=2;i<=NF;i++) { split($i,p,"="); if (p[1]==c) print p[2] } }' "$BASE")"
        N_N="$(awk -F'\t' -v c="$CODE" '$1=="exits" { for (i=2;i<=NF;i++) { split($i,p,"="); if (p[1]==c) print p[2] } }' "$WORK/new")"
        B_N="${B_N:-0}"; N_N="${N_N:-0}"
        [ "$N_N" -le "$B_N" ] && continue
        case "$CODE" in
            1) WHAT="ended in Fatal()" ;;
            4) WHAT="hit the watchdog -- the game stopped asking for keystrokes" ;;
        esac
        echo "  REGRESSION: $N_N sessions $WHAT, baseline had $B_N."
        echo
        VERDICT=1
    done

    # A session killed by a signal exits 128+N and gate_collect still counts it
    # as played, so the 1/4 loop above never sees it (inc-b0ziu.3).
    B_SIG="$(awk -F'\t' '$1=="exits" { for (i=2;i<=NF;i++) { split($i,p,"="); if (p[1]+0>=128) n+=p[2] } } END { print n+0 }' "$BASE")"
    N_SIG="$(awk '$2+0>=128' "$SOAK/exits" | wc -l | tr -d ' ')"
    if [ "$N_SIG" -gt "$B_SIG" ]; then
        echo "  REGRESSION: $N_SIG sessions crashed on a signal (exit >= 128), baseline had $B_SIG."
        awk '$2+0>=128 { print "    seed " $1 " exit " $2 }' "$SOAK/exits"
        echo
        VERDICT=1
    fi

    # inc-b0ziu.7: exit 6 means the key script lost sync, so nothing after
    # that is gameplay. A desynced session stops exercising the game and must
    # not read as a quieter one.
    B_DES="$(awk -F'\t' '$1=="exits" { for (i=2;i<=NF;i++) { split($i,p,"="); if (p[1]==6) print p[2] } }' "$BASE")"
    B_DES="${B_DES:-0}"
    N_DES="$(awk '$2+0==6' "$SOAK/exits" | wc -l | tr -d ' ')"
    if [ "$N_DES" -gt "$B_DES" ]; then
        echo "  REGRESSION: $N_DES sessions lost script sync (exit 6), baseline had $B_DES."
        awk '$2+0==6 { print "    seed " $1 " exit " $2 }' "$SOAK/exits"
        echo
        VERDICT=1
    fi

    # inc-loa.3: a session whose character died, or got stuck at the
    # OPT_NODEATH "You die... Die? [yn]" prompt, generates no more real
    # gameplay from that point on -- so it undercounts its own error and
    # audit-finding lines exactly the way a genuinely quieter build would.
    # Without this, MORE dead/stuck sessions than the baseline would read as
    # a plain improvement below (GONE/DOWN), which is the bug this exists to
    # close: a change that kills characters earlier must not look like a fix.
    if [ -z "$B_DIED_RAW" ]; then
        if [ "$N_DIED" -gt 0 ]; then
            echo "  NOTE: $N_DIED of $SESSIONS sessions died or got stuck at the death"
            echo "  prompt, and this baseline predates death-counting (inc-loa.3), so"
            echo "  there is nothing to compare that number against. Its lines and"
            echo "  findings figures may themselves be a mix of full sessions and"
            echo "  death-stumps in an unknown ratio. Re-record it to get a baseline"
            echo "  this comparison can actually reason about:"
            echo "    tools/gate_record.sh $KEYS $SESSIONS $FIRST"
            echo
        fi
    else
        B_DIED="${B_DIED_RAW:-0}"
        if [ "$N_DIED" -gt "$B_DIED" ]; then
            if [ "$N_DIED" -ge $((B_DIED * 2)) ] && [ "$N_DIED" -ge $((B_DIED + 10)) ]; then
                echo "  REGRESSION: $N_DIED sessions died or got stuck at the death prompt,"
                echo "  baseline had $B_DIED (at least double and at least 10 more)."
                echo "  Everything below is drawn from more stumps than the baseline"
                echo "  and a quieter reading is not an improvement."
                echo
                VERDICT=1
            else
                echo "  NOTE: $N_DIED sessions died or got stuck at the death prompt,"
                echo "  baseline had $B_DIED. Not failed: below double and 10 more."
                echo "  A dead session logs less, so read this before reading quieter"
                echo "  as healthier."
                echo
            fi
        fi
    fi
    if [ "$N_PLAYED" -gt 0 ] && [ "$N_DIED" -ge "$N_PLAYED" ]; then
        echo "  REGRESSION: every one of the $N_PLAYED sessions that played died or got"
        echo "  stuck at the death prompt. Nothing here measured real gameplay."
        echo
        VERDICT=1
    fi

    # inc-ep8fv: median game turns played per session. Fails only when it falls
    # under half the baseline's. Missing on either side: exit 2, never a pass.
    B_TMED="$(gate_field "$BASE" turns_median)"
    N_TMED="$(gate_field "$WORK/new" turns_median)"
    N_TSES="$(gate_field "$WORK/new" turns_sessions)"
    echo "    turns played:    median ${N_TMED:-none} per session   (baseline ${B_TMED:-not recorded})"
    if [ -z "$N_TMED" ] || [ "$(( ${N_TSES:-0} * 2 ))" -lt "$N_PLAYED" ]; then
        echo "  CANNOT MEASURE: only ${N_TSES:-0} of $N_PLAYED played sessions carry a turn"
        echo "  stamp in their screen dumps (src/Wposix.cpp DumpScreen)."
        exit 2
    fi
    if [ -z "$B_TMED" ]; then
        echo "  CANNOT MEASURE: $BASE records no turns_median. Re-record it:"
        echo "    tools/gate_record.sh $KEYS $SESSIONS $FIRST"
        exit 2
    fi
    if [ "$((N_TMED * 2))" -lt "$B_TMED" ]; then
        echo "  REGRESSION: median turns played per session fell to $N_TMED from $B_TMED"
        echo "  (under half). The sessions stop playing early."
        echo
        VERDICT=1
    fi

    # inc-loa.5: same rule, for the unguarded threat-disengage prompt. A
    # session frozen there generates no more real gameplay either, for the
    # same reason a dead/stuck session above does not.
    if [ -z "$B_THREAT_RAW" ]; then
        if [ "$N_THREAT" -gt 0 ]; then
            echo "  NOTE: $N_THREAT of $SESSIONS sessions froze at the threat-disengage"
            echo "  prompt (inc-loa.5), and this baseline predates that count, so there"
            echo "  is nothing to compare it against. Its lines and findings figures may"
            echo "  themselves be a mix of full sessions and threat-disengage stumps in"
            echo "  an unknown ratio. Re-record it to get a baseline this comparison can"
            echo "  actually reason about:"
            echo "    tools/gate_record.sh $KEYS $SESSIONS $FIRST"
            echo
        fi
    else
        B_THREAT="${B_THREAT_RAW:-0}"
        if [ "$N_THREAT" -gt "$B_THREAT" ]; then
            echo "  REGRESSION: $N_THREAT sessions froze at the threat-disengage prompt,"
            echo "  baseline had $B_THREAT. Everything below is drawn from more stumps"
            echo "  than the baseline and a quieter reading is not an improvement."
            echo
            VERDICT=1
        fi
    fi

    # inc-ep8fv: an indicator like deaths. Fails only when every played session
    # stopped at a non-death prompt, or the count is at least double the
    # baseline's and at least 10 more. A smaller rise is a NOTE.
    if [ "$N_PLAYED" -gt 0 ] && [ "$N_PSO" -ge "$N_PLAYED" ]; then
        echo "  REGRESSION: every one of the $N_PLAYED sessions that played ended at a prompt"
        echo "  (not the death prompt). Nothing here measured real gameplay."
        echo
        VERDICT=1
    elif [ -n "$B_PSO_RAW" ] && [ "$N_PSO" -gt "$B_PSO_RAW" ]; then
        if [ "$N_PSO" -ge $((B_PSO_RAW * 2)) ] && [ "$N_PSO" -ge $((B_PSO_RAW + 10)) ]; then
            echo "  REGRESSION: $N_PSO sessions ended at a prompt (not the death prompt),"
            echo "  baseline had $B_PSO_RAW (at least double and at least 10 more)."
            echo "  Those sessions stop playing at that point and a quieter reading"
            echo "  is not an improvement."
            echo
            VERDICT=1
        else
            echo "  NOTE: $N_PSO sessions ended at a prompt (not the death prompt),"
            echo "  baseline had $B_PSO_RAW. Not failed: below double and 10 more."
            echo
        fi
    fi

    awk -F'\t' '
        FNR==NR { if ($1=="message") { bs[$4]=$2; bc[$4]=$3 } ; next }
        $1=="message" { ns[$4]=$2; nc[$4]=$3 }
        END {
            for (m in nc) {
                if (!(m in bc)) { printf "NEW\t%s\t%s\t%s\n", ns[m], nc[m], m; continue }
                if (nc[m] > bc[m]) printf "UP\t%s\t%s\t%s\n", bc[m], nc[m], m
                else if (nc[m] < bc[m]) printf "DOWN\t%s\t%s\t%s\n", bc[m], nc[m], m
            }
            for (m in bc) if (!(m in nc)) printf "GONE\t%s\t%s\t%s\n", bs[m], bc[m], m
        }' "$BASE" "$WORK/new" | sort > "$WORK/delta"

    # How many sessions an unseen message must reach before it counts. Below
    # this it is indistinguishable from the engine's own nondeterminism, which
    # has never been observed to touch more than one session at a time.
    THRESHOLD=$((SESSIONS / 10))
    [ "$THRESHOLD" -lt 2 ] && THRESHOLD=2

    if awk -F'\t' -v t="$THRESHOLD" '$1=="NEW" && $2>=t' "$WORK/delta" | grep -q .; then
        echo "  REGRESSION: messages this baseline has never seen, in $THRESHOLD or more sessions --"
        awk -F'\t' -v t="$THRESHOLD" '$1=="NEW" && $2>=t { printf "    %6s times in %s session(s): %s\n", $3, $2, $4 }' "$WORK/delta"
        echo
        VERDICT=1
    fi

    if awk -F'\t' -v t="$THRESHOLD" '$1=="NEW" && $2<t' "$WORK/delta" | grep -q .; then
        echo "  not in the baseline, but in fewer than $THRESHOLD sessions (NOT failed) --"
        awk -F'\t' -v t="$THRESHOLD" '$1=="NEW" && $2<t { printf "    %6s times in %s session(s): %s\n", $3, $2, $4 }' "$WORK/delta"
        echo "    The engine produces messages like this with no code change at"
        echo "    all. Read them before trusting the pass; if one is real, it"
        echo "    will hold still when you run the gate again."
        echo
    fi

    # More of a message that was already there. Worth printing, not worth
    # failing on: a fix that keeps the character alive longer produces more
    # turns, and therefore more of everything the turns generate.
    if awk -F'\t' '$1=="UP"' "$WORK/delta" | grep -q .; then
        echo "  louder than the baseline (not a failure) --"
        awk -F'\t' '$1=="UP" { printf "    %s -> %s: %s\n", $2, $3, $4 }' "$WORK/delta"
        echo
    fi

    if awk -F'\t' '$1=="GONE" || $1=="DOWN"' "$WORK/delta" | grep -q .; then
        echo "  quieter than the baseline --"
        awk -F'\t' '$1=="GONE" { printf "    %s -> gone: %s\n", $3, $4 }
                    $1=="DOWN" { printf "    %s -> %s: %s\n", $2, $3, $4 }' "$WORK/delta"
        if [ "$N_DIED" -gt 0 ]; then
            echo "    NOTE: $N_DIED of $SESSIONS sessions in THIS run died or got stuck"
            echo "    at the death prompt (see 'died or stuck' above, and inc-loa.3)."
            echo "    A dead session logs less of everything, so quieter here does not"
            echo "    by itself mean healthier -- read the died/stuck count first."
        fi
        if [ "$N_THREAT" -gt 0 ]; then
            echo "    NOTE: $N_THREAT of $SESSIONS sessions in THIS run froze at the"
            echo "    threat-disengage prompt (see 'threat-frozen' above, and inc-loa.5)."
            echo "    A frozen session logs less of everything too -- read the"
            echo "    threat-frozen count before reading quieter as healthier."
        fi
        echo
    fi

    if [ ! -s "$WORK/delta" ]; then
        echo "  no change: the same messages, the same number of times."
        echo
    fi
    echo "  run kept in $SOAK"
    echo
done

if [ "$VERDICT" -eq 0 ]; then
    echo "PASS: nothing got worse. Remember what this cannot see -- a defect"
    echo "      that logs nothing passes here. Play the game as well."
else
    echo "FAIL: see the regressions above. If the change is meant to produce a"
    echo "      new message, record a new baseline and say so in the commit."
fi
exit "$VERDICT"
