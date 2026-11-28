#!/bin/bash
# gate: live
# Does any KEPT dungeon level hold a staircase on a chasm square? (inc-2f085)
#
# Usage: tools/check_stair_on_fall.sh [seed ...]      # default seeds 1..30
#        tools/check_stair_on_fall.sh --prove-red [seed ...]   # default seeds 1 2
#
# Exit: 0 PASS -- every kept level had no stair on TF_FALL terrain, and at
#           least one kept level held a chasm
#       1 FAIL -- a kept level has a stair on a chasm square, OR no seed
#           produced any PORTALREACH_FALL line (the probe measured nothing)
#       2 COULD NOT MEASURE -- the probe fired, but no kept level on any seed
#           held a chasm, so the scenario the check tests never occurred
#
# THE DEFECT. Map::Generate (src/MakeLev.cpp) puts each up stair on the square
# under a down stair of the level above and checks only for a solid square,
# never for TF_FALL. Step 6 can also place a down stair on a chasm square after
# 500 failed tries. Up stairs Observed (tools/check_stair_on_fall.sh, inc-2f085).
#
# THE RULE. A level with ANY stair in a chasm is thrown away and generated again
# (Game::GetDungeonMap, up to 10 tries; Map::AnyStairInChasm). A stair is in a
# chasm when its square has TF_FALL, or when an 8-way walk from it over non-solid
# non-TF_FALL squares (a door passes) reaches no square outside its own 3x3 (a
# floor island). The 10th try makes no chasm, so none can be in one; Error() stays
# as a guard.
#
# WHAT IS MEASURED. PortalReachProbe (INCURSION_PORTAL_PROBE) runs at the very
# end of Map::Generate. It logs `PORTALREACH_FALL depth=D fall_squares=N stairs=S`,
# then one `PORTALREACH_ONFALL ...` per stair on TF_FALL and one
# `PORTALREACH_ISLAND ...` per stair on a floor island (both from Map::StairInChasm,
# the test the game regenerates on). GetDungeonMap logs `PORTALREACH_TRY depth=D
# attempts=A connected=C stair_in_chasm=S` after each try. Read-only, no random().
#
# KEPT LEVEL ONLY. This reads the LAST PORTALREACH_FALL line per depth, the
# ONFALL/ISLAND lines after it, and the last TRY line (its attempts= is how many
# tries the kept level took). Discarded tries are not judged.
#
# LEGS. (1) plain sweep: FAIL on any kept stair in a chasm. It also prints how
# many tries were thrown away for the stair rule. (2) fallback leg, run after a
# passing plain sweep on seeds 1 2: INCURSION_STAIR_FALL_FORCE=pre puts chasm on
# and around every up stair on every try except the no-new-chasm 10th; the kept
# levels MUST show no stair on a chasm square or floor island and at least one
# kept TRY line with attempts=10. The 10th try makes no chasm at all (no new
# streamer, none copied from the level above), so no stair can be in one.
# (3) --prove-red: INCURSION_PORTAL_REPAIR_OFF=all (no regeneration)
# plus INCURSION_STAIR_FALL_FORCE=pre; the verdict is inverted, exit 0 only when
# the sweep FAILS.
#
# THE ROUTE is tools/keys/chasm-walk.keys: the nine wizard jumps to depth 10,
# with no chasm forced. Chasms appear from MIN_CHASM_DEPTH, never on depth 10.
#
# THE SEED. This tests level generation, so it cannot fix the world. It asserts
# an invariant that must hold on every seed and exits 2, not 0, when no seed
# produced a chasm level (docs/VERIFICATION.md, "A check must not depend on the
# seed"). The sweep is 30 seeds so that a chasm level is common.
#
# fact: character -- tools/keys/chasm-walk.keys runs chargen.keys; the check reads no stat, class or kit, only the generated terrain
# fact: generated levels (terrain, stair squares) -- the check tests generation, so it asserts the invariant on every seed and exits 2 when no kept level held a chasm (docs/VERIFICATION.md); seed pins are named in inc-2f085 only for reproduction
# fact: settings -- tools/gates/Options.Dat (pinned, as tools/check_portal_reach.sh), because settings change what a seeded session does
#
# Run directories are never deleted: they are the raw evidence.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

PROVE_RED=0
if [ "${1:-}" = "--prove-red" ]; then
    PROVE_RED=1
    shift
fi

DEFAULT_SEEDS=(1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30)
SEEDS=("$@")
if [ ${#SEEDS[@]} -eq 0 ] && [ "$PROVE_RED" -eq 1 ]; then
    SEEDS=(1 2)
elif [ ${#SEEDS[@]} -eq 0 ]; then
    SEEDS=("${DEFAULT_SEEDS[@]}")
fi

[ -x ./incursion-headless ] || {
    echo "COULD NOT MEASURE: ./incursion-headless not built."
    echo "  Run: BACKEND=posix ./build_macos.sh"
    exit 1
}

STAMP="$(date +%Y%m%d-%H%M%S)-$$"
WORK="$ROOT/logs/stair-on-fall/$STAMP"
mkdir -p "$WORK"
FINAL_AWK="$WORK/final.awk"
cat > "$FINAL_AWK" << 'AWKEOF'
/^PORTALREACH_FALL / {
    split($2, a, "="); d = a[2] + 0
    final[d] = $0; blk[d] = ""
    if (!(d in seen)) { order[++n] = d; seen[d] = 1 }
    next
}
/^PORTALREACH_(ONFALL|ISLAND) / {
    split($2, a, "="); d = a[2] + 0
    blk[d] = blk[d] $0 "\n"
    next
}
/^PORTALREACH_TRY / {
    split($2, a, "="); d = a[2] + 0
    try[d] = $0
    next
}
END {
    for (i = 1; i <= n; i++) { d = order[i]; print final[d]; printf "%s", blk[d]; if (d in try) print try[d] }
}
AWKEOF

# sweep <label> <seed...>: runs the seeds with the caller's INCURSION_* env,
# sets the globals below.
sweep() {
    local label="$1"; shift
    seeds_with_data=0; levels=0; chasm_levels=0; bad_levels=0
    up_bad=0; down_bad=0; island_bad=0; kept10=0; stair_regen=0
    BAD_DIRS=()
    local seed
    for seed in "$@"; do
        local RUNDIR="$WORK/$label-seed-$seed"
        INCURSION_PORTAL_PROBE=1 \
        INCURSION_OPTIONS=tools/gates/Options.Dat \
        INCURSION_RUN_DIR="$RUNDIR" \
            tools/headless.sh tools/keys/chasm-walk.keys "$seed" > "$RUNDIR.out" 2>&1

        local LOG="$RUNDIR/logs/portalreach.log"
        if [ ! -f "$LOG" ]; then
            echo "seed $seed: no logs/portalreach.log -- the probe never fired (see $RUNDIR.out)"
            continue
        fi
        local FINAL="$RUNDIR/logs/stairfall.final"
        awk -f "$FINAL_AWK" "$LOG" > "$FINAL"
        local n c b isl k10 sr
        n="$(grep -c '^PORTALREACH_FALL ' "$FINAL" || true)"
        [ "$n" -gt 0 ] || { echo "seed $seed: log holds no PORTALREACH_FALL line"; continue; }
        seeds_with_data=$((seeds_with_data + 1))
        levels=$((levels + n))
        c="$(grep '^PORTALREACH_FALL ' "$FINAL" | grep -vc ' fall_squares=0 ' || true)"
        chasm_levels=$((chasm_levels + c))
        b="$(grep -c '^PORTALREACH_ONFALL ' "$FINAL" || true)"
        isl="$(grep -c '^PORTALREACH_ISLAND ' "$FINAL" || true)"
        k10="$(grep -c '^PORTALREACH_TRY .* attempts=10 ' "$FINAL" || true)"
        sr="$(grep -c '^PORTALREACH_TRY .* stair_in_chasm=1' "$LOG" || true)"
        island_bad=$((island_bad + isl)); kept10=$((kept10 + k10)); stair_regen=$((stair_regen + sr))
        echo "seed $seed: $n kept level(s), $c with a chasm, $b stair(s) on a chasm square, $isl on a floor island, $sr try(ies) thrown away for a stair in a chasm, $k10 kept at attempts=10"
        if [ "$isl" -gt 0 ]; then
            BAD_DIRS+=("$RUNDIR")
            grep '^PORTALREACH_ISLAND ' "$FINAL" | sed "s/^/    seed=$seed /"
        fi
        if [ "$b" -gt 0 ]; then
            bad_levels=$((bad_levels + b))
            up_bad=$((up_bad + $(grep -c '^PORTALREACH_ONFALL .* kind=up ' "$FINAL" || true)))
            down_bad=$((down_bad + $(grep -c '^PORTALREACH_ONFALL .* kind=down ' "$FINAL" || true)))
            BAD_DIRS+=("$RUNDIR")
            grep '^PORTALREACH_ONFALL ' "$FINAL" | sed "s/^/    seed=$seed /"
        fi
    done
}

echo "seeds:  ${SEEDS[*]}"
echo "into:   $WORK"
echo

if [ "$PROVE_RED" -eq 1 ]; then
    INCURSION_PORTAL_REPAIR_OFF=all INCURSION_STAIR_FALL_FORCE=pre \
        sweep prove "${SEEDS[@]}"
    echo
    if [ "$seeds_with_data" -eq 0 ]; then
        echo "FAIL (--prove-red): no PORTALREACH_FALL line; the probe measured nothing."
        exit 1
    fi
    if [ "$bad_levels" -gt 0 ] || [ "$island_bad" -gt 0 ]; then
        echo "PASS (--prove-red): $bad_levels on a chasm square, $island_bad on a floor island with regeneration off and chasm forced; the check can go red."
        exit 0
    fi
    echo "FAIL (--prove-red): the forcing hook produced no stair in a chasm; the check cannot be shown red."
    exit 1
fi

sweep plain "${SEEDS[@]}"
echo
if [ "$seeds_with_data" -eq 0 ]; then
    echo "FAIL: no seed produced a PORTALREACH_FALL line. The probe measured nothing."
    exit 1
fi
echo "examined: $levels kept level(s) on $seeds_with_data of ${#SEEDS[@]} seed(s); $chasm_levels held a chasm; $stair_regen try(ies) thrown away for a stair in a chasm"
if [ "$bad_levels" -gt 0 ] || [ "$island_bad" -gt 0 ]; then
    echo "FAIL: $bad_levels stair(s) on a chasm square on kept levels ($up_bad up, $down_bad down); $island_bad stair(s) on a floor island."
    echo "Run dirs (not deleted):"
    printf '  %s\n' "${BAD_DIRS[@]}"
    exit 1
fi
if [ "$chasm_levels" -eq 0 ]; then
    echo "COULD NOT MEASURE: no kept level held a chasm, so no stair could fail."
    exit 2
fi

echo
echo "fallback leg: chasm forced on and around every up stair on every try but the last (seeds 1 2)"
INCURSION_STAIR_FALL_FORCE=pre sweep fallback 1 2
if [ "$seeds_with_data" -eq 0 ]; then
    echo "FAIL (fallback): no PORTALREACH_FALL line; the probe measured nothing."
    exit 1
fi
if [ "$bad_levels" -gt 0 ] || [ "$island_bad" -gt 0 ]; then
    echo "FAIL (fallback): $bad_levels on a chasm square, $island_bad on a floor island on kept levels."
    printf '  %s\n' "${BAD_DIRS[@]}"
    exit 1
fi
if [ "$kept10" -eq 0 ]; then
    echo "FAIL (fallback): no kept level shows attempts=10; the forced regeneration never ran to its last try."
    exit 1
fi
echo "PASS: no kept level has a stair in a chasm; the fallback kept $kept10 level(s) at attempts=10 with none in a chasm."
echo "Run dirs: $WORK"
exit 0
