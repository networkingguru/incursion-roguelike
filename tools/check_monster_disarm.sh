#!/bin/bash
# gate: live
# Does a monster with no hands, or with no mind, plan and throw no disarm, while a
# monster with hands and a mind still plans one? (bd inc-procw)
#
# THE ORACLE is INCURSION_MONSTER_DISARM_PROBE (src/MonsterDisarmProbe.cpp). It
# places a monster beside the player, runs the real Monster::ChooseAction 40 times
# and counts the turns on which the planner offered ACT_DISARM. INCURSION_DISARM_FORCE
# forces the planner's 2 percent disarm roll to succeed, so a monster allowed to
# disarm offers it on every melee turn and the count cannot pass or fail by luck.
# Lines read:
#   handless            giant dragonfly (M_NOHANDS): zero offers over 40 turns
#   handless_maneuver   30 throws of A_DISA at the player: all ABORT, weapon kept
#   mindless            flesh golem (M_MINDLESS, hands, given a long sword): zero offers
#   mindless_maneuver   the same 30 throws
#   control             kobold (hands, a mind, a weapon): at least one offer
# The flesh golem is the real M_MINDLESS monster in lib/mon3.irh that has hands
# (M_HUMANOID, no M_NOHANDS) and wields a weapon once given one.
#
# fact: character -- fixture gnome-warrior-wis3-pickaxe-seed1-opt0822 (INCURSION_LOAD); the probe only needs a live player on a map
# fact: settings -- tools/fixtures/options-2026-08-22.dat (CHECK_OPTIONS)
# fact: the arena, the monsters and their weapons -- built by the probe (src/MonsterDisarmProbe.cpp); no generator is read
# fact: the planner's disarm roll -- INCURSION_DISARM_FORCE=1 forces it (set below), so no dice decide a count
# fact: the maneuver's hit roll -- not read: the guard aborts before it, and the check asserts only ABORT and the weapon kept
# fact: the key script -- tools/keys/monster-disarm.keys, no dice
# fact: the run's seed -- none read: every number is zero, one-or-more or equality on forced quantities
#
# Usage: tools/check_monster_disarm.sh [--prove-red]
#   CHECK_DISARM_MUT=planner picks the planner guard (src/Monster.cpp) as the
#   mutation --prove-red performs; the default is the maneuver guard (src/Fight.cpp).
. "$(dirname "$0")/check_lib.sh"

CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat
CHECK_TARGETS=posix

MAN_FROM='        if (((e.EActor->HasMFlag(M_NOHANDS) && !e.isTelekinetic) ||
             e.EActor->HasMFlag(M_MINDLESS))) {'
MAN_TO='        if (0) {'
PLAN_FROM='        if (!HasMFlag(M_NOHANDS) && !HasMFlag(M_MINDLESS))
          if (getenv("INCURSION_DISARM_FORCE")'
PLAN_TO='        if (1)
          if (getenv("INCURSION_DISARM_FORCE")'
if [ "${CHECK_DISARM_MUT:-maneuver}" = planner ]; then
    check_mutation src/Monster.cpp "$PLAN_FROM" "$PLAN_TO"
    check_mutation src/Fight.cpp "$MAN_FROM" "$MAN_TO"
else
    check_mutation src/Fight.cpp "$MAN_FROM" "$MAN_TO"
    check_mutation src/Monster.cpp "$PLAN_FROM" "$PLAN_TO"
fi

BIN=./incursion-headless
[ -x "$BIN" ] || _check_die 2 "$BIN is not built. Run: BACKEND=posix ./build_macos.sh"

export INCURSION_MONSTER_DISARM_PROBE=1
export INCURSION_DISARM_FORCE=1
export INCURSION_LOAD=tools/fixtures/chars/gnome-warrior-wis3-pickaxe-seed1-opt0822.char
check_run tools/keys/monster-disarm.keys 1
unset INCURSION_MONSTER_DISARM_PROBE INCURSION_DISARM_FORCE INCURSION_LOAD

LOG="$CHECK_RUN/logs/errors.log"
[ -f "$LOG" ] || _check_die 2 \
    "the run logged nothing at all. The probe reports through Error()," \
    "so an empty log means it never ran."
CLEAN="$(grep -v '^    ' "$LOG")"

FAIL=0
PASSES=0
for name in handless handless_maneuver mindless mindless_maneuver control; do
    line="$(printf '%s\n' "$CLEAN" | grep "MONSTER_DISARM_PROBE case=$name " | head -1)"
    if [ -z "$line" ]; then
        echo "FAIL: no MONSTER_DISARM_PROBE line for case '$name'."
        FAIL=1
        continue
    fi
    echo "$line"
    case "$line" in
        *INCONCLUSIVE) echo "FAIL: case '$name' was INCONCLUSIVE"; FAIL=1 ;;
        *" PASS")      PASSES=$((PASSES + 1)) ;;
        *)             echo "FAIL: case '$name' did not pass"; FAIL=1 ;;
    esac
done
echo "specimen: $LOG"

if [ "$FAIL" -ne 0 ] || [ "$PASSES" -ne 5 ]; then
    exit 1
fi
echo "PASS: a handless or mindless monster plans and throws no disarm; a monster with hands and a mind still plans one."
exit 0
