#!/bin/bash
# gate: live
# Does negative energy (AD_NECR) damage heal an undead, as the game's own text
# says ("Undead are healed instead", lib/pspells.irh Inflict Light Wounds), and
# hurt a living creature? (bd inc-qpiyc)
#
# THE ORACLE is INCURSION_NECR_HEAL_PROBE (src/NecrHealProbe.cpp). It throws 20
# points of AD_NECR at a placed monster and logs "NECR_HEAL_PROBE case=<name> ...
# PASS|FAIL|INCONCLUSIVE". Three lines must pass:
#   undead_heals   a ghoul at 200/400 gains 20 hit points
#   undead_capped  a ghoul at 399/400 ends at its maximum, not above it
#   living_loses   a giant rat loses hit points (the control: damage still lands)
#
# fact: character -- fixture gnome-warrior-wis3-pickaxe-seed1-opt0822 (INCURSION_LOAD); the probe only needs a live player on a map
# fact: settings -- tools/fixtures/options-2026-08-22.dat (CHECK_OPTIONS)
# fact: the arena, the monsters, their hit points -- built by the probe (src/NecrHealProbe.cpp); no generator is read
# fact: the damage -- flat 20 through ThrowDmg; no dice
# fact: the key script -- tools/keys/necr-heal.keys, no dice
# fact: the run's seed -- none read: every number is a sign or equality test on a flat quantity
#
# Usage: tools/check_necr_heals_undead.sh [--prove-red]
#   The mutation removes the AD_NECR/undead exemption from the immunity return
#   in src/Fight.cpp, which restores the defect.
. "$(dirname "$0")/check_lib.sh"

CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat
CHECK_TARGETS=posix

check_mutation src/Fight.cpp \
    '                                        !(e.DType == AD_NECR && e.EVictim->isMType(MA_UNDEAD)))' \
    '                                        true)'

BIN=./incursion-headless
[ -x "$BIN" ] || _check_die 2 "$BIN is not built. Run: BACKEND=posix ./build_macos.sh"

export INCURSION_NECR_HEAL_PROBE=1
export INCURSION_LOAD=tools/fixtures/chars/gnome-warrior-wis3-pickaxe-seed1-opt0822.char
check_run tools/keys/necr-heal.keys 1
unset INCURSION_NECR_HEAL_PROBE INCURSION_LOAD

LOG="$CHECK_RUN/logs/errors.log"
[ -f "$LOG" ] || _check_die 2 \
    "the run logged nothing at all. The probe reports through Error()," \
    "so an empty log means it never ran."
CLEAN="$(grep -v '^    ' "$LOG")"

FAIL=0
PASSES=0
for name in undead_heals undead_capped living_loses; do
    line="$(printf '%s\n' "$CLEAN" | grep "NECR_HEAL_PROBE case=$name " | head -1)"
    if [ -z "$line" ]; then
        echo "FAIL: no NECR_HEAL_PROBE line for case '$name'."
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

if [ "$FAIL" -ne 0 ] || [ "$PASSES" -ne 3 ]; then
    exit 1
fi
echo "PASS: negative energy heals an undead up to its maximum and hurts a living creature."
exit 0
