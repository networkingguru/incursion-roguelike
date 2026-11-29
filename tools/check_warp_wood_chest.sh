#!/bin/bash
# gate: live
# inc-jfw85 (chests and doors): does Warp Wood unlock every locked chest and break open every closed door in its globe, whatever
# the chest's material, and does the monster AI see a locked iron chest as a
# reason to cast it? Its Desc says "chests are forcibly unlocked".
# One headless session loads a frozen character; before the first key
# DoorPickProbe (src/DoorPickProbe.cpp, INCURSION_WARPWOOD_PROBE=1) places a
# large iron, a large adamant and a large oak chest beside the player, runs
# EV_ISTARGET with one locked chest at a time, then casts Warp Wood once over
# all three locked. It writes logs/warpwood.log; the cast message is read from
# the screen dump. Exit 0 pass, 1 fail, 2 could not measure.
# fact: character -- tools/fixtures/chars/orc-barbarian-seed1-opt0822.char
# fact: options -- tools/fixtures/options-2026-08-22.dat (CHECK_OPTIONS)
# fact: the chests and their locks -- the probe places and locks them itself; no generated chest is read
# fact: scene squares and lighting -- probe picks free squares within 2 of the player and lights them
# fact: the AI control -- EV_ISTARGET is run first with no locked chest; the other things on the level stay fixed
# fact: the message window -- shows only its last lines, so one message is asserted; the lock states are the per-chest oracle
# fact: the doors -- probe places a closed iron door and a closed oak door itself, in gaps it walls in; no generated door is read
# fact: the door control -- EV_ISTARGET run with no closed door placed, before and between the door cases
# fact: the cast -- ReThrow(EV_EFFECT) of Warp Wood; no save, no dice read (unlock is not rolled)
case "${1:-}" in
    --selftest) echo "no selftest: the check reads the probe log directly"; exit 0 ;;
esac
. "$(dirname "$0")/check_lib.sh"

CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat
export INCURSION_WARPWOOD_PROBE=1
export INCURSION_LOAD=orc-barbarian-seed1-opt0822

check_run tools/keys/door-pick-kick.keys 1 > /dev/null || exit $?
LOG="$CHECK_RUN/logs/warpwood.log"
[ -f "$LOG" ] || _check_die 2 "the run wrote no $LOG, so the probe never ran."
echo "probe log: $LOG"
cat "$LOG"
grep -qx DONE "$LOG" && ! grep -q INCONCLUSIVE "$LOG" || _check_die 2 "the probe did not finish"
fail=0
want() { # <label> <regex>
    if grep -qE "$2" "$LOG"; then echo "ok   $1"; else echo "FAIL $1"; fail=1; fi
}
want "AI control: no locked chest is no reason to cast" 'AI case=control result=1$'
want "AI: locked iron chest is a reason to cast"        'AI case=iron result=0$'
want "AI: locked adamant chest is a reason to cast"     'AI case=adamant result=0$'
want "AI: locked oak chest is a reason to cast"         'AI case=oak result=0$'
want "iron chest unlocked by the cast"    'CAST after chest=iron locked=0$'
want "adamant chest unlocked by the cast" 'CAST after chest=adamant locked=0$'
want "oak chest unlocked by the cast"     'CAST after chest=oak locked=0$'
want "all three were locked before"       'CAST before chest=oak locked=1$'
want "AI control: no closed door in range is no reason to cast" 'AI case=door-control result=1$'
want "AI: closed iron door is a reason to cast"   'AI case=door-iron result=0$'
want "AI: closed oak door is a reason to cast"    'AI case=door-oak result=0$'
want "iron door broken open by the cast" 'CAST door-after door=iron open=1 broken=1$'
want "oak door broken open by the cast"  'CAST door-after door=oak open=1 broken=1$'
want "both doors were closed before"     'CAST door-before door=oak open=0 broken=0$'
# The message window holds only the last lines, so the dump shows the last chest's
# message (the oak one), not all three; the lock states above are the oracle per chest.
SCR=$(ls "$CHECK_RUN"/logs/screens/*arrival*.txt 2>/dev/null | head -1)
if [ -n "$SCR" ] && cut -d'|' -f1 "$SCR" | tr '\n' ' ' | tr -s ' ' | grep -q "warps, snapping off its lock"; then
    echo "ok   the cast message is on the screen"
else echo "FAIL the cast message 'warps, snapping off its lock' is not on the screen"; fail=1; fi
if [ -n "$SCR" ] && cut -d'|' -f1 "$SCR" | tr '\n' ' ' | tr -s ' ' | grep -q "swells and cracks apart in its frame"; then
    echo "ok   the door message is on the screen"
else echo "FAIL the door message 'swells and cracks apart in its frame' is not on the screen"; fail=1; fi
if [ $fail = 0 ]; then echo "PASS: Warp Wood unlocks every locked chest"; exit 0; fi
echo "FAIL: Warp Wood leaves a locked chest locked or the AI ignores it"; exit 1
