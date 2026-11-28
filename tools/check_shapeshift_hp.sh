#!/bin/bash
# gate: live
#
# inc-ceujm: a monster that changes shape took the hit dice of the form it
# wore. Creature::Shapeshift re-ran CalcHP() for the new form, so a gold dragon
# in its 1-HD human form kept a 1-HD maximum. A monster MUST keep its maximum
# and current hit points across a shape change, there and back.
#
# THE ORACLE is src/ShapeshiftHpProbe.cpp under INCURSION_SHAPEHP_PROBE, called
# from Game::Play (src/Main.cpp). It makes a gold dragon, wounds it by 10, and
# throws EV_SHIFT to the human form and back (the call the monster AI makes for
# ACT_SHIFT). It logs mHP and cHP at each step. This check asserts that mHP and
# cHP are identical in all three lines. A missing or unparseable line exits 1.
#
# fact: the monster -- gold dragon built by the probe, no dice read: only equality between its own lines is asserted
# fact: monster hit-point roll -- not read; the check compares the dragon with itself, and 26 HD against 1 HD cannot match by chance
# fact: the player and map -- fixture xsummon-priest-seed5-opt0822 (INCURSION_LOAD, built from its .char)
# fact: settings -- CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat
# fact: the shift -- thrown by the probe, so no AI choice or roll decides it
# fact: the character polymorph case -- tools/formend_hp.sh (inc-zgww), run by hand with its own fixture; not run here
#
# Usage: tools/check_shapeshift_hp.sh [--prove-red]  (0 pass, 1 fail)
. "$(dirname "$0")/check_lib.sh"

CHECK_OPTIONS=tools/fixtures/options-2026-08-22.dat

SEED=1
KEYS=tools/keys/shapeshift-hp.keys
LOAD=xsummon-priest-seed5-opt0822

# The mutation this check defends: the monster guard in Creature::Shapeshift.
check_mutation src/Effects.cpp \
'    if (isCharacter()) {
        cHP = (cHP * 100) / max(1, mHP + Attr[A_THP]);' \
'    {
        cHP = (cHP * 100) / max(1, mHP + Attr[A_THP]);'

[ -x ./incursion-headless ] || {
    echo "FAIL: ./incursion-headless not built. Run: BACKEND=posix ./build_macos.sh"
    exit 1
}

RUN_DIR="$CHECK_ROOT/logs/runs/$(date +%Y%m%d-%H%M%S)-$$-shapeshift-hp"
mkdir -p "$CHECK_ROOT/logs/runs"
INCURSION_SHAPEHP_PROBE=1 INCURSION_RUN_DIR="$RUN_DIR" \
    INCURSION_OPTIONS="$CHECK_OPTIONS" INCURSION_LOAD="$LOAD" \
    tools/headless.sh "$KEYS" "$SEED" > "$RUN_DIR.harness.txt" 2>&1

log="$RUN_DIR/logs/errors.log"
if [ ! -s "$log" ]; then
    echo "FAIL: no $log. Is ShapeshiftHpProbe still called from Game::Play()?"
    exit 1
fi
lines="$(grep 'SHAPEHP_PROBE:' "$log")"
echo "$lines"
echo "Specimen: $log"

if ! grep -q 'SHAPEHP_PROBE: DONE' <<< "$lines"; then
    echo "FAIL: the probe did not finish."
    exit 1
fi
vals=()
for tag in TRUE HUMAN BACK; do
    l="$(grep "SHAPEHP_PROBE: $tag " <<< "$lines")"
    if [[ "$l" =~ mHP=([0-9]+)\ cHP=([0-9]+) ]]; then
        vals+=("${BASH_REMATCH[1]}:${BASH_REMATCH[2]}")
    else
        echo "FAIL: no parseable $tag line."
        exit 1
    fi
done
if [ "${vals[0]}" != "${vals[1]}" ] || [ "${vals[0]}" != "${vals[2]}" ]; then
    echo "FAIL: mHP:cHP changed across the shape change: true ${vals[0]}, human ${vals[1]}, back ${vals[2]}."
    exit 1
fi
echo "PASS: a monster keeps mHP:cHP ${vals[0]} across a shape change and back."
